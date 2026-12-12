// SPDX-License-Identifier: MIT
// UDP through Winsock Kernel (D010 step 2), after wireguard-nt driver/socket.c in shape:
// one datagram socket per adapter, receive by event callback, send by asynchronous IRP.
#include <ndis.h>
#include <initguid.h> // instantiates NPI_WSK_INTERFACE_ID here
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

// A datagram arrived (or the socket is closing: Ind == NULL). DISPATCH_LEVEL possible.
static NTSTATUS WSKAPI ReceiveFrom(PVOID SocketContext, ULONG Flags, PWSK_DATAGRAM_INDICATION Ind)
{
    UNREFERENCED_PARAMETER(Flags);
    AXIS_ADAPTER *A = SocketContext;
    for (; Ind; Ind = Ind->Next)
        if (Ind->Buffer.Mdl && Ind->RemoteAddress && Ind->RemoteAddress->sa_family == AF_INET)
            AxisRx(A, Ind->Buffer.Mdl, (ULONG)Ind->Buffer.Offset, (ULONG)Ind->Buffer.Length, (SOCKADDR_IN *)Ind->RemoteAddress);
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
    St = Wait(Irp, &Ev, Provider.Dispatch->WskSocket(Provider.Client, AF_INET, SOCK_DGRAM, IPPROTO_UDP,
                                                       WSK_FLAG_DATAGRAM_SOCKET, A, &DatagramDispatch, NULL, NULL, NULL, Irp));
    PWSK_SOCKET S = NT_SUCCESS(St) ? (PWSK_SOCKET)Irp->IoStatus.Information : NULL;
    if (S) {
        const WSK_PROVIDER_DATAGRAM_DISPATCH *D = S->Dispatch;
        SOCKADDR_IN Local = { .sin_family = AF_INET, .sin_port = RtlUshortByteSwap(Port), .sin_addr.s_addr = INADDR_ANY };
        IoReuseIrp(Irp, STATUS_UNSUCCESSFUL);
        IoSetCompletionRoutine(Irp, SyncDone, &Ev, TRUE, TRUE, TRUE);
        St = Wait(Irp, &Ev, D->WskBind(S, (PSOCKADDR)&Local, 0, Irp));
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

typedef struct {
    WSK_BUF Buf;
    SOCKADDR_IN To;
    PMDL Mdl;
    PIRP Irp;
    __declspec(align(16)) UCHAR Data[1];
} SEND_CTX;

UCHAR *AxisSendAlloc(ULONG Len)
{
    SEND_CTX *C = ExAllocatePool2(POOL_FLAG_NON_PAGED, FIELD_OFFSET(SEND_CTX, Data) + Len, AXIS_TAG);
    return C ? C->Data : NULL;
}

static VOID SendFree(SEND_CTX *C)
{
    if (C->Mdl)
        IoFreeMdl(C->Mdl);
    if (C->Irp)
        IoFreeIrp(C->Irp);
    ExFreePoolWithTag(C, AXIS_TAG);
}

VOID AxisSendFree(UCHAR *Wire)
{
    SEND_CTX *C = CONTAINING_RECORD(Wire, SEND_CTX, Data);
    C->Mdl = NULL, C->Irp = NULL;
    SendFree(C);
}

static IO_COMPLETION_ROUTINE SendDone;
_Use_decl_annotations_
static NTSTATUS SendDone(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Dev);
    UNREFERENCED_PARAMETER(Irp);
    SendFree(Ctx);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

VOID AxisSockSend(AXIS_ADAPTER *A, UCHAR *Wire, ULONG Len, const SOCKADDR_IN *To)
{
    SEND_CTX *C = CONTAINING_RECORD(Wire, SEND_CTX, Data);
    PWSK_SOCKET S = A->Sock;
    C->Mdl = NULL, C->Irp = NULL;
    if (!S)
        goto drop;
    C->Mdl = IoAllocateMdl(C->Data, Len, FALSE, FALSE, NULL);
    C->Irp = IoAllocateIrp(1, FALSE);
    if (!C->Mdl || !C->Irp)
        goto drop;
    MmBuildMdlForNonPagedPool(C->Mdl);
    C->Buf.Mdl = C->Mdl, C->Buf.Offset = 0, C->Buf.Length = Len;
    C->To = *To;
    IoSetCompletionRoutine(C->Irp, SendDone, C, TRUE, TRUE, TRUE);
    ((const WSK_PROVIDER_DATAGRAM_DISPATCH *)S->Dispatch)->WskSendTo(S, &C->Buf, 0, (PSOCKADDR)&C->To, 0, NULL, C->Irp);
    return;
drop:
    InterlockedIncrement64(&A->TxDrops);
    SendFree(C);
}
