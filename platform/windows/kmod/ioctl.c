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
VOID AxisEvent(AXIS_ADAPTER *A, ULONG Kind, ULONG LocalIndex, const axis_kif_ep *From, const VOID *Data, ULONG Len)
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
        Ev->E.from = *From;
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
static NTSTATUS KifStatus(AXIS_ADAPTER *A, int Err) // the kernel core's -errno as NTSTATUS
{
    switch (Err) {
    case 0: return STATUS_SUCCESS;
    case -KC_EINVAL: return STATUS_INVALID_PARAMETER;
    case -KC_ENOMEM: return STATUS_INSUFFICIENT_RESOURCES;
    case -KC_ENOENT: return STATUS_NOT_FOUND;
    case -KC_EIO: return NT_SUCCESS(A->OsSt) ? STATUS_UNSUCCESSFUL : A->OsSt; // from the socket (kc_os.h)
    default: return STATUS_UNSUCCESSFUL;
    }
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
        if (!A)
            St = STATUS_DEVICE_NOT_READY;
        else if (Code == AXIS_IOC_GET_EVENT) {
            St = GetEvent(A, Irp, &Info);
            if (St == STATUS_PENDING)
                return St; // completed by AxisEvent, the cancel routine, or AxisEventsFree
        } else
            switch (Code) {
            case AXIS_IOC_KIF(AXIS_KIF_GET_PEER): { // D011 commands: the kernel core (kcore.c)
                uint32_t Rl = OutLen;
                St = KifStatus(A, kc_cmd(&A->K, AXIS_KIF_GET_PEER, B, InLen, B, &Rl));
                if (NT_SUCCESS(St)) Info = Rl;
                break;
            }
            case AXIS_IOC_KIF(AXIS_KIF_SET_DEV): case AXIS_IOC_KIF(AXIS_KIF_SET_PEER): case AXIS_IOC_KIF(AXIS_KIF_ADD_KEY):
            case AXIS_IOC_KIF(AXIS_KIF_SET_TX): case AXIS_IOC_KIF(AXIS_KIF_DEL_KEY): case AXIS_IOC_KIF(AXIS_KIF_SEND):
                St = KifStatus(A, kc_cmd(&A->K, (int)AXIS_IOC_KIF_CMD(Code), B, InLen, NULL, NULL));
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
                // Legacy stats have room for IPv4 only. GET_PEER carries both families.
                KIRQL EpLock = ExAcquireSpinLockShared(&A->Lock);
                const axis_kif_ep *Ep = &A->K.peer[0].ep;
                O->EpAddr = 0, O->EpPort = 0, O->Port = A->Port;
                if (Ep->family == 4) {
                    RtlCopyMemory(&O->EpAddr, Ep->addr, 4);
                    O->EpPort = Ep->port;
                }
                ExReleaseSpinLockShared(&A->Lock, EpLock);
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
