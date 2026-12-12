// SPDX-License-Identifier: MIT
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

AXIS_TX *AxisTxAlloc(ULONG N, ULONG DataBytes)
{
    // List doubles as scratch for N axis_bufs while the batch is sorted by lane
    SIZE_T ListBytes = max(N * sizeof(WSK_BUF_LIST), N * sizeof(axis_buf));
    SIZE_T Head = ALIGN_UP_BY(sizeof(AXIS_TX) + N * (sizeof(axis_buf) + sizeof(ULONG) + 1) + 16 + ListBytes, 64);
    AXIS_TX *T = ExAllocatePool2(POOL_FLAG_NON_PAGED, Head + DataBytes, AXIS_TAG); // zeroed
    if (!T)
        return NULL;
    T->Refs = 1, T->N = N, T->Size = DataBytes;
    T->Buf = (axis_buf *)(T + 1);
    T->Off = (ULONG *)(T->Buf + N);
    T->Lane = (UCHAR *)(T->Off + N);
    T->List = (WSK_BUF_LIST *)ALIGN_UP_POINTER_BY(T->Lane + N, 16);
    T->Data = (UCHAR *)T + Head;
    return T;
}

static VOID TxFree(AXIS_TX *T)
{
    if (T->Mdl)
        IoFreeMdl(T->Mdl);
    for (ULONG l = 0; l < AXIS_LANES; l++)
        if (T->Irp[l])
            IoFreeIrp(T->Irp[l]);
    ExFreePoolWithTag(T, AXIS_TAG);
}

VOID AxisTxPut(AXIS_TX *T)
{
    if (InterlockedDecrement(&T->Refs) == 0)
        TxFree(T);
}

static IO_COMPLETION_ROUTINE SendDone;
_Use_decl_annotations_
static NTSTATUS SendDone(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Dev);
    UNREFERENCED_PARAMETER(Irp);
    AxisTxPut(Ctx);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

// Submits packets First .. First+Count-1 of T (one lane) in one WskSendMessages. DISPATCH_LEVEL.
BOOLEAN AxisSockSendRange(AXIS_ADAPTER *A, AXIS_TX *T, ULONG First, ULONG Count, ULONG Slot)
{
    PWSK_SOCKET S = A->Sock;
    const WSK_PROVIDER_DATAGRAM_DISPATCH *D = S ? S->Dispatch : NULL;
    if (!D || !D->WskSendMessages)
        return FALSE;
    if (!T->Mdl) {
        T->Mdl = IoAllocateMdl(T->Data, T->Size, FALSE, FALSE, NULL);
        if (!T->Mdl)
            return FALSE;
        MmBuildMdlForNonPagedPool(T->Mdl);
    }
    PIRP Irp = T->Irp[Slot] = IoAllocateIrp(1, FALSE);
    if (!Irp)
        return FALSE;
    for (ULONG i = First; i < First + Count; i++) {
        T->List[i].Next = i + 1 < First + Count ? &T->List[i + 1] : NULL;
        T->List[i].Buffer.Mdl = T->Mdl;
        T->List[i].Buffer.Offset = T->Off[i];
        T->List[i].Buffer.Length = T->Buf[i].len;
    }
    InterlockedIncrement(&T->Refs);
    IoSetCompletionRoutine(Irp, SendDone, T, TRUE, TRUE, TRUE);
    D->WskSendMessages(S, &T->List[First], 0, (PSOCKADDR)&T->To, 0, NULL, Irp);
    return TRUE;
}
