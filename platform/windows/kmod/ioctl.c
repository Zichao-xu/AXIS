// SPDX-License-Identifier: MIT
// Control device \\.\AxisCtl (D010 step 2), administrators only (SDDL_DEVOBJ_SYS_ALL_ADM_ALL), as
// wireguard-nt's driver/ioctl.c serves its userspace. Step 2: port, one peer, counters.
#include <ndis.h>
#include <wdmsec.h>
#include "axis_nt.h"

static NDIS_HANDLE DeviceHandle;
static PDEVICE_OBJECT DeviceObject;

static NTSTATUS SetPeer(AXIS_ADAPTER *A, const AXIS_IOC_PEER_IN *In)
{
    static const UCHAR Zero[32] = { 0 };
    AXIS_KP *K = NULL;
    if (In->NAip > AXIS_IOC_AIPS)
        return STATUS_INVALID_PARAMETER;
    for (ULONG i = 0; i < In->NAip; i++)
        if (In->Aip[i].Cidr > 32)
            return STATUS_INVALID_PARAMETER;
    if (RtlCompareMemory(In->TxKey, Zero, 32) != 32) {
        K = AxisKpNew(In->TxKey, In->RxKey, In->LocalIndex, In->RemoteIndex);
        if (!K)
            return STATUS_INSUFFICIENT_RESOURCES;
    }
    AXIS_PEER *P = &A->Peer;
    AXIS_KP *Old = NULL;
    KIRQL Irql = ExAcquireSpinLockExclusive(&A->Lock);
    if (In->EpAddr)
        P->Ep.sin_family = AF_INET, P->Ep.sin_addr.s_addr = In->EpAddr, P->Ep.sin_port = In->EpPort;
    if (In->NAip) {
        P->NAip = In->NAip;
        for (ULONG i = 0; i < In->NAip; i++) {
            ULONG C = In->Aip[i].Cidr;
            P->Aip[i].Mask = C ? ~0UL << (32 - C) : 0;
            P->Aip[i].Addr = RtlUlongByteSwap(In->Aip[i].Addr) & P->Aip[i].Mask;
        }
    }
    if (K) {
        Old = P->Prev;
        P->Prev = P->Cur;
        P->Cur = K;
    }
    ExReleaseSpinLockExclusive(&A->Lock, Irql);
    AxisKpFree(Old); // readers hold the lock while they use a keypair: none can see Old now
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
        if (!A)
            St = STATUS_DEVICE_NOT_READY;
        else
            switch (S->Parameters.DeviceIoControl.IoControlCode) {
            case AXIS_IOC_SET_PORT:
                St = InLen < sizeof(AXIS_IOC_PORT_IN) ? STATUS_BUFFER_TOO_SMALL : AxisSockOpen(A, ((AXIS_IOC_PORT_IN *)B)->Port);
                break;
            case AXIS_IOC_SET_PEER:
                St = InLen < sizeof(AXIS_IOC_PEER_IN) ? STATUS_BUFFER_TOO_SMALL : SetPeer(A, B);
                if (InLen >= sizeof(AXIS_IOC_PEER_IN))
                    RtlSecureZeroMemory(B, sizeof(AXIS_IOC_PEER_IN)); // keys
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
                O->EpAddr = A->Peer.Ep.sin_addr.s_addr, O->EpPort = A->Peer.Ep.sin_port, O->Port = A->Port;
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
