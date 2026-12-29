/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
#include <ndis.h>
#include <wsk.h>
#include "axis/dataplane.h"
#include "axis_ioctl.h"
#include "axis_kif.h"

#define AXIS_NT_MTU 1420
#define AXIS_NT_LINK_SPEED 100000000000ULL // 100 Gb/s, as reported to the stack
#define AXIS_TAG 'sixA'

#include "kcore.h"

// AEAD copy of the current processor (kcore.h slot): callers hold the adapter lock (DISPATCH_LEVEL)
#define AXIS_KP_CPU() KeGetCurrentProcessorNumberEx(NULL)

typedef struct { UCHAR *W; ULONG Len; SOCKADDR_IN6 From; } RX_ITEM; // a received datagram
typedef struct { UCHAR *W; uint8_t *Pk; uint32_t Pl; uint64_t Seq; } RX_OPEN; // opened: IP packet Pk of Pl bytes in W
#define AXIS_RX_BATCH 64 // datagrams opened per extended-state section
#define AXIS_RXQ_LEN 2048 // per lane: 512 overflowed (22172 drops in a 10 s flow from the Linux module)
struct _AXIS_ADAPTER;
typedef struct { // one lane's receive queue and resequencer (data.c)
    KSPIN_LOCK Lock;
    ULONG Head, Tail;
    BOOLEAN Busy;
    RX_OPEN Ring[AXIS_RXQ_LEN]; // opened packets, in arrival order
    axis_reseq Reseq;           // core resequencer: holds packet buffers (W)
    void *OutW[AXIS_RX_BATCH + AXIS_RESEQ_WINDOW];
    RX_OPEN Out[AXIS_RX_BATCH + AXIS_RESEQ_WINDOW];
    PEX_TIMER Timer;      // high resolution: tick-based timers wait up to 15.6 ms
    KDPC Dpc;             // drains the lane, bound to one processor
    struct _AXIS_ADAPTER *Adapter;
} AXIS_RXQ;

typedef struct _AXIS_ADAPTER {
    NDIS_HANDLE MiniportAdapterHandle;
    NDIS_HANDLE NblPool;
    EX_SPIN_LOCK Lock;
    kc K;                               // the shared kernel core: peers, keys, seal / open (EX_SPIN_LOCK Lock)
    NTSTATUS OsSt;                      // the last socket error, for the service
    KSPIN_LOCK EvLock;                  // events for the service (ioctl.c): queued, or completing a pended read
    LIST_ENTRY EvIrps, Events;
    ULONG NEvents;
    PWSK_SOCKET Sock;
    USHORT Port;
    volatile LONG Running, RxOutstanding, PausePending;
    AXIS_RXQ RxQ[AXIS_LANES];
    struct _AXIS_TXR *volatile TxR[AXIS_LANES]; // send rings, allocated on first use
    volatile LONG RscOn[2];        // IPv4, IPv6: TCP/IP keeps RSC enabled on this interface
    LONG64 RscPkts, RscOctets;     // OID_TCP_RSC_STATISTICS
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
#if defined(_M_ARM64)
// ARM64: the kernel keeps the NEON registers of a preempted thread (D012; to be confirmed on hardware)
typedef UCHAR AXIS_SIMD;
static __forceinline BOOLEAN AxisSimdBegin(AXIS_SIMD *S) { UNREFERENCED_PARAMETER(S); return TRUE; }
static __forceinline VOID AxisSimdEnd(AXIS_SIMD *S) { UNREFERENCED_PARAMETER(S); }
#else
typedef XSTATE_SAVE AXIS_SIMD;
static __forceinline BOOLEAN AxisSimdBegin(AXIS_SIMD *S)
{
    return NT_SUCCESS(KeSaveExtendedProcessorState(XSTATE_MASK_AVX | XSTATE_MASK_AVX512, S));
}
static __forceinline VOID AxisSimdEnd(AXIS_SIMD *S) { KeRestoreExtendedProcessorState(S); }
#endif

NTSTATUS AxisAeadSetup(VOID); // CPU tier and known-answer test
VOID AxisAeadExit(VOID);
VOID AxisWskExit(VOID);
NTSTATUS AxisSockOpen(AXIS_ADAPTER *A, USHORT Port);
VOID AxisSockClose(AXIS_ADAPTER *A);
// One lane's send ring (data.c): senders copy packets into slots and return at once; the lane's
// DPC, bound to one processor, seals what has accumulated and sends it with one WskSendMessages.
// A WskSendMessages costs 5.5-10 us whatever it carries (E020), so one per packet capped small
// packets at ~100 kpps per sending thread, which waited for it. Same shape as the Linux module's
// lane workers.
#define AXIS_TXR_SLOTS 256
#define AXIS_TXR_SLOT 2048 // header + packet (MTU 1420; no LSO) + tag
#define AXIS_TXR_IRPS 8    // sends in flight per lane
struct _AXIS_TXR;
typedef struct { struct _AXIS_TXR *R; PIRP Irp; ULONG End; volatile LONG Done; } AXIS_TXR_SEND;
typedef struct _AXIS_TXR {
    KSPIN_LOCK Lock;
    ULONG Head, Sealed, Tail; // free-running: filled up to Head, claimed for sending up to Sealed, free from Tail
    ULONG SendHead, SendTail; // sends in flight, oldest first
    volatile LONG Busy;       // a drainer is at work (one at a time keeps the lane in order)
    AXIS_TXR_SEND Send[AXIS_TXR_IRPS];
    USHORT Len[AXIS_TXR_SLOTS];
    UCHAR Peer[AXIS_TXR_SLOTS];        // peer of each slot, found when queued
    WSK_BUF_LIST List[AXIS_TXR_SLOTS]; // by slot: valid while that slot's send is in flight
    axis_buf Buf[AXIS_TXR_SLOTS];      // the drainer's scratch
    ULONG Slot[AXIS_TXR_SLOTS];        // slot of each Buf entry
    UCHAR *Mem;
    PMDL Mdl;
    KDPC Dpc;
    struct _AXIS_ADAPTER *Adapter;
    UCHAR Lane;
} AXIS_TXR;
static __forceinline SOCKADDR_IN6 AxisSockaddr(const axis_kif_ep *Ep) // both families: the socket is dual-stack
{
    SOCKADDR_IN6 Sa = { .sin6_family = AF_INET6, .sin6_port = Ep->port, .sin6_scope_id = Ep->scope };
    RtlCopyMemory(&Sa.sin6_addr, Ep->addr, 16);
    return Sa;
}
BOOLEAN AxisSockSendList(struct _AXIS_ADAPTER *A, PIRP Irp, WSK_BUF_LIST *List, SOCKADDR_IN6 *To, PIO_COMPLETION_ROUTINE Done, PVOID Ctx);
VOID AxisTxRingsFree(struct _AXIS_ADAPTER *A);
VOID AxisTx(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls);
VOID AxisRxIndications(AXIS_ADAPTER *A, PWSK_DATAGRAM_INDICATION Ind);
VOID AxisRxReturn(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls);
VOID AxisRxQueuesInit(AXIS_ADAPTER *A);
VOID AxisRxQueuesFree(AXIS_ADAPTER *A);
VOID AxisEvent(AXIS_ADAPTER *A, ULONG Kind, ULONG LocalIndex, const axis_kif_ep *From, const VOID *Data, ULONG Len);
VOID AxisEventsInit(AXIS_ADAPTER *A);
VOID AxisEventsFree(AXIS_ADAPTER *A);
NTSTATUS AxisSockSendOne(AXIS_ADAPTER *A, const VOID *Data, ULONG Len, const axis_kif_ep *To); // PASSIVE
NTSTATUS AxisIoctlInit(NDIS_HANDLE MiniportDriverHandle);
VOID AxisIoctlExit(VOID);
