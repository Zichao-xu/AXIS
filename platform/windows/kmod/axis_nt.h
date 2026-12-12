// SPDX-License-Identifier: MIT
#pragma once
#include <ndis.h>
#include <wsk.h>
#include "axis/dataplane.h"
#include "axis_ioctl.h"

#define AXIS_NT_MTU 1420
#define AXIS_NT_LINK_SPEED 100000000000ULL // 100 Gb/s, as reported to the stack
#define AXIS_TAG 'sixA'

typedef struct _AXIS_PEER {
    axis_keypair *Cur, *Prev; // replaced under the adapter's lock held exclusive; used under it shared
    SOCKADDR_IN Ep;
    ULONG NAip;
    struct { ULONG Addr; ULONG Mask; } Aip[AXIS_IOC_AIPS]; // host order
} AXIS_PEER;

typedef struct _AXIS_ADAPTER {
    NDIS_HANDLE MiniportAdapterHandle;
    NDIS_HANDLE NblPool;
    EX_SPIN_LOCK Lock;
    AXIS_PEER Peer; // step 2: one peer
    PWSK_SOCKET Sock;
    USHORT Port;
    volatile LONG Running, RxOutstanding, PausePending;
    LONG64 TxPackets, RxPackets, TxBytes, RxBytes, TxDrops, RxDrops, RxOther, RxAuthFail;
} AXIS_ADAPTER;

extern AXIS_ADAPTER *volatile AxisAdapter; // step 2: the adapter IOCTLs address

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
VOID AxisSockSend(AXIS_ADAPTER *A, UCHAR *Wire, ULONG Len, const SOCKADDR_IN *To); // Wire from AxisSendAlloc
UCHAR *AxisSendAlloc(ULONG Len);
VOID AxisSendFree(UCHAR *Wire); // a buffer from AxisSendAlloc that was not sent
VOID AxisTx(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls);
VOID AxisRx(AXIS_ADAPTER *A, const MDL *Mdl, ULONG Offset, ULONG Len, const SOCKADDR_IN *From);
VOID AxisRxReturn(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls);
VOID AxisPeerReset(AXIS_ADAPTER *A);
NTSTATUS AxisIoctlInit(NDIS_HANDLE MiniportDriverHandle);
VOID AxisIoctlExit(VOID);
