// SPDX-License-Identifier: MIT
// AXIS data path in the Windows driver (D010 step 2): IP packets from the stack are sealed with
// the core's dataplane.c and sent over WSK; datagrams from WSK are opened and indicated up.
// One peer, IPv4, one packet at a time (batching and lanes per CPU come with step 3).
#include <ndis.h>
#include "axis_nt.h"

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

VOID AxisTx(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls)
{
    for (NET_BUFFER_LIST *L = Nbls; L; L = NET_BUFFER_LIST_NEXT_NBL(L)) {
        for (NET_BUFFER *B = NET_BUFFER_LIST_FIRST_NB(L); B; B = NET_BUFFER_NEXT_NB(B)) {
            ULONG Len = NET_BUFFER_DATA_LENGTH(B);
            UCHAR *W = (Len >= 20 && Len <= 65535) ? AxisSendAlloc(AXIS_OVERHEAD + Len) : NULL;
            if (!W) {
                InterlockedIncrement64(&A->TxDrops);
                continue;
            }
            if (CopyFromMdl(NET_BUFFER_CURRENT_MDL(B), NET_BUFFER_CURRENT_MDL_OFFSET(B), W + AXIS_HDR_LEN, Len) != Len ||
                (W[AXIS_HDR_LEN] >> 4) != 4) {
                InterlockedIncrement64(&A->TxDrops);
                AxisSendFree(W);
                continue;
            }
            ULONG Dst;
            RtlCopyMemory(&Dst, W + AXIS_HDR_LEN + 16, 4);
            KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
            AXIS_PEER *P = &A->Peer;
            axis_buf Buf = { .data = W, .len = Len, .cap = Len + AXIS_OVERHEAD };
            size_t Sealed = 0;
            SOCKADDR_IN To = P->Ep;
            AXIS_SIMD S;
            if (P->Cur && To.sin_addr.s_addr && AipMatch(P, Dst) && AxisSimdBegin(&S)) {
                Sealed = axis_seal_batch_on(P->Cur, &P->Cur->tx, KeGetCurrentProcessorNumberEx(NULL) % AXIS_LANES, &Buf, 1);
                AxisSimdEnd(&S);
            }
            ExReleaseSpinLockShared(&A->Lock, Irql);
            if (!Sealed) {
                InterlockedIncrement64(&A->TxDrops);
                AxisSendFree(W);
                continue;
            }
            InterlockedIncrement64(&A->TxPackets);
            InterlockedAdd64(&A->TxBytes, Buf.len);
            AxisSockSend(A, W, Buf.len, &To);
        }
        NET_BUFFER_LIST_STATUS(L) = NDIS_STATUS_SUCCESS;
    }
}

VOID AxisRx(AXIS_ADAPTER *A, const MDL *Mdl, ULONG Offset, ULONG Len, const SOCKADDR_IN *From)
{
    if (Len < AXIS_OVERHEAD || Len > 65535 || !A->Running) {
        InterlockedIncrement64(&A->RxDrops);
        return;
    }
    UCHAR *W = ExAllocatePool2(POOL_FLAG_NON_PAGED, Len, AXIS_TAG);
    if (!W || CopyFromMdl(Mdl, Offset, W, Len) != Len) {
        InterlockedIncrement64(&A->RxDrops);
        goto free;
    }
    if (W[0] != AXIS_MSG_DATA) { // handshakes, cookies, RESET: the service's (step 4)
        InterlockedIncrement64(&A->RxOther);
        goto free;
    }
    ULONG Idx;
    RtlCopyMemory(&Idx, W + 4, 4);
    axis_buf Buf = { .data = W, .len = Len, .cap = Len };
    uint8_t St = AXIS_EINDEX;
    size_t Ok = 0;
    BOOLEAN Roam = FALSE;
    KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
    AXIS_PEER *P = &A->Peer;
    axis_keypair *K = P->Cur && P->Cur->local_index == Idx ? P->Cur : P->Prev && P->Prev->local_index == Idx ? P->Prev : NULL;
    AXIS_SIMD S;
    if (K && AxisSimdBegin(&S)) {
        Ok = axis_open_batch_on(K, &K->rx, &Buf, 1, &St);
        AxisSimdEnd(&S);
    }
    BOOLEAN Allowed = Ok && Buf.len >= 20 && (W[AXIS_HDR_LEN] >> 4) == 4 && AipMatch(P, *(ULONG UNALIGNED *)(W + AXIS_HDR_LEN + 12));
    Roam = Ok && W[15] == 0 && (P->Ep.sin_addr.s_addr != From->sin_addr.s_addr || P->Ep.sin_port != From->sin_port);
    ExReleaseSpinLockShared(&A->Lock, Irql);
    if (Roam) { // the peer's address follows lane 0 (spec 8.5)
        Irql = ExAcquireSpinLockExclusive(&A->Lock);
        P->Ep.sin_addr = From->sin_addr, P->Ep.sin_port = From->sin_port;
        ExReleaseSpinLockExclusive(&A->Lock, Irql);
    }
    if (!Ok) {
        InterlockedIncrement64(St == AXIS_EAUTH ? &A->RxAuthFail : &A->RxDrops);
        goto free;
    }
    if (!Allowed) { // keepalive, control frame (step 4), or a source outside the peer's allowed IPs
        InterlockedIncrement64(&A->RxOther);
        goto free;
    }
    ULONG IpLen = RtlUshortByteSwap(*(USHORT UNALIGNED *)(W + AXIS_HDR_LEN + 2));
    if (IpLen < 20 || IpLen > Buf.len) {
        InterlockedIncrement64(&A->RxDrops);
        goto free;
    }
    PMDL M = IoAllocateMdl(W, Len, FALSE, FALSE, NULL);
    if (!M) {
        InterlockedIncrement64(&A->RxDrops);
        goto free;
    }
    MmBuildMdlForNonPagedPool(M);
    NET_BUFFER_LIST *L = NdisAllocateNetBufferAndNetBufferList(A->NblPool, 0, 0, M, AXIS_HDR_LEN, IpLen);
    if (!L) {
        IoFreeMdl(M);
        InterlockedIncrement64(&A->RxDrops);
        goto free;
    }
    L->MiniportReserved[0] = W;
    NET_BUFFER_LIST_INFO(L, NetBufferListFrameType) = (PVOID)(ULONG_PTR)RtlUshortByteSwap(0x0800);
    NdisSetNblFlag(L, NDIS_NBL_FLAGS_IS_IPV4);
    InterlockedIncrement(&A->RxOutstanding);
    InterlockedIncrement64(&A->RxPackets);
    InterlockedAdd64(&A->RxBytes, Len);
    NdisMIndicateReceiveNetBufferLists(A->MiniportAdapterHandle, L, NDIS_DEFAULT_PORT_NUMBER, 1,
                                       KeGetCurrentIrql() == DISPATCH_LEVEL ? NDIS_RECEIVE_FLAGS_DISPATCH_LEVEL : 0);
    return;
free:
    if (W)
        ExFreePoolWithTag(W, AXIS_TAG);
}

VOID AxisRxReturn(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls)
{
    while (Nbls) {
        NET_BUFFER_LIST *Next = NET_BUFFER_LIST_NEXT_NBL(Nbls);
        PMDL M = NET_BUFFER_FIRST_MDL(NET_BUFFER_LIST_FIRST_NB(Nbls));
        UCHAR *W = Nbls->MiniportReserved[0];
        NET_BUFFER_LIST_NEXT_NBL(Nbls) = NULL;
        NdisFreeNetBufferList(Nbls);
        IoFreeMdl(M);
        ExFreePoolWithTag(W, AXIS_TAG);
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
