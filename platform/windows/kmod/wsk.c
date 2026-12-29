// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// UDP through Winsock Kernel (D010 step 2), after wireguard-nt driver/socket.c in shape:
// one datagram socket per adapter, receive by event callback, send by asynchronous IRP.
#include <ndis.h>
#include <wsk.h>
#include "axis_nt.h"

static WSK_REGISTRATION Registration;
static WSK_PROVIDER_NPI Provider;
static volatile LONG Registered; // 0 none, 1 registered, 2 provider captured
static const WSK_CLIENT_DISPATCH ClientDispatch = { MAKE_WSK_VERSION(1, 0), 0, NULL };

static NTSTATUS WskStart(VOID)
{
    if (Registered == 2)
        return STATUS_SUCCESS;
    WSK_CLIENT_NPI Npi = { .ClientContext = NULL, .Dispatch = &ClientDispatch };
    NTSTATUS St = STATUS_SUCCESS;
    if (Registered == 0) {
        St = WskRegister(&Npi, &Registration);
        if (!NT_SUCCESS(St))
            return St;
        Registered = 1;
    }
    St = WskCaptureProviderNPI(&Registration, WSK_INFINITE_WAIT, &Provider);
    if (NT_SUCCESS(St))
        Registered = 2;
    return St;
}

VOID AxisWskExit(VOID)
{
    if (Registered == 2)
        WskReleaseProviderNPI(&Registration);
    if (Registered >= 1)
        WskDeregister(&Registration);
    Registered = 0;
}

static IO_COMPLETION_ROUTINE SyncDone;
_Use_decl_annotations_
static NTSTATUS SyncDone(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Dev);
    UNREFERENCED_PARAMETER(Irp);
    KeSetEvent((PKEVENT)Ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS Wait(PIRP Irp, KEVENT *Ev, NTSTATUS St)
{
    if (St == STATUS_PENDING) {
        KeWaitForSingleObject(Ev, Executive, KernelMode, FALSE, NULL);
        St = Irp->IoStatus.Status;
    }
    return St;
}

// Datagrams arrived (or the socket is closing: Ind == NULL). DISPATCH_LEVEL possible.
static NTSTATUS WSKAPI ReceiveFrom(PVOID SocketContext, ULONG Flags, PWSK_DATAGRAM_INDICATION Ind)
{
    UNREFERENCED_PARAMETER(Flags);
    if (Ind)
        AxisRxIndications(SocketContext, Ind);
    return STATUS_SUCCESS;
}

static const WSK_CLIENT_DATAGRAM_DISPATCH DatagramDispatch = { ReceiveFrom };

NTSTATUS AxisSockOpen(AXIS_ADAPTER *A, USHORT Port) // PASSIVE_LEVEL
{
    KEVENT Ev;
    PIRP Irp;
    NTSTATUS St = WskStart();
    if (!NT_SUCCESS(St))
        return St;
    AxisSockClose(A);
    Irp = IoAllocateIrp(1, FALSE);
    if (!Irp)
        return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeEvent(&Ev, SynchronizationEvent, FALSE);
    IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
    St = Wait(Irp, &Ev, Provider.Dispatch->WskSocket(Provider.Client, AF_INET6, SOCK_DGRAM, IPPROTO_UDP,
                                                       WSK_FLAG_DATAGRAM_SOCKET, A, &DatagramDispatch, NULL, NULL, NULL, Irp));
    PWSK_SOCKET S = NT_SUCCESS(St) ? (PWSK_SOCKET)Irp->IoStatus.Information : NULL;
    if (S) {
        const WSK_PROVIDER_DATAGRAM_DISPATCH *D = S->Dispatch;
        SOCKADDR_IN6 Local = { .sin6_family = AF_INET6, .sin6_port = RtlUshortByteSwap(Port) }; // [::], IPv4 too
        ULONG Off = 0;
        IoReuseIrp(Irp, STATUS_UNSUCCESSFUL);
        IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
        St = Wait(Irp, &Ev, D->WskControlSocket(S, WskSetOption, IPV6_V6ONLY, IPPROTO_IPV6, sizeof(Off), &Off, 0, NULL, NULL, Irp));
        if (NT_SUCCESS(St)) {
            IoReuseIrp(Irp, STATUS_UNSUCCESSFUL);
            IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
            St = Wait(Irp, &Ev, D->WskBind(S, (PSOCKADDR)&Local, 0, Irp));
        }
        if (NT_SUCCESS(St)) {
            WSK_EVENT_CALLBACK_CONTROL C = { .NpiId = &NPI_WSK_INTERFACE_ID, .EventMask = WSK_EVENT_RECEIVE_FROM };
            St = D->WskControlSocket(S, WskSetOption, SO_WSK_EVENT_CALLBACK, SOL_SOCKET, sizeof(C), &C, 0, NULL, NULL, NULL);
        }
        if (NT_SUCCESS(St)) {
            A->Sock = S;
            A->Port = Port;
        } else {
            IoReuseIrp(Irp, STATUS_UNSUCCESSFUL);
            IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
            Wait(Irp, &Ev, D->WskCloseSocket(S, Irp));
        }
    }
    IoFreeIrp(Irp);
    return St;
}

VOID AxisSockClose(AXIS_ADAPTER *A) // PASSIVE_LEVEL
{
    PWSK_SOCKET S = InterlockedExchangePointer((PVOID *)&A->Sock, NULL);
    if (!S)
        return;
    KEVENT Ev;
    PIRP Irp = IoAllocateIrp(1, FALSE);
    if (!Irp)
        return;
    KeInitializeEvent(&Ev, SynchronizationEvent, FALSE);
    IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
    Wait(Irp, &Ev, ((const WSK_PROVIDER_DATAGRAM_DISPATCH *)S->Dispatch)->WskCloseSocket(S, Irp));
    IoFreeIrp(Irp);
}

// One WskSendMessages of a prepared list on a caller-owned IRP (reused). DISPATCH_LEVEL.
BOOLEAN AxisSockSendList(AXIS_ADAPTER *A, PIRP Irp, WSK_BUF_LIST *List, SOCKADDR_IN6 *To, PIO_COMPLETION_ROUTINE Done, PVOID Ctx)
{
    PWSK_SOCKET S = A->Sock;
    const WSK_PROVIDER_DATAGRAM_DISPATCH *D = S ? S->Dispatch : NULL;
    if (!D || !D->WskSendMessages)
        return FALSE;
    IoReuseIrp(Irp, STATUS_UNSUCCESSFUL);
    IoSetCompletionRoutine(Irp, Done, Ctx, TRUE, TRUE, TRUE);
    D->WskSendMessages(S, List, 0, (PSOCKADDR)To, 0, NULL, Irp);
    return TRUE;
}

// One datagram the service built (handshake, cookie, RESET, sealed control frame), sent from the
// listening port and waited for. PASSIVE_LEVEL (the control device's dispatch).
NTSTATUS AxisSockSendOne(AXIS_ADAPTER *A, const VOID *Data, ULONG Len, const axis_kif_ep *To)
{
    PWSK_SOCKET S = A->Sock;
    if (!S)
        return STATUS_DEVICE_NOT_READY;
    VOID *Copy = ExAllocatePool2(POOL_FLAG_NON_PAGED, Len, AXIS_TAG);
    PMDL Mdl = Copy ? IoAllocateMdl(Copy, Len, FALSE, FALSE, NULL) : NULL;
    PIRP Irp = Mdl ? IoAllocateIrp(1, FALSE) : NULL;
    NTSTATUS St = STATUS_INSUFFICIENT_RESOURCES;
    if (Irp) {
        KEVENT Ev;
        RtlCopyMemory(Copy, Data, Len);
        MmBuildMdlForNonPagedPool(Mdl);
        WSK_BUF B = { .Mdl = Mdl, .Offset = 0, .Length = Len };
        SOCKADDR_IN6 Dst = AxisSockaddr(To);
        KeInitializeEvent(&Ev, SynchronizationEvent, FALSE);
        IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
        St = Wait(Irp, &Ev, ((const WSK_PROVIDER_DATAGRAM_DISPATCH *)S->Dispatch)->WskSendTo(S, &B, 0, (PSOCKADDR)&Dst, 0, NULL, Irp));
        IoFreeIrp(Irp);
    }
    if (Mdl) IoFreeMdl(Mdl);
    if (Copy) ExFreePoolWithTag(Copy, AXIS_TAG);
    return St;
}
