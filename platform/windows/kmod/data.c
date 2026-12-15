// SPDX-License-Identifier: MIT
// AXIS data path in the Windows driver (D010 step 2): IP packets from the stack are sealed with
// the core's dataplane.c and sent over WSK; datagrams from WSK are opened and indicated up.
// Up to 16 peers, dual-stack transport; sends and receives in batches (one extended-state section and one WSK /
// NDIS call per batch). Keys come from the service (D011, ioctl.c); what the data path does not
// handle goes up to it as events: handshakes, unknown indices, keepalives and control frames.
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

static KDEFERRED_ROUTINE TxDpc;
static IO_COMPLETION_ROUTINE TxSent;
static VOID TxDrain(AXIS_TXR *R);

static AXIS_TXR *TxRing(AXIS_ADAPTER *A, UCHAR Lane) // allocated on first use
{
    AXIS_TXR *R = A->TxR[Lane];
    if (R)
        return R;
    R = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*R), AXIS_TAG);
    UCHAR *Mem = R ? ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)AXIS_TXR_SLOTS * AXIS_TXR_SLOT, AXIS_TAG) : NULL;
    PMDL Mdl = Mem ? IoAllocateMdl(Mem, AXIS_TXR_SLOTS * AXIS_TXR_SLOT, FALSE, FALSE, NULL) : NULL;
    ULONG Irps = 0;
    if (Mdl)
        for (; Irps < AXIS_TXR_IRPS && (R->Send[Irps].Irp = IoAllocateIrp(1, FALSE)) != NULL; Irps++)
            R->Send[Irps].R = R;
    if (Irps < AXIS_TXR_IRPS) {
        for (ULONG i = 0; i < Irps; i++)
            IoFreeIrp(R->Send[i].Irp);
        if (Mdl) IoFreeMdl(Mdl);
        if (Mem) ExFreePoolWithTag(Mem, AXIS_TAG);
        if (R) ExFreePoolWithTag(R, AXIS_TAG);
        return NULL;
    }
    MmBuildMdlForNonPagedPool(Mdl);
    KeInitializeSpinLock(&R->Lock);
    R->Mem = Mem, R->Mdl = Mdl, R->Adapter = A, R->Lane = Lane;
    KeInitializeDpc(&R->Dpc, TxDpc, R);
    ULONG Cpus = KeQueryActiveProcessorCountEx(ALL_PROCESSOR_GROUPS);
    PROCESSOR_NUMBER Pn;
    if (Cpus > 1 && NT_SUCCESS(KeGetProcessorNumberFromIndex((1 + Lane) % Cpus, &Pn))) // as the receive lanes
        KeSetTargetProcessorDpcEx(&R->Dpc, &Pn);
    AXIS_TXR *Old = InterlockedCompareExchangePointer((PVOID *)&A->TxR[Lane], R, NULL);
    if (Old) { // another CPU won
        for (ULONG i = 0; i < AXIS_TXR_IRPS; i++)
            IoFreeIrp(R->Send[i].Irp);
        IoFreeMdl(Mdl), ExFreePoolWithTag(Mem, AXIS_TAG), ExFreePoolWithTag(R, AXIS_TAG);
        return Old;
    }
    return R;
}

// Senders: each packet into its lane's ring (copied under the ring lock, so slots fill in order).
// A call bringing a batch for a lane drains it on this CPU at once (formed already, no other CPU
// woken); a packet or two go to the lane's DPC and the call returns: one WskSendMessages per
// packet would hold the sender ~10 us (E020). TCP/IP calls at DISPATCH_LEVEL for application
// sends too, so the IRQL tells nothing. The lists complete at once.
#define AXIS_TX_INLINE 8

VOID AxisTx(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls)
{
    ULONG Count[AXIS_LANES] = { 0 };
    KIRQL Li = ExAcquireSpinLockShared(&A->Lock); // allowed IPs, for each packet's peer
    for (NET_BUFFER_LIST *L = Nbls; L; L = NET_BUFFER_LIST_NEXT_NBL(L)) {
        for (NET_BUFFER *B = NET_BUFFER_LIST_FIRST_NB(L); B; B = NET_BUFFER_NEXT_NB(B)) {
            ULONG Len = NET_BUFFER_DATA_LENGTH(B);
            UCHAR Hdr[44];
            ULONG N = Len < sizeof Hdr ? Len : sizeof Hdr;
            UCHAR *Ip = Len >= 20 ? NdisGetDataBuffer(B, N, Hdr, 1, 0) : NULL;
            AXIS_TXR *R;
            int Pi;
            if (!Ip || Len > AXIS_TXR_SLOT - AXIS_OVERHEAD || (Pi = kc_peer_of(&A->K, Ip, N)) < 0 ||
                !(R = TxRing(A, kc_flow_lane(Ip, N)))) {
                InterlockedIncrement64(&A->TxDrops);
                continue;
            }
            LONG64 T0 = AxisNow();
            KIRQL Irql;
            BOOLEAN Ok = FALSE;
            KeAcquireSpinLock(&R->Lock, &Irql);
            if (R->Head - R->Tail < AXIS_TXR_SLOTS) {
                ULONG Slot = R->Head % AXIS_TXR_SLOTS;
                Ok = CopyFromMdl(NET_BUFFER_CURRENT_MDL(B), NET_BUFFER_CURRENT_MDL_OFFSET(B),
                                 R->Mem + (SIZE_T)Slot * AXIS_TXR_SLOT + AXIS_HDR_LEN, Len) == Len;
                if (Ok)
                    R->Len[Slot] = (USHORT)Len, R->Peer[Slot] = (UCHAR)Pi, R->Head++;
            }
            KeReleaseSpinLock(&R->Lock, Irql);
            AxisProf(A, AXIS_P_TX_COPY, T0, 1);
            if (!Ok) {
                InterlockedIncrement64(&A->TxDrops); // ring full: the sender is ahead of the wire
                continue;
            }
            Count[R->Lane]++;
        }
        NET_BUFFER_LIST_STATUS(L) = NDIS_STATUS_SUCCESS;
    }
    ExReleaseSpinLockShared(&A->Lock, Li);
    for (ULONG l = 0; l < AXIS_LANES; l++) {
        if (!Count[l])
            continue;
        if (Count[l] >= AXIS_TX_INLINE) {
            KIRQL Old;
            KeRaiseIrql(DISPATCH_LEVEL, &Old); // per-processor AEAD copy: stay on this CPU
            TxDrain(A->TxR[l]);
            KeLowerIrql(Old);
        } else
            KeInsertQueueDpc(&A->TxR[l]->Dpc, NULL, NULL);
    }
}

// A lane's send finished: free its slots once every older send has finished too.
_Use_decl_annotations_
static NTSTATUS TxSent(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Dev);
    UNREFERENCED_PARAMETER(Irp);
    AXIS_TXR_SEND *S = Ctx;
    AXIS_TXR *R = S->R;
    KIRQL Irql;
    BOOLEAN More;
    InterlockedExchange(&S->Done, 1);
    KeAcquireSpinLock(&R->Lock, &Irql);
    while (R->SendHead != R->SendTail && R->Send[R->SendHead % AXIS_TXR_IRPS].Done) {
        AXIS_TXR_SEND *O = &R->Send[R->SendHead++ % AXIS_TXR_IRPS];
        R->Tail = O->End, O->Done = 0;
    }
    More = R->Sealed != R->Head;
    KeReleaseSpinLock(&R->Lock, Irql);
    if (More)
        KeInsertQueueDpc(&R->Dpc, NULL, NULL);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

// One round: what was filled since the last, sealed in one section and sent in one WskSendMessages.
// FALSE if there was nothing to claim or every send is in flight. DISPATCH_LEVEL, drainer only.
static BOOLEAN TxRound(AXIS_TXR *R)
{
    AXIS_ADAPTER *A = R->Adapter;
    KeAcquireSpinLockAtDpcLevel(&R->Lock);
    ULONG First = R->Sealed, End = R->Head;
    if (First == End || R->SendTail - R->SendHead >= AXIS_TXR_IRPS) {
        KeReleaseSpinLockFromDpcLevel(&R->Lock);
        return FALSE;
    }
    UCHAR Pi = R->Peer[First % AXIS_TXR_SLOTS];
    for (ULONG c = First + 1; c != End; c++) // one peer per round: one destination per WSK call
        if (R->Peer[c % AXIS_TXR_SLOTS] != Pi) {
            End = c;
            break;
        }
    R->Sealed = End;
    AXIS_TXR_SEND *S = &R->Send[R->SendTail++ % AXIS_TXR_IRPS];
    S->End = End, S->Done = 0;
    KeReleaseSpinLockFromDpcLevel(&R->Lock);

    ULONG N = 0, K = 0;
    size_t Sealed = 0;
    SOCKADDR_IN6 To = { .sin6_family = AF_INET6 };
    axis_kif_ep Ep = { 0 };
    for (ULONG c = First; c != End; c++, N++) {
        ULONG Slot = c % AXIS_TXR_SLOTS;
        UCHAR *W = R->Mem + (SIZE_T)Slot * AXIS_TXR_SLOT;
        R->Buf[K].data = W, R->Buf[K].len = R->Len[Slot], R->Buf[K].cap = R->Len[Slot] + AXIS_OVERHEAD, R->Slot[K++] = Slot;
    }
    ExAcquireSpinLockSharedAtDpcLevel(&A->Lock);
    LONG64 T0 = AxisNow();
    if (K) // no send key: kc_seal counts it, the service starts a handshake (D011)
        Sealed = kc_seal(&A->K, AXIS_KP_CPU(), Pi, R->Lane, R->Buf, K, &Ep);
    AxisProf(A, AXIS_P_TX_SEAL, T0, Sealed);
    ExReleaseSpinLockSharedFromDpcLevel(&A->Lock);
    To.sin6_port = Ep.port;
    axis_ep_unpack(&To.sin6_addr, &Ep);
    InterlockedAdd64(&A->TxDrops, (LONG64)(N - Sealed));
    LONG64 Bytes = 0;
    for (size_t i = 0; i < Sealed; i++) {
        WSK_BUF_LIST *E = &R->List[R->Slot[i]];
        E->Next = i + 1 < Sealed ? &R->List[R->Slot[i + 1]] : NULL;
        E->Buffer.Mdl = R->Mdl, E->Buffer.Offset = R->Slot[i] * AXIS_TXR_SLOT, E->Buffer.Length = R->Buf[i].len;
        Bytes += R->Buf[i].len;
    }
    LONG64 T1 = AxisNow();
    if (!Sealed || !AxisSockSendList(A, S->Irp, &R->List[R->Slot[0]], &To, TxSent, S)) {
        if (Sealed)
            InterlockedAdd64(&A->TxDrops, (LONG64)Sealed), Sealed = 0;
        TxSent(NULL, S->Irp, S); // nothing on the wire: the slots are free now
    }
    AxisProf(A, AXIS_P_TX_SUBMIT, T1, Sealed);
    InterlockedAdd64(&A->TxPackets, (LONG64)Sealed);
    InterlockedAdd64(&A->TxBytes, Bytes);
    return TRUE;
}

// One drainer per lane at a time, so the lane's packets leave in the order they were filled.
static VOID TxDrain(AXIS_TXR *R) // DISPATCH_LEVEL
{
    if (InterlockedCompareExchange(&R->Busy, 1, 0))
        return; // the drainer at work takes ours too
    for (;;) {
        while (TxRound(R)) {}
        InterlockedExchange(&R->Busy, 0);
        // a sender may have filled slots after our last round and seen Busy set
        if (ReadAcquire((LONG *)&R->Head) == ReadAcquire((LONG *)&R->Sealed) || R->SendTail - R->SendHead >= AXIS_TXR_IRPS ||
            InterlockedCompareExchange(&R->Busy, 1, 0))
            return;
    }
}

_Use_decl_annotations_
static VOID TxDpc(PKDPC Dpc, PVOID Ctx, PVOID A1, PVOID A2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(A1);
    UNREFERENCED_PARAMETER(A2);
    TxDrain(Ctx);
}

VOID AxisTxRingsFree(AXIS_ADAPTER *A) // the socket is closed: every send has completed
{
    for (ULONG l = 0; l < AXIS_LANES; l++)
        if (A->TxR[l])
            KeRemoveQueueDpc(&A->TxR[l]->Dpc);
    KeFlushQueuedDpcs();
    for (ULONG l = 0; l < AXIS_LANES; l++) {
        AXIS_TXR *R = A->TxR[l];
        if (!R)
            continue;
        for (ULONG i = 0; i < AXIS_TXR_IRPS; i++)
            IoFreeIrp(R->Send[i].Irp);
        IoFreeMdl(R->Mdl), ExFreePoolWithTag(R->Mem, AXIS_TAG), ExFreePoolWithTag(R, AXIS_TAG);
        A->TxR[l] = NULL;
    }
}

// One indicated NBL: its MDL chain points into these receive buffers (one for a single packet,
// several for a coalesced TCP run).
typedef struct { ULONG N; UCHAR *W[1]; } RX_CTX;

// Opens N datagrams in one extended-state section with the kernel core (kcore.c): authenticated
// IP packets the peer may send go to Out (in input order) with their sequence; the core gives
// the service what is its (handshakes, unknown indices, frames); the rest is freed.
static ULONG RxOpen(AXIS_ADAPTER *A, RX_ITEM *It, ULONG N, RX_OPEN *Out)
{
    kc_rx R[AXIS_RX_BATCH];
    ULONG Ok = 0;
    for (ULONG i = 0; i < N; i++)
        R[i] = (kc_rx){ .w = It[i].W, .len = It[i].Len, .from = It[i].From };
    KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
    kc_open(&A->K, AXIS_KP_CPU(), R, N);
    ExReleaseSpinLockShared(&A->Lock, Irql);
    for (ULONG i = 0; i < N; i++) {
        switch (R[i].verdict) {
        case KC_RX_DELIVER:
            Out[Ok].W = R[i].w, Out[Ok].Pk = R[i].w + AXIS_HDR_LEN, Out[Ok].Pl = R[i].pl, Out[Ok++].Seq = R[i].seq;
            InterlockedAdd64(&A->RxBytes, R[i].len);
            continue;
        case KC_RX_TAKEN: InterlockedIncrement64(&A->RxOther); break;
        case KC_RX_AUTH: InterlockedIncrement64(&A->RxAuthFail); break;
        default: InterlockedIncrement64(&A->RxDrops);
        }
        ExFreePoolWithTag(R[i].w, AXIS_TAG);
    }
    return Ok;
}

static size_t Singles(axis_gro_group *G, uint16_t *Next, ULONG N) // no coalescing: one group per packet
{
    for (ULONG i = 0; i < N; i++)
        G[i] = (axis_gro_group){ .head = (uint16_t)i, .count = 1 }, Next[i] = AXIS_GRO_END;
    return N;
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
        BOOLEAN Rsc = ReadNoFence(&A->RscOn) != 0;
        for (ULONG i = 0; i < Ok; i++) {
            Pk[i] = O[Base + i].Pk, Pl[i] = O[Base + i].Pl;
            if (Pk[i][0] >> 4 == 6) Rsc = FALSE; // the adapter advertises IPv4 RSC only
        }
        InterlockedAdd64(&A->RxPackets, Ok);
        axis_gro_group G[AXIS_RX_BATCH];
        uint16_t Next[AXIS_RX_BATCH];
        size_t Ng = Rsc ? axis_gro(Pk, Pl, Ok, 0, G, Next) // TCP runs; headers rewritten in the first packet
                                           : Singles(G, Next, Ok);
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
            BOOLEAN V6 = Pk[G[g].head][0] >> 4 == 6;
            NET_BUFFER_LIST_INFO(L, NetBufferListFrameType) = (PVOID)(ULONG_PTR)RtlUshortByteSwap(V6 ? 0x86dd : 0x0800);
            NdisSetNblFlag(L, (V6 ? NDIS_NBL_FLAGS_IS_IPV6 : NDIS_NBL_FLAGS_IS_IPV4));
            NDIS_TCP_IP_CHECKSUM_NET_BUFFER_LIST_INFO *Ck =
                (NDIS_TCP_IP_CHECKSUM_NET_BUFFER_LIST_INFO *)&NET_BUFFER_LIST_INFO(L, TcpIpChecksumNetBufferListInfo);
            Ck->Value = 0; // authenticated end to end: no software checksum check in the stack
            Ck->Receive.TcpChecksumSucceeded = Ck->Receive.UdpChecksumSucceeded = 1;
            Ck->Receive.IpChecksumSucceeded = !V6;
            if (G[g].count > 1) {
                // axis_gro leaves the TCP checksum field holding the pseudo-header sum (Linux GSO), so
                // say it is not a valid value; the IPv4 checksum is recomputed. Segments join only with
                // identical options, so the timestamp is the latest one and RscTcpTimestampDelta is 0.
                Ck->Receive.TcpChecksumValueInvalid = 1;
                NDIS_RSC_NBL_INFO *R = (NDIS_RSC_NBL_INFO *)&NET_BUFFER_LIST_INFO(L, TcpRecvSegCoalesceInfo);
                R->Value = 0;
                R->Info.CoalescedSegCount = G[g].count;
                InterlockedIncrement64(&A->RxCoalesced);
                InterlockedAdd64(&A->RscPkts, G[g].count);
                InterlockedAdd64(&A->RscOctets, Total);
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
    }
}

// Resequencing per lane, after authentication, with the core's axis_reseq (dataplane.c): one
// flow handed to several CPUs at once arrives interleaved, and TCP took every reordering for a
// loss (E020). A gap waits at most AXIS_GAP_WAIT.
#define AXIS_GAP_WAIT 10000 // 1 ms in 100 ns units (precise interrupt time, high-resolution timer)

static __forceinline LONGLONG Now(VOID)
{
    ULONG64 Qpc;
    return (LONGLONG)KeQueryInterruptTimePrecise(&Qpc);
}

// an opened packet back from its buffer: the header holds the sequence, the IP header the length
static RX_OPEN Opened(UCHAR *W)
{
    RX_OPEN O = { .W = W, .Pk = W + AXIS_HDR_LEN, .Seq = *(uint64_t UNALIGNED *)(W + 8) & AXIS_SEQ_MASK };
    O.Pl = RtlUshortByteSwap(*(USHORT UNALIGNED *)(W + AXIS_HDR_LEN + 2));
    return O;
}

static VOID RxDrain(AXIS_ADAPTER *A, AXIS_RXQ *Q)
{
    RX_OPEN Op[AXIS_RX_BATCH];
    void *In[AXIS_RX_BATCH];
    uint64_t Seq[AXIS_RX_BATCH];
    KIRQL Irql;
    KeAcquireSpinLock(&Q->Lock, &Irql);
    if (Q->Busy) { // the CPU draining it will take ours too
        KeReleaseSpinLock(&Q->Lock, Irql);
        return;
    }
    Q->Busy = TRUE;
    for (;;) {
        ULONG N = 0;
        while (N < AXIS_RX_BATCH && Q->Tail != Q->Head)
            Op[N++] = Q->Ring[Q->Tail++ % AXIS_RXQ_LEN];
        KeReleaseSpinLock(&Q->Lock, Irql);
        for (ULONG i = 0; i < N; i++)
            In[i] = Op[i].W, Seq[i] = Op[i].Seq;
        LONG64 Tr = AxisNow();
        size_t No = axis_reseq_push(&Q->Reseq, In, Seq, N, (uint64_t)Now(), AXIS_GAP_WAIT, Q->OutW);
        AxisProf(A, AXIS_P_RX_RESEQ, Tr, N);
        for (size_t i = 0; i < No; i++)
            Q->Out[i] = Opened(Q->OutW[i]);
        if (No)
            RxDeliver(A, Q->Out, (ULONG)No);
        KeAcquireSpinLock(&Q->Lock, &Irql);
        if (Q->Tail == Q->Head)
            break;
    }
    if (Q->Reseq.held && Q->Timer) // come back when the gap has waited long enough, even if nothing else arrives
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
        for (ULONG k = 0; k < AXIS_RESEQ_WINDOW; k++)
            if (Q->Reseq.hold[k])
                ExFreePoolWithTag(Q->Reseq.hold[k], AXIS_TAG), Q->Reseq.hold[k] = NULL;
        RtlZeroMemory(&Q->Reseq, sizeof Q->Reseq);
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
        if (!Ind->Buffer.Mdl || !Ind->RemoteAddress || Ind->RemoteAddress->sa_family != AF_INET6 ||
            ((SOCKADDR_IN6 *)Ind->RemoteAddress)->sin6_scope_id || Len < 1 ||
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
        SOCKADDR_IN6 *From = (SOCKADDR_IN6 *)Ind->RemoteAddress;
        It[N].W = W, It[N].Len = Len;
        axis_ep_pack(&It[N].From, &From->sin6_addr, From->sin6_port);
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
