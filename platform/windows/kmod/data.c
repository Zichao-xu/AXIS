// SPDX-License-Identifier: MIT
// AXIS data path in the Windows driver (D010 step 2): IP packets from the stack are sealed with
// the core's dataplane.c and sent over WSK; datagrams from WSK are opened and indicated up.
// One peer, IPv4; sends and receives in batches (one extended-state section and one WSK /
// NDIS call per batch).
#include <ndis.h>
#include <wsk.h>
#include "axis_nt.h"
#include "axis/offload.h"

static ULONG CopyFromMdl(const MDL *M, ULONG Off, UCHAR *Out, ULONG Len)
{
    ULONG Done = 0;
    for (; M && Done < Len; M = M->Next) {
        ULONG N = MmGetMdlByteCount(M);
        if (Off >= N) {
            Off -= N;
            continue;
        }
        UCHAR *Va = MmGetSystemAddressForMdlSafe((PMDL)M, NormalPagePriority | MdlMappingNoExecute);
        if (!Va)
            break;
        ULONG Take = min(N - Off, Len - Done);
        RtlCopyMemory(Out + Done, Va + Off, Take);
        Done += Take, Off = 0;
    }
    return Done;
}

static BOOLEAN AipMatch(const AXIS_PEER *P, ULONG AddrNet)
{
    ULONG H = RtlUlongByteSwap(AddrNet);
    for (ULONG i = 0; i < P->NAip; i++)
        if (((H ^ P->Aip[i].Addr) & P->Aip[i].Mask) == 0)
            return TRUE;
    return FALSE;
}

#define AXIS_TX_BATCH 128 // packets per WskSendMessages call

// Seals the packets of one NDIS send call in one buffer and sends them with one WskSendMessages
// (one IRP, one MDL, one extended-state section), as wireguard-nt batches its sends.
static VOID TxBatch(AXIS_ADAPTER *A, NET_BUFFER **Nb, ULONG N)
{
    ULONG Total = 0;
    for (ULONG i = 0; i < N; i++)
        Total += ALIGN_UP_BY(NET_BUFFER_DATA_LENGTH(Nb[i]) + AXIS_OVERHEAD, 16);
    AXIS_TX *T = AxisTxAlloc(N, Total);
    if (!T) {
        InterlockedAdd64(&A->TxDrops, N);
        return;
    }
    ULONG Off = 0, M = 0;
    for (ULONG i = 0; i < N; i++) {
        ULONG Len = NET_BUFFER_DATA_LENGTH(Nb[i]);
        UCHAR *W = T->Data + Off;
        if (CopyFromMdl(NET_BUFFER_CURRENT_MDL(Nb[i]), NET_BUFFER_CURRENT_MDL_OFFSET(Nb[i]), W + AXIS_HDR_LEN, Len) != Len ||
            (W[AXIS_HDR_LEN] >> 4) != 4) { // IPv4 only in this step
            InterlockedIncrement64(&A->TxDrops);
            continue;
        }
        T->Buf[M].data = W, T->Buf[M].len = Len, T->Buf[M].cap = Len + AXIS_OVERHEAD;
        T->Off[M++] = Off;
        Off += ALIGN_UP_BY(Len + AXIS_OVERHEAD, 16);
    }
    size_t Sealed = 0;
    KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
    AXIS_PEER *P = &A->Peer;
    T->To = P->Ep;
    ULONG K = 0;
    for (ULONG i = 0; i < M; i++) { // the peer's allowed IPs (one peer in this step)
        ULONG Dst;
        RtlCopyMemory(&Dst, T->Buf[i].data + AXIS_HDR_LEN + 16, 4);
        if (AipMatch(P, Dst))
            T->Buf[K] = T->Buf[i], T->Off[K++] = T->Off[i];
    }
    AXIS_SIMD S;
    if (K && P->Cur && T->To.sin_addr.s_addr && AxisSimdBegin(&S)) {
        Sealed = axis_seal_batch_on(P->Cur, &P->Cur->tx, KeGetCurrentProcessorNumberEx(NULL) % AXIS_LANES, T->Buf, K);
        AxisSimdEnd(&S);
    }
    ExReleaseSpinLockShared(&A->Lock, Irql);
    InterlockedAdd64(&A->TxDrops, M - (LONG64)Sealed);
    if (!Sealed) {
        AxisTxFree(T);
        return;
    }
    LONG64 Bytes = 0;
    for (ULONG i = 0; i < Sealed; i++)
        Bytes += T->Buf[i].len;
    InterlockedAdd64(&A->TxPackets, (LONG64)Sealed);
    InterlockedAdd64(&A->TxBytes, Bytes);
    AxisSockSendBatch(A, T, (ULONG)Sealed);
}

VOID AxisTx(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls)
{
    NET_BUFFER *Nb[AXIS_TX_BATCH];
    ULONG N = 0;
    for (NET_BUFFER_LIST *L = Nbls; L; L = NET_BUFFER_LIST_NEXT_NBL(L)) {
        for (NET_BUFFER *B = NET_BUFFER_LIST_FIRST_NB(L); B; B = NET_BUFFER_NEXT_NB(B)) {
            ULONG Len = NET_BUFFER_DATA_LENGTH(B);
            if (Len < 20 || Len > 65535) {
                InterlockedIncrement64(&A->TxDrops);
                continue;
            }
            Nb[N++] = B;
            if (N == AXIS_TX_BATCH)
                TxBatch(A, Nb, N), N = 0;
        }
        NET_BUFFER_LIST_STATUS(L) = NDIS_STATUS_SUCCESS;
    }
    if (N)
        TxBatch(A, Nb, N);
}

#define AXIS_RX_BATCH 64 // datagrams opened per extended-state section and indicated together

typedef struct { UCHAR *W; ULONG Len; SOCKADDR_IN From; } RX_ITEM;

// One indicated NBL: its MDL chain points into these receive buffers (one for a single packet,
// several for a coalesced TCP run).
typedef struct { ULONG N; UCHAR *W[1]; } RX_CTX;

// Opens N datagrams in one extended-state section, coalesces consecutive TCP segments of a flow
// with the core's axis_gro (GRO rules, E011) into RSC indications without copying (an MDL chain
// over the segments' payloads), and indicates everything in one call.
static VOID RxBatch(AXIS_ADAPTER *A, RX_ITEM *It, ULONG N)
{
    uint8_t *Pk[AXIS_RX_BATCH];
    uint32_t Pl[AXIS_RX_BATCH];
    UCHAR *Wb[AXIS_RX_BATCH];
    ULONG Ok = 0;
    SOCKADDR_IN Roam = { 0 };
    KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
    AXIS_PEER *P = &A->Peer;
    AXIS_SIMD S;
    BOOLEAN Simd = AxisSimdBegin(&S);
    for (ULONG i = 0; i < N; i++) {
        UCHAR *W = It[i].W;
        ULONG Idx;
        RtlCopyMemory(&Idx, W + 4, 4);
        axis_keypair *K = P->Cur && P->Cur->local_index == Idx ? P->Cur : P->Prev && P->Prev->local_index == Idx ? P->Prev : NULL;
        axis_buf Buf = { .data = W, .len = It[i].Len, .cap = It[i].Len };
        uint8_t St = AXIS_EINDEX;
        if (!K || !Simd || !axis_open_batch_on(K, &K->rx, &Buf, 1, &St)) {
            InterlockedIncrement64(St == AXIS_EAUTH ? &A->RxAuthFail : &A->RxDrops);
            goto drop;
        }
        if (W[15] == 0 && (P->Ep.sin_addr.s_addr != It[i].From.sin_addr.s_addr || P->Ep.sin_port != It[i].From.sin_port))
            Roam = It[i].From; // the peer's address follows lane 0 (spec 8.5)
        if (Buf.len < 20 || (W[AXIS_HDR_LEN] >> 4) != 4 || !AipMatch(P, *(ULONG UNALIGNED *)(W + AXIS_HDR_LEN + 12))) {
            InterlockedIncrement64(&A->RxOther); // keepalive, control frame (step 4), or a source the peer may not use
            goto drop;
        }
        ULONG IpLen = RtlUshortByteSwap(*(USHORT UNALIGNED *)(W + AXIS_HDR_LEN + 2));
        if (IpLen < 20 || IpLen > Buf.len) {
            InterlockedIncrement64(&A->RxDrops);
            goto drop;
        }
        Pk[Ok] = W + AXIS_HDR_LEN, Pl[Ok] = IpLen, Wb[Ok++] = W;
        InterlockedAdd64(&A->RxBytes, It[i].Len);
        continue;
    drop:
        ExFreePoolWithTag(W, AXIS_TAG);
    }
    if (Simd)
        AxisSimdEnd(&S);
    ExReleaseSpinLockShared(&A->Lock, Irql);
    if (Roam.sin_port) {
        Irql = ExAcquireSpinLockExclusive(&A->Lock);
        P->Ep.sin_addr = Roam.sin_addr, P->Ep.sin_port = Roam.sin_port;
        ExReleaseSpinLockExclusive(&A->Lock, Irql);
    }
    if (!Ok)
        return;
    InterlockedAdd64(&A->RxPackets, Ok);

    axis_gro_group G[AXIS_RX_BATCH];
    uint16_t Next[AXIS_RX_BATCH];
    size_t Ng = axis_gro(Pk, Pl, Ok, 0, G, Next); // TCP runs; headers of each run rewritten in its first packet
    NET_BUFFER_LIST *Head = NULL, **Tail = &Head;
    ULONG Up = 0;
    for (size_t g = 0; g < Ng; g++) {
        RX_CTX *C = ExAllocatePool2(POOL_FLAG_NON_PAGED, FIELD_OFFSET(RX_CTX, W) + G[g].count * sizeof(UCHAR *), AXIS_TAG);
        PMDL First = NULL, *Link = &First;
        ULONG Total = 0, Bad = !C;
        for (uint16_t x = G[g].head, k = 0; x != AXIS_GRO_END; x = Next[x], k++) {
            ULONG Skip = x == G[g].head ? 0 : G[g].hdrlen; // followers contribute their payload only
            if (C)
                C->W[k] = Wb[x], C->N = k + 1;
            PMDL M = Bad ? NULL : IoAllocateMdl(Pk[x] + Skip, Pl[x] - Skip, FALSE, FALSE, NULL);
            if (!M) {
                Bad = 1;
                if (!C)
                    ExFreePoolWithTag(Wb[x], AXIS_TAG);
                continue;
            }
            MmBuildMdlForNonPagedPool(M);
            *Link = M, Link = &M->Next;
            Total += Pl[x] - Skip;
        }
        NET_BUFFER_LIST *L = Bad ? NULL : NdisAllocateNetBufferAndNetBufferList(A->NblPool, 0, 0, First, 0, Total);
        if (!L) {
            InterlockedAdd64(&A->RxDrops, G[g].count);
            for (PMDL M = First, Nx; M; M = Nx)
                Nx = M->Next, IoFreeMdl(M);
            if (C) {
                for (ULONG k = 0; k < C->N; k++)
                    ExFreePoolWithTag(C->W[k], AXIS_TAG);
                ExFreePoolWithTag(C, AXIS_TAG);
            }
            continue;
        }
        L->MiniportReserved[0] = C;
        NET_BUFFER_LIST_INFO(L, NetBufferListFrameType) = (PVOID)(ULONG_PTR)RtlUshortByteSwap(0x0800);
        NdisSetNblFlag(L, NDIS_NBL_FLAGS_IS_IPV4);
        NDIS_TCP_IP_CHECKSUM_NET_BUFFER_LIST_INFO *Ck =
            (NDIS_TCP_IP_CHECKSUM_NET_BUFFER_LIST_INFO *)&NET_BUFFER_LIST_INFO(L, TcpIpChecksumNetBufferListInfo);
        Ck->Value = 0; // authenticated end to end: no software checksum check in the stack
        Ck->Receive.TcpChecksumSucceeded = Ck->Receive.UdpChecksumSucceeded = Ck->Receive.IpChecksumSucceeded = 1;
        if (G[g].count > 1) {
            NDIS_RSC_NBL_INFO *R = (NDIS_RSC_NBL_INFO *)&NET_BUFFER_LIST_INFO(L, TcpRecvSegCoalesceInfo);
            R->Value = 0;
            R->Info.CoalescedSegCount = G[g].count;
            InterlockedIncrement64(&A->RxCoalesced);
        }
        *Tail = L, Tail = &NET_BUFFER_LIST_NEXT_NBL(L);
        Up++;
    }
    if (!Up)
        return;
    InterlockedAdd(&A->RxOutstanding, (LONG)Up);
    NdisMIndicateReceiveNetBufferLists(A->MiniportAdapterHandle, Head, NDIS_DEFAULT_PORT_NUMBER, Up,
                                       KeGetCurrentIrql() == DISPATCH_LEVEL ? NDIS_RECEIVE_FLAGS_DISPATCH_LEVEL : 0);
}

// The datagrams of one WSK receive event: copied out, opened together, indicated together.
VOID AxisRxIndications(AXIS_ADAPTER *A, PWSK_DATAGRAM_INDICATION Ind)
{
    RX_ITEM It[AXIS_RX_BATCH];
    ULONG N = 0;
    for (; Ind; Ind = Ind->Next) {
        ULONG Len = (ULONG)Ind->Buffer.Length;
        if (!Ind->Buffer.Mdl || !Ind->RemoteAddress || Ind->RemoteAddress->sa_family != AF_INET || Len < AXIS_OVERHEAD ||
            Len > 65535 || !ReadAcquire(&A->Running)) {
            InterlockedIncrement64(&A->RxDrops);
            continue;
        }
        UCHAR *W = ExAllocatePool2(POOL_FLAG_NON_PAGED, Len, AXIS_TAG);
        if (!W || CopyFromMdl(Ind->Buffer.Mdl, (ULONG)Ind->Buffer.Offset, W, Len) != Len) {
            InterlockedIncrement64(&A->RxDrops);
            if (W) ExFreePoolWithTag(W, AXIS_TAG);
            continue;
        }
        if (W[0] != AXIS_MSG_DATA) { // handshakes, cookies, RESET: the service's (step 4)
            InterlockedIncrement64(&A->RxOther);
            ExFreePoolWithTag(W, AXIS_TAG);
            continue;
        }
        It[N].W = W, It[N].Len = Len, It[N].From = *(SOCKADDR_IN *)Ind->RemoteAddress;
        if (++N == AXIS_RX_BATCH)
            RxBatch(A, It, N), N = 0;
    }
    if (N)
        RxBatch(A, It, N);
}

VOID AxisRxReturn(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls)
{
    while (Nbls) {
        NET_BUFFER_LIST *Next = NET_BUFFER_LIST_NEXT_NBL(Nbls);
        RX_CTX *C = Nbls->MiniportReserved[0];
        for (PMDL M = NET_BUFFER_FIRST_MDL(NET_BUFFER_LIST_FIRST_NB(Nbls)), Nx; M; M = Nx)
            Nx = M->Next, IoFreeMdl(M);
        NET_BUFFER_LIST_NEXT_NBL(Nbls) = NULL;
        NdisFreeNetBufferList(Nbls);
        for (ULONG k = 0; k < C->N; k++)
            ExFreePoolWithTag(C->W[k], AXIS_TAG);
        ExFreePoolWithTag(C, AXIS_TAG);
        if (InterlockedDecrement(&A->RxOutstanding) == 0 && InterlockedExchange(&A->PausePending, 0))
            NdisMPauseComplete(A->MiniportAdapterHandle);
        Nbls = Next;
    }
}

VOID AxisPeerReset(AXIS_ADAPTER *A) // PASSIVE, adapter quiet
{
    AXIS_PEER *P = &A->Peer;
    KIRQL Irql = ExAcquireSpinLockExclusive(&A->Lock);
    axis_keypair *C = P->Cur, *Pr = P->Prev;
    P->Cur = P->Prev = NULL;
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    if (C) axis_keypair_wipe(C), ExFreePoolWithTag(C, AXIS_TAG);
    if (Pr) axis_keypair_wipe(Pr), ExFreePoolWithTag(Pr, AXIS_TAG);
}
