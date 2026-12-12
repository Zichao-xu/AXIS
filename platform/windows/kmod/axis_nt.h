// SPDX-License-Identifier: MIT
#pragma once
#include <ndis.h>
#include <wsk.h>
#include "axis/dataplane.h"
#include "axis_ioctl.h"

#define AXIS_NT_MTU 1420
#define AXIS_NT_LINK_SPEED 100000000000ULL // 100 Gb/s, as reported to the stack
#define AXIS_TAG 'sixA'

// A session keypair with one AEAD copy per processor: an axis_aead keeps GHASH state and must not
// be used by two CPUs at once (aead.h). Users hold the adapter lock (DISPATCH_LEVEL), so the
// processor index is stable while they use its copy.
typedef struct _AXIS_KP {
    axis_keypair Kp;
    ULONG Cpus;
    axis_aead *Tx, *Rx; // Cpus entries each
} AXIS_KP;
AXIS_KP *AxisKpNew(const UCHAR TxKey[32], const UCHAR RxKey[32], ULONG LocalIndex, ULONG RemoteIndex);
VOID AxisKpFree(AXIS_KP *K);
#define AXIS_KP_CPU() KeGetCurrentProcessorNumberEx(NULL)

typedef struct _AXIS_PEER {
    AXIS_KP *Cur, *Prev; // replaced under the adapter's lock held exclusive; used under it shared
    SOCKADDR_IN Ep;
    ULONG NAip;
    struct { ULONG Addr; ULONG Mask; } Aip[AXIS_IOC_AIPS]; // host order
} AXIS_PEER;

typedef struct { UCHAR *W; ULONG Len; SOCKADDR_IN From; } RX_ITEM; // a received datagram
typedef struct { UCHAR *W; uint8_t *Pk; uint32_t Pl; uint64_t Seq; } RX_OPEN; // opened: IP packet Pk of Pl bytes in W
#define AXIS_RX_BATCH 64 // datagrams opened per extended-state section
#define AXIS_RXQ_LEN 512
#define AXIS_REORDER 256 // per-lane resequencing window (data.c Reseq)
struct _AXIS_ADAPTER;
typedef struct { // one lane's receive queue and resequencer (data.c)
    KSPIN_LOCK Lock;
    ULONG Head, Tail;
    BOOLEAN Busy, Init;
    RX_OPEN Ring[AXIS_RXQ_LEN]; // opened packets, in arrival order
    uint64_t Next;        // next sequence to indicate
    ULONG Held;
    LONGLONG GapSince;    // interrupt time the oldest gap opened
    RX_OPEN Hold[AXIS_REORDER];
    RX_OPEN Out[AXIS_RX_BATCH + AXIS_REORDER];
    PEX_TIMER Timer;      // high resolution: tick-based timers wait up to 15.6 ms
    KDPC Dpc;             // drains the lane, bound to one processor
    struct _AXIS_ADAPTER *Adapter;
} AXIS_RXQ;

// Sends that TCP/IP makes while we indicate received packets (ACKs, mostly) are held on the
// processor and sent together when the indication returns: one WskSendMessages costs ~10 us
// whatever it carries, and one per ACK was most of the receive path's time (measured).
typedef struct { BOOLEAN On; ULONG Held; NET_BUFFER_LIST *Head, **Tail; } AXIS_DEFER;

typedef struct _AXIS_ADAPTER {
    NDIS_HANDLE MiniportAdapterHandle;
    NDIS_HANDLE NblPool;
    EX_SPIN_LOCK Lock;
    KSPIN_LOCK LaneLock[AXIS_LANES]; // a lane seals and submits in order: one flow's packets leave in order
    AXIS_PEER Peer; // step 2: one peer
    PWSK_SOCKET Sock;
    USHORT Port;
    volatile LONG Running, RxOutstanding, PausePending;
    AXIS_RXQ RxQ[AXIS_LANES];
    AXIS_DEFER *Defer; // one per processor
    ULONG Cpus;
    LONG64 ProfTicks[AXIS_P_N], ProfPackets[AXIS_P_N], ProfCalls[AXIS_P_N];
    LONG64 TxPackets, RxPackets, TxBytes, RxBytes, TxDrops, RxDrops, RxOther, RxAuthFail, RxCoalesced;
} AXIS_ADAPTER;

extern AXIS_ADAPTER *volatile AxisAdapter;

// stage timing (data.c): T0 = AxisNow(); ...; AxisProf(A, stage, T0, packets)
static __forceinline LONG64 AxisNow(VOID) { return KeQueryPerformanceCounter(NULL).QuadPart; }
#define AxisProf(A, St, T0, N) (InterlockedAdd64(&(A)->ProfTicks[St], AxisNow() - (T0)), \
                                 InterlockedAdd64(&(A)->ProfPackets[St], (LONG64)(N)), InterlockedIncrement64(&(A)->ProfCalls[St])) // step 2: the adapter IOCTLs address

NTSTATUS AxisDeviceDriverEntry(DRIVER_OBJECT *DriverObject, UNICODE_STRING *RegistryPath, MINIPORT_UNLOAD *Unload);
VOID AxisDeviceUnload(VOID);
// AVX / AVX-512 state around every use of the AEAD (kernel mode saves only the legacy XMM state)
typedef XSTATE_SAVE AXIS_SIMD;
static __forceinline BOOLEAN AxisSimdBegin(AXIS_SIMD *S)
{
    return NT_SUCCESS(KeSaveExtendedProcessorState(XSTATE_MASK_AVX | XSTATE_MASK_AVX512, S));
}
static __forceinline VOID AxisSimdEnd(AXIS_SIMD *S) { KeRestoreExtendedProcessorState(S); }

NTSTATUS AxisAeadSetup(VOID); // CPU tier and known-answer test
VOID AxisAeadExit(VOID);
VOID AxisWskExit(VOID);
NTSTATUS AxisSockOpen(AXIS_ADAPTER *A, USHORT Port);
VOID AxisSockClose(AXIS_ADAPTER *A);
// One send batch: packets sealed in Data, sent by one WskSendMessages per lane; freed when the
// last of those completes.
typedef struct _AXIS_TX {
    volatile LONG Refs;
    PMDL Mdl;
    PIRP Irp[AXIS_LANES];
    SOCKADDR_IN To;
    ULONG N, Size;
    axis_buf *Buf;      // N entries
    ULONG *Off;         // offset of each packet in Data
    UCHAR *Lane;        // lane of each packet
    WSK_BUF_LIST *List; // N entries
    UCHAR *Data;
} AXIS_TX;
AXIS_TX *AxisTxAlloc(ULONG N, ULONG DataBytes);
VOID AxisTxPut(AXIS_TX *T); // drops a reference; the last frees
BOOLEAN AxisSockSendRange(AXIS_ADAPTER *A, AXIS_TX *T, ULONG First, ULONG Count, ULONG Slot); // takes a reference on success
VOID AxisTx(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls);
VOID AxisSendNbls(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls, BOOLEAN AtDispatch); // send and complete
VOID AxisRxIndications(AXIS_ADAPTER *A, PWSK_DATAGRAM_INDICATION Ind);
VOID AxisRxReturn(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls);
VOID AxisRxQueuesInit(AXIS_ADAPTER *A);
VOID AxisRxQueuesFree(AXIS_ADAPTER *A);
VOID AxisPeerReset(AXIS_ADAPTER *A);
NTSTATUS AxisIoctlInit(NDIS_HANDLE MiniportDriverHandle);
VOID AxisIoctlExit(VOID);
