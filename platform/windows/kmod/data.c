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

// Lane of an IPv4 packet: a hash of its flow (addresses, protocol, ports), so one flow keeps one
// lane (D006 / D007, as the Linux module).
static UCHAR FlowLane(const UCHAR *Ip, ULONG Len)
{
    ULONG H = *(ULONG UNALIGNED *)(Ip + 12) * 0x9E3779B1u ^ *(ULONG UNALIGNED *)(Ip + 16) * 0x85EBCA77u ^ Ip[9];
    ULONG Hl = (Ip[0] & 15) * 4;
    if ((Ip[9] == 6 || Ip[9] == 17) && Len >= Hl + 4)
        H ^= *(ULONG UNALIGNED *)(Ip + Hl) * 0xC2B2AE3Du;
    H ^= H >> 15;
    return (UCHAR)(H % AXIS_LANES);
}

// Seals the packets of one NDIS send call in one buffer and sends them with one WskSendMessages
// per lane, each lane sealing and submitting under its lock so a flow's packets leave in order;
// one extended-state section for the batch (as wireguard-nt batches its sends).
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
    ULONG Off = 0, M = 0, Count[AXIS_LANES] = { 0 };
    LONG64 T0 = AxisNow();
    for (ULONG i = 0; i < N; i++) {
        ULONG Len = NET_BUFFER_DATA_LENGTH(Nb[i]);
        UCHAR *W = T->Data + Off;
        if (CopyFromMdl(NET_BUFFER_CURRENT_MDL(Nb[i]), NET_BUFFER_CURRENT_MDL_OFFSET(Nb[i]), W + AXIS_HDR_LEN, Len) != Len ||
            (W[AXIS_HDR_LEN] >> 4) != 4) { // IPv4 only in this step
            InterlockedIncrement64(&A->TxDrops);
            continue;
        }
        T->Lane[M] = FlowLane(W + AXIS_HDR_LEN, Len);
        Count[T->Lane[M]]++;
        T->Buf[M].data = W, T->Buf[M].len = Len, T->Buf[M].cap = Len + AXIS_OVERHEAD;
        T->Off[M++] = Off;
        Off += ALIGN_UP_BY(Len + AXIS_OVERHEAD, 16);
    }
    AxisProf(A, AXIS_P_TX_COPY, T0, M);
    // group by lane, keeping each lane's packets in their original order (List is scratch here)
    ULONG Start[AXIS_LANES], Pos[AXIS_LANES];
    for (ULONG l = 0, s = 0; l < AXIS_LANES; l++)
        Start[l] = Pos[l] = s, s += Count[l];
    axis_buf *B2 = (axis_buf *)T->List; // List is at least as large as N axis_bufs (AxisTxAlloc)
    ULONG Off2[AXIS_TX_BATCH];
    for (ULONG i = 0; i < M; i++) {
        ULONG d = Pos[T->Lane[i]]++;
        B2[d] = T->Buf[i], Off2[d] = T->Off[i];
    }
    RtlCopyMemory(T->Buf, B2, M * sizeof(axis_buf));
    RtlCopyMemory(T->Off, Off2, M * sizeof(ULONG));

    LONG64 Packets = 0, Bytes = 0;
    KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
    AXIS_PEER *P = &A->Peer;
    AXIS_KP *K = P->Cur;
    T->To = P->Ep;
    AXIS_SIMD S;
    if (K && T->To.sin_addr.s_addr && M && AxisSimdBegin(&S)) {
        axis_aead *Tx = &K->Tx[AXIS_KP_CPU()];
        for (ULONG l = 0; l < AXIS_LANES; l++) {
            if (!Count[l])
                continue;
            ULONG F = Start[l], Ok = 0;
            for (ULONG i = F; i < F + Count[l]; i++) // the peer's allowed IPs (one peer in this step)
                if (AipMatch(P, *(ULONG UNALIGNED *)(T->Buf[i].data + AXIS_HDR_LEN + 16)))
                    T->Buf[F + Ok] = T->Buf[i], T->Off[F + Ok++] = T->Off[i];
            if (!Ok)
                continue;
            KeAcquireSpinLockAtDpcLevel(&A->LaneLock[l]);
            LONG64 Ts = AxisNow();
            size_t Sealed = axis_seal_batch_on(&K->Kp, Tx, l, T->Buf + F, Ok);
            AxisProf(A, AXIS_P_TX_SEAL, Ts, Sealed);
            Ts = AxisNow();
            BOOLEAN Sent = Sealed && AxisSockSendRange(A, T, F, (ULONG)Sealed, l);
            AxisProf(A, AXIS_P_TX_SUBMIT, Ts, Sealed);
            if (Sent) {
                Packets += Sealed;
                for (ULONG i = F; i < F + Sealed; i++)
                    Bytes += T->Buf[i].len;
            }
            KeReleaseSpinLockFromDpcLevel(&A->LaneLock[l]);
        }
        AxisSimdEnd(&S);
    }
    ExReleaseSpinLockShared(&A->Lock, Irql);
    InterlockedAdd64(&A->TxDrops, M - Packets);
    InterlockedAdd64(&A->TxPackets, Packets);
    InterlockedAdd64(&A->TxBytes, Bytes);
    AxisTxPut(T); // the batch's own reference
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



// One indicated NBL: its MDL chain points into these receive buffers (one for a single packet,
// several for a coalesced TCP run).
typedef struct { ULONG N; UCHAR *W[1]; } RX_CTX;

// Opens N datagrams of one lane in one extended-state section. Authenticated IPv4 packets the
// peer may send go to Out (in input order) with their sequence; the rest are freed.
static ULONG RxOpen(AXIS_ADAPTER *A, RX_ITEM *It, ULONG N, RX_OPEN *Out)
{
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
        AXIS_KP *K = P->Cur && P->Cur->Kp.local_index == Idx ? P->Cur : P->Prev && P->Prev->Kp.local_index == Idx ? P->Prev : NULL;
        axis_buf Buf = { .data = W, .len = It[i].Len, .cap = It[i].Len };
        uint8_t St = AXIS_EINDEX;
        uint64_t Seq = *(uint64_t UNALIGNED *)(W + 8) & AXIS_SEQ_MASK; // read before the open (header stays)
        if (!K || !Simd || !axis_open_batch_on(&K->Kp, &K->Rx[AXIS_KP_CPU()], &Buf, 1, &St)) {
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
        Out[Ok].W = W, Out[Ok].Pk = W + AXIS_HDR_LEN, Out[Ok].Pl = IpLen, Out[Ok++].Seq = Seq;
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
    return Ok;
}

// Deferred sends (axis_nt.h AXIS_DEFER): a lane's drain holds the sends TCP/IP makes while it
// indicates (ACKs) and sends them together, at AXIS_DEFER_MAX held and when the drain ends.
#define AXIS_DEFER_MAX 16

static AXIS_DEFER *DeferOf(AXIS_ADAPTER *A) // DISPATCH_LEVEL
{
    return A->Defer ? &A->Defer[KeGetCurrentProcessorNumberEx(NULL)] : NULL;
}

static VOID DeferBegin(AXIS_ADAPTER *A)
{
    AXIS_DEFER *D = DeferOf(A);
    if (D)
        D->On = TRUE, D->Head = NULL, D->Tail = &D->Head, D->Held = 0;
}

static VOID DeferFlush(AXIS_ADAPTER *A, ULONG AtLeast)
{
    AXIS_DEFER *D = DeferOf(A);
    if (!D || !D->Head || D->Held < AtLeast)
        return;
    NET_BUFFER_LIST *L = D->Head;
    D->Head = NULL, D->Tail = &D->Head, D->Held = 0;
    AxisSendNbls(A, L, TRUE);
}

static VOID DeferEnd(AXIS_ADAPTER *A)
{
    DeferFlush(A, 0);
    AXIS_DEFER *D = DeferOf(A);
    if (D)
        D->On = FALSE;
}

// Indicates opened packets in the given order: consecutive TCP segments of a flow coalesced with
// the core's axis_gro (GRO rules, E011) into RSC indications without copying (an MDL chain over
// the segments' payloads); one indication call per chunk.
static VOID RxDeliver(AXIS_ADAPTER *A, RX_OPEN *O, ULONG N)
{
    for (ULONG Base = 0; Base < N; Base += AXIS_RX_BATCH) {
        ULONG Ok = min(N - Base, AXIS_RX_BATCH);
        LONG64 Tb = AxisNow();
        uint8_t *Pk[AXIS_RX_BATCH];
        uint32_t Pl[AXIS_RX_BATCH];
        for (ULONG i = 0; i < Ok; i++)
            Pk[i] = O[Base + i].Pk, Pl[i] = O[Base + i].Pl;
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
                    C->W[k] = O[Base + x].W, C->N = k + 1;
                PMDL M = Bad ? NULL : IoAllocateMdl(Pk[x] + Skip, Pl[x] - Skip, FALSE, FALSE, NULL);
                if (!M) {
                    Bad = 1;
                    if (!C)
                        ExFreePoolWithTag(O[Base + x].W, AXIS_TAG);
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
            continue;
        InterlockedAdd(&A->RxOutstanding, (LONG)Up);
        AxisProf(A, AXIS_P_RX_BUILD, Tb, Ok);
        LONG64 Ti = AxisNow();
        NdisMIndicateReceiveNetBufferLists(A->MiniportAdapterHandle, Head, NDIS_DEFAULT_PORT_NUMBER, Up,
                                           KeGetCurrentIrql() == DISPATCH_LEVEL ? NDIS_RECEIVE_FLAGS_DISPATCH_LEVEL : 0);
        AxisProf(A, AXIS_P_RX_INDICATE, Ti, Ok); // TCP/IP runs inside the indication
        DeferFlush(A, AXIS_DEFER_MAX); // sends TCP/IP made meanwhile (ACKs), once enough are held
    }
}

// Resequencing per lane, after authentication (only authenticated sequences are trusted): packets
// go up in sequence order; a gap waits at most AXIS_GAP_WAIT, or until it spans the hold window,
// then is skipped (a lost packet). A virtual switch or RSS spreading hands one flow to several
// CPUs at once and the datagrams arrive interleaved; TCP takes that for loss (measured: every
// retransmission a DSACKed duplicate). Only the lane's drainer touches this state.
#define AXIS_GAP_WAIT 10000 // 1 ms in 100 ns units (precise interrupt time, high-resolution timer)

static __forceinline LONGLONG Now(VOID)
{
    ULONG64 Qpc;
    return (LONGLONG)KeQueryInterruptTimePrecise(&Qpc);
}

static VOID HoldFlush(AXIS_RXQ *Q, RX_OPEN *Out, ULONG *No) // everything held, in sequence order
{
    for (ULONG k = 0; Q->Held && k < AXIS_REORDER; k++, Q->Next++) {
        RX_OPEN *H = &Q->Hold[Q->Next % AXIS_REORDER];
        if (H->W)
            Out[(*No)++] = *H, H->W = NULL, Q->Held--;
    }
    Q->GapSince = 0;
}

static VOID Reseq(AXIS_RXQ *Q, RX_OPEN *In, ULONG N, RX_OPEN *Out, ULONG *No)
{
    for (ULONG i = 0; i < N; i++) {
        uint64_t s = In[i].Seq;
        if (!Q->Init)
            Q->Next = s, Q->Init = TRUE;
        if (s < Q->Next) { // later than a gap already skipped: up at once
            Out[(*No)++] = In[i];
            continue;
        }
        if (s - Q->Next >= AXIS_REORDER) // beyond the window: give up on the gap
            HoldFlush(Q, Out, No), Q->Next = s;
        if (s == Q->Next) {
            Out[(*No)++] = In[i], Q->Next++;
            while (Q->Held && Q->Hold[Q->Next % AXIS_REORDER].W) {
                RX_OPEN *H = &Q->Hold[Q->Next % AXIS_REORDER];
                Out[(*No)++] = *H, H->W = NULL, Q->Held--, Q->Next++;
            }
            if (!Q->Held)
                Q->GapSince = 0;
            continue;
        }
        RX_OPEN *H = &Q->Hold[s % AXIS_REORDER];
        if (H->W) { // the same sequence twice cannot pass the replay window; keep the first
            ExFreePoolWithTag(In[i].W, AXIS_TAG);
            continue;
        }
        *H = In[i], Q->Held++;
        if (!Q->GapSince)
            Q->GapSince = Now();
    }
}

static VOID RxDrain(AXIS_ADAPTER *A, AXIS_RXQ *Q)
{
    RX_OPEN Op[AXIS_RX_BATCH];
    KIRQL Irql;
    KeAcquireSpinLock(&Q->Lock, &Irql);
    if (Q->Busy) { // the CPU draining it will take ours too
        KeReleaseSpinLock(&Q->Lock, Irql);
        return;
    }
    Q->Busy = TRUE;
    DeferBegin(A);
    for (;;) {
        ULONG N = 0, No = 0;
        while (N < AXIS_RX_BATCH && Q->Tail != Q->Head)
            Op[N++] = Q->Ring[Q->Tail++ % AXIS_RXQ_LEN];
        KeReleaseSpinLock(&Q->Lock, Irql);
        LONG64 Tr = AxisNow();
        Reseq(Q, Op, N, Q->Out, &No);
        AxisProf(A, AXIS_P_RX_RESEQ, Tr, N);
        if (Q->Held && Now() - Q->GapSince >= AXIS_GAP_WAIT)
            HoldFlush(Q, Q->Out, &No);
        if (No)
            RxDeliver(A, Q->Out, No);
        KeAcquireSpinLock(&Q->Lock, &Irql);
        if (Q->Tail == Q->Head)
            break;
    }
    KeReleaseSpinLock(&Q->Lock, Irql);
    DeferEnd(A); // the rest of the held sends
    KeAcquireSpinLock(&Q->Lock, &Irql);
    if (Q->Held && Q->Timer) // come back when the gap has waited long enough, even if nothing else arrives
        ExSetTimer(Q->Timer, -AXIS_GAP_WAIT, 0, NULL);
    Q->Busy = FALSE;
    KeReleaseSpinLock(&Q->Lock, Irql);
}

// Each lane drains in a DPC bound to one processor: indications of one flow then always come from
// the same CPU. Indicated from whichever CPU won the queue, consecutive batches went up from
// different CPUs and TCP/IP reordered them again (the sender saw 25x WireGuardNT's reordering).
static KDEFERRED_ROUTINE LaneDpc;
_Use_decl_annotations_
static VOID LaneDpc(PKDPC Dpc, PVOID Ctx, PVOID A1, PVOID A2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(A1);
    UNREFERENCED_PARAMETER(A2);
    AXIS_RXQ *Q = Ctx;
    RxDrain(Q->Adapter, Q);
}

static EXT_CALLBACK GapTimer;
_Use_decl_annotations_
static VOID GapTimer(PEX_TIMER Timer, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Timer);
    KeInsertQueueDpc(&((AXIS_RXQ *)Ctx)->Dpc, NULL, NULL);
}

VOID AxisRxQueuesInit(AXIS_ADAPTER *A)
{
    ULONG Cpus = KeQueryActiveProcessorCountEx(ALL_PROCESSOR_GROUPS);
    for (ULONG l = 0; l < AXIS_LANES; l++) {
        AXIS_RXQ *Q = &A->RxQ[l];
        KeInitializeSpinLock(&Q->Lock);
        Q->Adapter = A;
        KeInitializeDpc(&Q->Dpc, LaneDpc, Q);
        PROCESSOR_NUMBER Pn;
        if (Cpus > 1 && NT_SUCCESS(KeGetProcessorNumberFromIndex((1 + l) % Cpus, &Pn))) // spare CPU 0
            KeSetTargetProcessorDpcEx(&Q->Dpc, &Pn);
        Q->Timer = ExAllocateTimer(GapTimer, Q, EX_TIMER_HIGH_RESOLUTION); // NULL: gaps end with the next arrival
    }
}

VOID AxisRxQueuesFree(AXIS_ADAPTER *A) // the socket is closed: nothing adds to the queues now
{
    for (ULONG l = 0; l < AXIS_LANES; l++)
        if (A->RxQ[l].Timer)
            ExDeleteTimer(A->RxQ[l].Timer, TRUE, TRUE, NULL), A->RxQ[l].Timer = NULL;
    for (ULONG l = 0; l < AXIS_LANES; l++)
        KeRemoveQueueDpc(&A->RxQ[l].Dpc);
    KeFlushQueuedDpcs();
    for (ULONG l = 0; l < AXIS_LANES; l++) {
        AXIS_RXQ *Q = &A->RxQ[l];
        while (Q->Tail != Q->Head)
            ExFreePoolWithTag(Q->Ring[Q->Tail++ % AXIS_RXQ_LEN].W, AXIS_TAG);
        for (ULONG k = 0; k < AXIS_REORDER; k++)
            if (Q->Hold[k].W)
                ExFreePoolWithTag(Q->Hold[k].W, AXIS_TAG), Q->Hold[k].W = NULL;
        Q->Held = 0, Q->Init = FALSE;
    }
}

// Opened packets to their lanes' queues (the lane is the counter's top byte), then the lanes'
// DPCs deliver them in order.
static USHORT RxQueue(AXIS_ADAPTER *A, RX_ITEM *It, ULONG N)
{
    RX_OPEN Op[AXIS_RX_BATCH];
    USHORT Touched = 0;
    LONG64 T0 = AxisNow();
    ULONG Ok = RxOpen(A, It, N, Op);
    AxisProf(A, AXIS_P_RX_OPEN, T0, N);
    T0 = AxisNow();
    for (ULONG i = 0; i < Ok; i++) {
        AXIS_RXQ *Q = &A->RxQ[Op[i].W[15]];
        KIRQL Irql;
        BOOLEAN In = FALSE;
        KeAcquireSpinLock(&Q->Lock, &Irql);
        if (Q->Head - Q->Tail < AXIS_RXQ_LEN)
            Q->Ring[Q->Head++ % AXIS_RXQ_LEN] = Op[i], In = TRUE;
        KeReleaseSpinLock(&Q->Lock, Irql);
        if (!In) {
            InterlockedIncrement64(&A->RxDrops);
            ExFreePoolWithTag(Op[i].W, AXIS_TAG);
            continue;
        }
        Touched |= (USHORT)(1u << (Q - A->RxQ));
    }
    AxisProf(A, AXIS_P_RX_QUEUE, T0, Ok);
    return Touched;
}

// The datagrams of one WSK receive event: copied out and opened here, on the receiving CPU (each
// processor has its own AEAD copy; a lane's replay window has its own lock), so opening runs in
// parallel; delivery stays serial per lane (as WireGuard: parallel decryption, ordered delivery).
VOID AxisRxIndications(AXIS_ADAPTER *A, PWSK_DATAGRAM_INDICATION Ind)
{
    RX_ITEM It[AXIS_RX_BATCH];
    ULONG N = 0;
    USHORT Touched = 0;
    for (; Ind; Ind = Ind->Next) {
        ULONG Len = (ULONG)Ind->Buffer.Length;
        if (!Ind->Buffer.Mdl || !Ind->RemoteAddress || Ind->RemoteAddress->sa_family != AF_INET || Len < AXIS_OVERHEAD ||
            Len > 65535 || !ReadAcquire(&A->Running)) {
            InterlockedIncrement64(&A->RxDrops);
            continue;
        }
        LONG64 Tc = AxisNow();
        UCHAR *W = ExAllocatePool2(POOL_FLAG_NON_PAGED, Len, AXIS_TAG);
        BOOLEAN Copied = W && CopyFromMdl(Ind->Buffer.Mdl, (ULONG)Ind->Buffer.Offset, W, Len) == Len;
        AxisProf(A, AXIS_P_RX_COPY, Tc, 1);
        if (!Copied) {
            InterlockedIncrement64(&A->RxDrops);
            if (W) ExFreePoolWithTag(W, AXIS_TAG);
            continue;
        }
        if (W[0] != AXIS_MSG_DATA || W[15] >= AXIS_LANES) { // handshakes, cookies, RESET: the service's (step 4)
            InterlockedIncrement64(&A->RxOther);
            ExFreePoolWithTag(W, AXIS_TAG);
            continue;
        }
        It[N].W = W, It[N].Len = Len, It[N].From = *(SOCKADDR_IN *)Ind->RemoteAddress;
        if (++N == AXIS_RX_BATCH)
            Touched |= RxQueue(A, It, N), N = 0;
    }
    if (N)
        Touched |= RxQueue(A, It, N);
    for (ULONG l = 0; l < AXIS_LANES; l++)
        if (Touched & (1u << l))
            KeInsertQueueDpc(&A->RxQ[l].Dpc, NULL, NULL); // delivered on the lane's processor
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
    AXIS_KP *C = P->Cur, *Pr = P->Prev;
    P->Cur = P->Prev = NULL;
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    AxisKpFree(C);
    AxisKpFree(Pr);
}
