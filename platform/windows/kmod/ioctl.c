// SPDX-License-Identifier: MIT
// Control device \\.\AxisCtl (administrators only, SDDL_DEVOBJ_SYS_ALL_ADM_ALL) carrying the D011
// interface (platform/kernel/axis_kif.h): the service's commands, and events by inverted call
// (a pended GET_EVENT read is completed with the next event), as wireguard-nt serves its userspace.
#include <ndis.h>
#include <wdmsec.h>
#include "axis_nt.h"

static NDIS_HANDLE DeviceHandle;
static PDEVICE_OBJECT DeviceObject;

#define AXIS_EVQ_MAX 256 // events kept while no read is pended (the service is behind: older ones stay)

typedef struct { LIST_ENTRY Link; ULONG Size; axis_kif_event E; } AXIS_EV; // E: Size bytes used

// ---- events ----
VOID AxisEventsInit(AXIS_ADAPTER *A)
{
    KeInitializeSpinLock(&A->EvLock);
    InitializeListHead(&A->EvIrps);
    InitializeListHead(&A->Events);
}

static ULONG EvCopy(PIRP Irp, const axis_kif_event *E, ULONG Size)
{
    IO_STACK_LOCATION *S = IoGetCurrentIrpStackLocation(Irp);
    if (S->Parameters.DeviceIoControl.OutputBufferLength < Size)
        return 0;
    RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, E, Size);
    return Size;
}

// IRQL <= DISPATCH_LEVEL
VOID AxisEvent(AXIS_ADAPTER *A, ULONG Kind, ULONG LocalIndex, const SOCKADDR_IN *From, const VOID *Data, ULONG Len)
{
    if (Len > AXIS_KIF_DATA_MAX)
        return;
    ULONG Size = FIELD_OFFSET(axis_kif_event, data) + Len;
    AXIS_EV *Ev = ExAllocatePool2(POOL_FLAG_NON_PAGED, FIELD_OFFSET(AXIS_EV, E) + Size, AXIS_TAG);
    if (!Ev)
        return;
    Ev->Size = Size;
    Ev->E.kind = Kind, Ev->E.local_index = LocalIndex, Ev->E.len = Len;
    if (From)
        Ev->E.from.family = 4, Ev->E.from.port = From->sin_port, RtlCopyMemory(Ev->E.from.addr, &From->sin_addr, 4);
    if (Len)
        RtlCopyMemory(Ev->E.data, Data, Len);
    PIRP Irp = NULL;
    KIRQL Irql;
    KeAcquireSpinLock(&A->EvLock, &Irql);
    while (!IsListEmpty(&A->EvIrps)) { // a pended read that is not being cancelled
        PIRP I = CONTAINING_RECORD(RemoveHeadList(&A->EvIrps), IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(I, NULL)) { Irp = I; break; }
        InitializeListHead(&I->Tail.Overlay.ListEntry); // its cancel routine owns it now
    }
    if (!Irp && A->NEvents < AXIS_EVQ_MAX)
        InsertTailList(&A->Events, &Ev->Link), A->NEvents++, Ev = NULL;
    KeReleaseSpinLock(&A->EvLock, Irql);
    if (Irp) {
        ULONG N = EvCopy(Irp, &Ev->E, Ev->Size);
        Irp->IoStatus.Status = N ? STATUS_SUCCESS : STATUS_BUFFER_TOO_SMALL, Irp->IoStatus.Information = N;
        IoCompleteRequest(Irp, IO_NETWORK_INCREMENT);
    }
    if (Ev)
        ExFreePoolWithTag(Ev, AXIS_TAG);
}

static DRIVER_CANCEL EvCancel;
_Use_decl_annotations_
static VOID EvCancel(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    IoReleaseCancelSpinLock(Irp->CancelIrql);
    AXIS_ADAPTER *A = AxisAdapter;
    if (A) {
        KIRQL Irql;
        KeAcquireSpinLock(&A->EvLock, &Irql);
        RemoveEntryList(&Irp->Tail.Overlay.ListEntry); // or a self-linked entry, if AxisEvent took it off
        KeReleaseSpinLock(&A->EvLock, Irql);
    }
    Irp->IoStatus.Status = STATUS_CANCELLED, Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

// STATUS_PENDING: the IRP is pended (and completed later, or cancelled); else the caller completes it
static NTSTATUS GetEvent(AXIS_ADAPTER *A, PIRP Irp, ULONG_PTR *Info)
{
    KIRQL Irql;
    KeAcquireSpinLock(&A->EvLock, &Irql);
    if (!IsListEmpty(&A->Events)) {
        AXIS_EV *Ev = CONTAINING_RECORD(RemoveHeadList(&A->Events), AXIS_EV, Link);
        A->NEvents--;
        KeReleaseSpinLock(&A->EvLock, Irql);
        ULONG N = EvCopy(Irp, &Ev->E, Ev->Size);
        ExFreePoolWithTag(Ev, AXIS_TAG);
        *Info = N;
        return N ? STATUS_SUCCESS : STATUS_BUFFER_TOO_SMALL;
    }
    IoMarkIrpPending(Irp);
    IoSetCancelRoutine(Irp, EvCancel);
    if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL)) { // cancelled before we got here
        KeReleaseSpinLock(&A->EvLock, Irql);
        Irp->IoStatus.Status = STATUS_CANCELLED, Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_PENDING;
    }
    InsertTailList(&A->EvIrps, &Irp->Tail.Overlay.ListEntry);
    KeReleaseSpinLock(&A->EvLock, Irql);
    return STATUS_PENDING;
}

VOID AxisEventsFree(AXIS_ADAPTER *A) // the adapter halts: pended reads end, queued events go
{
    LIST_ENTRY Done;
    KIRQL Irql;
    InitializeListHead(&Done);
    KeAcquireSpinLock(&A->EvLock, &Irql);
    while (!IsListEmpty(&A->EvIrps)) {
        PIRP I = CONTAINING_RECORD(RemoveHeadList(&A->EvIrps), IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(I, NULL)) InsertTailList(&Done, &I->Tail.Overlay.ListEntry);
        else InitializeListHead(&I->Tail.Overlay.ListEntry);
    }
    while (!IsListEmpty(&A->Events))
        ExFreePoolWithTag(CONTAINING_RECORD(RemoveHeadList(&A->Events), AXIS_EV, Link), AXIS_TAG);
    A->NEvents = 0;
    KeReleaseSpinLock(&A->EvLock, Irql);
    while (!IsListEmpty(&Done)) {
        PIRP I = CONTAINING_RECORD(RemoveHeadList(&Done), IRP, Tail.Overlay.ListEntry);
        I->IoStatus.Status = STATUS_DEVICE_REMOVED, I->IoStatus.Information = 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
    }
}

// ---- commands ----
static AXIS_KP *FindKey(AXIS_PEER *P, ULONG Lidx)
{
    for (int j = 0; j < AXIS_KKEYS; j++)
        if (P->Key[j] && P->Key[j]->Kp.local_index == Lidx)
            return P->Key[j];
    return NULL;
}

static NTSTATUS SetPeer(AXIS_ADAPTER *A, const axis_kif_peer *M)
{
    if (M->peer >= AXIS_KPEERS || M->naip > AXIS_KIF_AIPS)
        return STATUS_INVALID_PARAMETER;
    AXIS_PEER *P = &A->Peer[M->peer];
    KIRQL Irql = ExAcquireSpinLockExclusive(&A->Lock);
    ULONG N = 0;
    for (ULONG i = 0; i < M->naip; i++) {
        if (M->aip[i].family != 4 || M->aip[i].cidr > 32)
            continue; // IPv4 in this phase
        ULONG C = M->aip[i].cidr, Addr;
        RtlCopyMemory(&Addr, M->aip[i].addr, 4);
        P->Aip[N].Mask = C ? ~0UL << (32 - C) : 0;
        P->Aip[N].Addr = RtlUlongByteSwap(Addr) & P->Aip[N].Mask;
        N++;
    }
    P->NAip = N;
    if (M->ep[0].family == 4) {
        P->Ep.sin_family = AF_INET, P->Ep.sin_port = M->ep[0].port;
        RtlCopyMemory(&P->Ep.sin_addr, M->ep[0].addr, 4);
    }
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    return STATUS_SUCCESS;
}

static NTSTATUS AddKey(AXIS_ADAPTER *A, axis_kif_key *M)
{
    if (M->peer >= AXIS_KPEERS)
        return STATUS_INVALID_PARAMETER;
    AXIS_KP *K = AxisKpNew(M->tx, M->rx, M->local_index, M->remote_index), *Old = NULL;
    RtlSecureZeroMemory(M->tx, sizeof M->tx), RtlSecureZeroMemory(M->rx, sizeof M->rx);
    if (!K)
        return STATUS_INSUFFICIENT_RESOURCES;
    AXIS_PEER *P = &A->Peer[M->peer];
    KIRQL Irql = ExAcquireSpinLockExclusive(&A->Lock);
    int Slot = -1;
    for (int j = 0; j < AXIS_KKEYS && Slot < 0; j++) // a free slot, else one that is not sending
        if (!P->Key[j]) Slot = j;
    for (int j = 0; j < AXIS_KKEYS && Slot < 0; j++)
        if (P->Key[j] != P->Tx) Slot = j;
    Old = P->Key[Slot], P->Key[Slot] = K;
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    AxisKpFree(Old); // readers hold the lock while they use a keypair: none can see Old now
    return STATUS_SUCCESS;
}

static NTSTATUS SetTx(AXIS_ADAPTER *A, const axis_kif_txkey *M)
{
    if (M->peer >= AXIS_KPEERS)
        return STATUS_INVALID_PARAMETER;
    AXIS_PEER *P = &A->Peer[M->peer];
    NTSTATUS St = STATUS_SUCCESS;
    KIRQL Irql = ExAcquireSpinLockExclusive(&A->Lock);
    if (!M->local_index) // no send key: data waits for a handshake (counted as TxNoKey)
        P->Tx = NULL;
    else {
        AXIS_KP *K = FindKey(P, M->local_index);
        if (K) P->Tx = K;
        else St = STATUS_NOT_FOUND;
    }
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    return St;
}

static NTSTATUS DelKey(AXIS_ADAPTER *A, const axis_kif_txkey *M)
{
    AXIS_KP *Gone = NULL;
    KIRQL Irql = ExAcquireSpinLockExclusive(&A->Lock);
    for (int i = 0; i < AXIS_KPEERS && !Gone; i++)
        for (int j = 0; j < AXIS_KKEYS && !Gone; j++) {
            AXIS_PEER *P = &A->Peer[i];
            if (!P->Key[j] || P->Key[j]->Kp.local_index != M->local_index)
                continue;
            if (P->Tx == P->Key[j]) P->Tx = NULL;
            Gone = P->Key[j], P->Key[j] = NULL;
        }
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    AxisKpFree(Gone);
    return Gone ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

static NTSTATUS GetPeer(AXIS_ADAPTER *A, const axis_kif_txkey *M, axis_kif_stats *O)
{
    if (M->peer >= AXIS_KPEERS)
        return STATUS_INVALID_PARAMETER;
    AXIS_PEER *P = &A->Peer[M->peer];
    RtlZeroMemory(O, sizeof *O);
    O->tx_packets = P->TxPackets, O->tx_bytes = P->TxBytes, O->rx_packets = P->RxPackets, O->rx_bytes = P->RxBytes;
    O->tx_nokey = P->TxNoKey, O->rx_data = P->RxData;
    KIRQL Irql = ExAcquireSpinLockShared(&A->Lock);
    if (P->Ep.sin_addr.s_addr)
        O->ep.family = 4, O->ep.port = P->Ep.sin_port, RtlCopyMemory(O->ep.addr, &P->Ep.sin_addr, 4);
    ExReleaseSpinLockShared(&A->Lock, Irql);
    return STATUS_SUCCESS;
}

static DRIVER_DISPATCH Dispatch;
_Use_decl_annotations_
static NTSTATUS Dispatch(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    IO_STACK_LOCATION *S = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS St = STATUS_SUCCESS;
    ULONG_PTR Info = 0;
    if (S->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        AXIS_ADAPTER *A = AxisAdapter;
        void *B = Irp->AssociatedIrp.SystemBuffer;
        ULONG InLen = S->Parameters.DeviceIoControl.InputBufferLength, OutLen = S->Parameters.DeviceIoControl.OutputBufferLength;
        ULONG Code = S->Parameters.DeviceIoControl.IoControlCode;
#define NEED(T) if (InLen < sizeof(T)) { St = STATUS_BUFFER_TOO_SMALL; break; }
        if (!A)
            St = STATUS_DEVICE_NOT_READY;
        else if (Code == AXIS_IOC_GET_EVENT) {
            St = GetEvent(A, Irp, &Info);
            if (St == STATUS_PENDING)
                return St; // completed by AxisEvent, the cancel routine, or AxisEventsFree
        } else
            switch (Code) {
            case AXIS_IOC_KIF(AXIS_KIF_SET_DEV):
                NEED(axis_kif_dev);
                if (((axis_kif_dev *)B)->port) { // a service starts: it holds no keys yet, so neither do we
                    AxisPeerReset(A);
                    St = AxisSockOpen(A, ((axis_kif_dev *)B)->port);
                }
                break;
            case AXIS_IOC_KIF(AXIS_KIF_SET_PEER):
                NEED(axis_kif_peer);
                St = SetPeer(A, B);
                break;
            case AXIS_IOC_KIF(AXIS_KIF_ADD_KEY):
                NEED(axis_kif_key);
                St = AddKey(A, B);
                break;
            case AXIS_IOC_KIF(AXIS_KIF_SET_TX):
                NEED(axis_kif_txkey);
                St = SetTx(A, B);
                break;
            case AXIS_IOC_KIF(AXIS_KIF_DEL_KEY):
                NEED(axis_kif_txkey);
                St = DelKey(A, B);
                break;
            case AXIS_IOC_KIF(AXIS_KIF_SEND): {
                axis_kif_send *M = B;
                const ULONG Hd = (ULONG)FIELD_OFFSET(axis_kif_send, data);
                if (InLen < Hd || M->len > AXIS_KIF_DATA_MAX || InLen < Hd + M->len || M->to.family != 4) {
                    St = STATUS_INVALID_PARAMETER;
                    break;
                }
                SOCKADDR_IN To = { .sin_family = AF_INET, .sin_port = M->to.port };
                RtlCopyMemory(&To.sin_addr, M->to.addr, 4);
                St = AxisSockSendOne(A, M->data, M->len, &To);
                break;
            }
            case AXIS_IOC_KIF(AXIS_KIF_GET_PEER):
                NEED(axis_kif_txkey);
                if (OutLen < sizeof(axis_kif_stats)) { St = STATUS_BUFFER_TOO_SMALL; break; }
                {
                    axis_kif_txkey M = *(axis_kif_txkey *)B; // in and out share the buffer
                    St = GetPeer(A, &M, B);
                }
                if (NT_SUCCESS(St)) Info = sizeof(axis_kif_stats);
                break;
            case AXIS_IOC_GET_STATS:
                if (OutLen < sizeof(AXIS_IOC_STATS_OUT)) {
                    St = STATUS_BUFFER_TOO_SMALL;
                    break;
                }
                AXIS_IOC_STATS_OUT *O = B;
                O->TxPackets = A->TxPackets, O->RxPackets = A->RxPackets, O->TxBytes = A->TxBytes, O->RxBytes = A->RxBytes;
                O->TxDrops = A->TxDrops, O->RxDrops = A->RxDrops, O->RxOther = A->RxOther, O->RxAuthFail = A->RxAuthFail;
                O->RxCoalesced = A->RxCoalesced;
                O->EpAddr = A->Peer[0].Ep.sin_addr.s_addr, O->EpPort = A->Peer[0].Ep.sin_port, O->Port = A->Port;
                Info = sizeof(*O);
                break;
            case AXIS_IOC_GET_PROF:
                if (OutLen < sizeof(AXIS_IOC_PROF_OUT)) {
                    St = STATUS_BUFFER_TOO_SMALL;
                    break;
                }
                AXIS_IOC_PROF_OUT *Pr = B;
                LARGE_INTEGER F;
                KeQueryPerformanceCounter(&F);
                Pr->Freq = (unsigned __int64)F.QuadPart;
                for (int i = 0; i < AXIS_P_N; i++) // read and reset: each read covers the time since the last
                    Pr->Ticks[i] = (unsigned __int64)InterlockedExchange64(&A->ProfTicks[i], 0),
                    Pr->Packets[i] = (unsigned __int64)InterlockedExchange64(&A->ProfPackets[i], 0),
                    Pr->Calls[i] = (unsigned __int64)InterlockedExchange64(&A->ProfCalls[i], 0);
                Info = sizeof(*Pr);
                break;
            default:
                St = STATUS_INVALID_DEVICE_REQUEST;
            }
#undef NEED
    }
    Irp->IoStatus.Status = St;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return St;
}

NTSTATUS AxisIoctlInit(NDIS_HANDLE MiniportDriverHandle)
{
    static PDRIVER_DISPATCH Major[IRP_MJ_MAXIMUM_FUNCTION + 1];
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\AxisCtl"), Link = RTL_CONSTANT_STRING(L"\\DosDevices\\AxisCtl");
    Major[IRP_MJ_CREATE] = Major[IRP_MJ_CLOSE] = Major[IRP_MJ_CLEANUP] = Major[IRP_MJ_DEVICE_CONTROL] = Dispatch;
    NDIS_DEVICE_OBJECT_ATTRIBUTES At = { .Header = { .Type = NDIS_OBJECT_TYPE_DEVICE_OBJECT_ATTRIBUTES,
                                                     .Revision = NDIS_DEVICE_OBJECT_ATTRIBUTES_REVISION_1,
                                                     .Size = NDIS_SIZEOF_DEVICE_OBJECT_ATTRIBUTES_REVISION_1 },
                                         .DeviceName = &Name,
                                         .SymbolicName = &Link,
                                         .MajorFunctions = Major,
                                         .ExtensionSize = 0,
                                         .DefaultSDDLString = &SDDL_DEVOBJ_SYS_ALL_ADM_ALL };
    return NdisRegisterDeviceEx(MiniportDriverHandle, &At, &DeviceObject, &DeviceHandle);
}

VOID AxisIoctlExit(VOID)
{
    if (DeviceHandle)
        NdisDeregisterDeviceEx(DeviceHandle);
    DeviceHandle = NULL;
}
