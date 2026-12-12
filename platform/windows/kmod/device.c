// SPDX-License-Identifier: MIT
// NDIS miniport of the AXIS adapter (D010): registration, attributes, OIDs, send / return.
// After wireguard-nt driver/device.c: NdisMediumIP, IF_TYPE_PROP_VIRTUAL, internal interface.
#include <ndis.h>
#include "axis_nt.h"

#define AXIS_NDIS_MIN ((6 << 16) | 30) // Windows 8 and later
#define AXIS_NDIS_MAX ((NDIS_MINIPORT_MAJOR_VERSION << 16) | NDIS_MINIPORT_MINOR_VERSION)

static NDIS_HANDLE MiniportDriverHandle;
static ULONG NdisVersion;
AXIS_ADAPTER *volatile AxisAdapter;
static LONG Adapters; // the control device lives while an adapter does, so the driver can unload

static NDIS_OID SupportedOids[] = {
    OID_GEN_MAXIMUM_TOTAL_SIZE, OID_GEN_CURRENT_LOOKAHEAD, OID_GEN_TRANSMIT_BUFFER_SPACE, OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_TRANSMIT_BLOCK_SIZE, OID_GEN_RECEIVE_BLOCK_SIZE, OID_GEN_VENDOR_DESCRIPTION, OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DRIVER_VERSION, OID_GEN_XMIT_OK, OID_GEN_RCV_OK, OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_INTERRUPT_MODERATION, OID_GEN_LINK_PARAMETERS, OID_PNP_SET_POWER, OID_PNP_QUERY_POWER, OID_GEN_STATISTICS, OID_TCP_OFFLOAD_PARAMETERS,
};

static VOID IndicateLink(AXIS_ADAPTER *A, NDIS_MEDIA_CONNECT_STATE State)
{
    NDIS_LINK_STATE Link = { .Header = { .Type = NDIS_OBJECT_TYPE_DEFAULT, .Revision = NDIS_LINK_STATE_REVISION_1,
                                         .Size = NDIS_SIZEOF_LINK_STATE_REVISION_1 },
                             .MediaConnectState = State,
                             .MediaDuplexState = MediaDuplexStateFull,
                             .XmitLinkSpeed = AXIS_NT_LINK_SPEED,
                             .RcvLinkSpeed = AXIS_NT_LINK_SPEED,
                             .PauseFunctions = NdisPauseFunctionsUnsupported };
    NDIS_STATUS_INDICATION Ind = { .Header = { .Type = NDIS_OBJECT_TYPE_STATUS_INDICATION,
                                               .Revision = NDIS_STATUS_INDICATION_REVISION_1,
                                               .Size = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1 },
                                   .SourceHandle = A->MiniportAdapterHandle,
                                   .StatusCode = NDIS_STATUS_LINK_STATE,
                                   .StatusBuffer = &Link,
                                   .StatusBufferSize = sizeof(Link) };
    NdisMIndicateStatusEx(A->MiniportAdapterHandle, &Ind);
}

// Receive checksum offload: packets that opened are authenticated end to end, so the stack need
// not verify their checksums again (as wireguard-nt). Revision ladder as wireguard-nt's.
static NDIS_STATUS SetOffload(NDIS_HANDLE H)
{
    ULONG V = NdisVersion;
    NDIS_OFFLOAD O = {
        .Header = { .Type = NDIS_OBJECT_TYPE_OFFLOAD,
                    .Revision = V < NDIS_RUNTIME_VERSION_670   ? NDIS_OFFLOAD_REVISION_4
                                : V < NDIS_RUNTIME_VERSION_683 ? NDIS_OFFLOAD_REVISION_5
                                : V < NDIS_RUNTIME_VERSION_685 ? NDIS_OFFLOAD_REVISION_6
                                : V < NDIS_RUNTIME_VERSION_689 ? NDIS_OFFLOAD_REVISION_7
                                                               : NDIS_OFFLOAD_REVISION_8,
                    .Size = V < NDIS_RUNTIME_VERSION_670   ? NDIS_SIZEOF_NDIS_OFFLOAD_REVISION_4
                            : V < NDIS_RUNTIME_VERSION_683 ? NDIS_SIZEOF_NDIS_OFFLOAD_REVISION_5
                            : V < NDIS_RUNTIME_VERSION_685 ? NDIS_SIZEOF_NDIS_OFFLOAD_REVISION_6
                            : V < NDIS_RUNTIME_VERSION_689 ? NDIS_SIZEOF_NDIS_OFFLOAD_REVISION_7
                                                           : NDIS_SIZEOF_NDIS_OFFLOAD_REVISION_8 },
        .Checksum = { .IPv4Receive = { .IpOptionsSupported = NDIS_OFFLOAD_SUPPORTED,
                                       .TcpOptionsSupported = NDIS_OFFLOAD_SUPPORTED,
                                       .TcpChecksum = NDIS_OFFLOAD_SUPPORTED,
                                       .UdpChecksum = NDIS_OFFLOAD_SUPPORTED,
                                       .IpChecksum = NDIS_OFFLOAD_SUPPORTED },
                      .IPv6Receive = { .IpExtensionHeadersSupported = NDIS_OFFLOAD_SUPPORTED,
                                       .TcpOptionsSupported = NDIS_OFFLOAD_SUPPORTED,
                                       .TcpChecksum = NDIS_OFFLOAD_SUPPORTED,
                                       .UdpChecksum = NDIS_OFFLOAD_SUPPORTED } },
        .Rsc = { .IPv4 = { .Enabled = TRUE } }, // coalesced TCP indications (data.c)
    };
    NDIS_TCP_CONNECTION_OFFLOAD C = { .Header = { .Type = NDIS_OBJECT_TYPE_DEFAULT,
                                                  .Revision = NDIS_TCP_CONNECTION_OFFLOAD_REVISION_1,
                                                  .Size = NDIS_SIZEOF_TCP_CONNECTION_OFFLOAD_REVISION_1 } };
    NDIS_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES A = {
        .Header = { .Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES,
                    .Revision = NDIS_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES_REVISION_1,
                    .Size = NDIS_SIZEOF_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES_REVISION_1 },
        .DefaultOffloadConfiguration = &O,
        .HardwareOffloadCapabilities = &O,
        .DefaultTcpConnectionOffloadConfiguration = &C,
        .TcpConnectionOffloadHardwareCapabilities = &C,
    };
    return NdisMSetMiniportAttributes(H, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&A);
}

static MINIPORT_INITIALIZE InitializeEx;
_Use_decl_annotations_
static NDIS_STATUS InitializeEx(NDIS_HANDLE MiniportAdapterHandle, NDIS_HANDLE MiniportDriverContext,
                                PNDIS_MINIPORT_INIT_PARAMETERS MiniportInitParameters)
{
    UNREFERENCED_PARAMETER(MiniportDriverContext);
    UNREFERENCED_PARAMETER(MiniportInitParameters);
    AXIS_ADAPTER *A = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*A), AXIS_TAG); // zeroed
    if (!A)
        return NDIS_STATUS_RESOURCES;
    A->MiniportAdapterHandle = MiniportAdapterHandle;
    for (int l = 0; l < AXIS_LANES; l++)
        KeInitializeSpinLock(&A->LaneLock[l]);
    AxisRxQueuesInit(A);
    A->Cpus = KeQueryMaximumProcessorCountEx(ALL_PROCESSOR_GROUPS);
    A->Defer = ExAllocatePool2(POOL_FLAG_NON_PAGED, A->Cpus * sizeof(AXIS_DEFER), AXIS_TAG); // NULL: no deferral
    NET_BUFFER_LIST_POOL_PARAMETERS Pool = { .Header = { .Type = NDIS_OBJECT_TYPE_DEFAULT,
                                                         .Revision = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1,
                                                         .Size = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1 },
                                             .ProtocolId = NDIS_PROTOCOL_ID_DEFAULT,
                                             .fAllocateNetBuffer = TRUE,
                                             .PoolTag = AXIS_TAG };
    A->NblPool = NdisAllocateNetBufferListPool(MiniportAdapterHandle, &Pool);
    if (!A->NblPool) {
        ExFreePoolWithTag(A, AXIS_TAG);
        return NDIS_STATUS_RESOURCES;
    }

    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES Reg = {
        .Header = { .Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES,
                    .Revision = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2,
                    .Size = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2 },
        .AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_NO_HALT_ON_SUSPEND | NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK,
        .InterfaceType = NdisInterfaceInternal,
        .MiniportAdapterContext = A,
    };
    NDIS_STATUS Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&Reg);
    if (Status != NDIS_STATUS_SUCCESS)
        goto fail;

    NDIS_PM_CAPABILITIES Pm = { .Header = { .Type = NDIS_OBJECT_TYPE_DEFAULT, .Revision = NDIS_PM_CAPABILITIES_REVISION_1,
                                            .Size = NDIS_SIZEOF_NDIS_PM_CAPABILITIES_REVISION_1 },
                                .MinMagicPacketWakeUp = NdisDeviceStateUnspecified,
                                .MinPatternWakeUp = NdisDeviceStateUnspecified,
                                .MinLinkChangeWakeUp = NdisDeviceStateUnspecified };
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES Gen = {
        .Header = { .Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES,
                    .Revision = NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2,
                    .Size = NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2 },
        .MediaType = NdisMediumIP,
        .PhysicalMediumType = NdisPhysicalMediumUnspecified,
        .MtuSize = AXIS_NT_MTU,
        .MaxXmitLinkSpeed = AXIS_NT_LINK_SPEED,
        .MaxRcvLinkSpeed = AXIS_NT_LINK_SPEED,
        .XmitLinkSpeed = AXIS_NT_LINK_SPEED,
        .RcvLinkSpeed = AXIS_NT_LINK_SPEED,
        .MediaConnectState = MediaConnectStateDisconnected,
        .MediaDuplexState = MediaDuplexStateFull,
        .LookaheadSize = AXIS_NT_MTU,
        .MacOptions = NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA,
        .SupportedPacketFilters = NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_ALL_MULTICAST |
                                  NDIS_PACKET_TYPE_BROADCAST | NDIS_PACKET_TYPE_ALL_LOCAL | NDIS_PACKET_TYPE_ALL_FUNCTIONAL,
        .AccessType = NET_IF_ACCESS_BROADCAST,
        .DirectionType = NET_IF_DIRECTION_SENDRECEIVE,
        .ConnectionType = NET_IF_CONNECTION_DEDICATED,
        .IfType = IF_TYPE_PROP_VIRTUAL,
        .IfConnectorPresent = FALSE,
        .SupportedStatistics = NDIS_STATISTICS_XMIT_OK_SUPPORTED | NDIS_STATISTICS_RCV_OK_SUPPORTED,
        .SupportedOidList = SupportedOids,
        .SupportedOidListLength = sizeof(SupportedOids),
        .PowerManagementCapabilitiesEx = &Pm,
    };
    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&Gen);
    if (Status != NDIS_STATUS_SUCCESS)
        goto fail;
    Status = SetOffload(MiniportAdapterHandle);
    if (Status != NDIS_STATUS_SUCCESS)
        goto fail;
    if (InterlockedIncrement(&Adapters) == 1 && !NT_SUCCESS(AxisIoctlInit(MiniportDriverHandle))) {
        InterlockedDecrement(&Adapters);
        Status = NDIS_STATUS_FAILURE;
        goto fail;
    }
    InterlockedCompareExchangePointer((PVOID *)&AxisAdapter, A, NULL);
    return NDIS_STATUS_SUCCESS;
fail:
    NdisFreeNetBufferListPool(A->NblPool);
    ExFreePoolWithTag(A, AXIS_TAG);
    return Status;
}

static MINIPORT_HALT HaltEx;
_Use_decl_annotations_
static VOID HaltEx(NDIS_HANDLE MiniportAdapterContext, NDIS_HALT_ACTION HaltAction)
{
    UNREFERENCED_PARAMETER(HaltAction);
    AXIS_ADAPTER *A = MiniportAdapterContext;
    InterlockedCompareExchangePointer((PVOID *)&AxisAdapter, NULL, A);
    AxisSockClose(A);
    AxisRxQueuesFree(A);
    AxisPeerReset(A);
    if (InterlockedDecrement(&Adapters) == 0)
        AxisIoctlExit();
    if (A->Defer)
        ExFreePoolWithTag(A->Defer, AXIS_TAG);
    NdisFreeNetBufferListPool(A->NblPool);
    ExFreePoolWithTag(A, AXIS_TAG);
}

static MINIPORT_PAUSE Pause;
_Use_decl_annotations_
static NDIS_STATUS Pause(NDIS_HANDLE MiniportAdapterContext, PNDIS_MINIPORT_PAUSE_PARAMETERS PauseParameters)
{
    UNREFERENCED_PARAMETER(PauseParameters);
    AXIS_ADAPTER *A = MiniportAdapterContext;
    InterlockedExchange(&A->Running, 0);
    IndicateLink(A, MediaConnectStateDisconnected);
    InterlockedExchange(&A->PausePending, 1);
    if (ReadAcquire(&A->RxOutstanding) == 0 && InterlockedExchange(&A->PausePending, 0))
        return NDIS_STATUS_SUCCESS;
    return NDIS_STATUS_PENDING; // completed by the last returned receive (AxisRxReturn)
}

static MINIPORT_RESTART Restart;
_Use_decl_annotations_
static NDIS_STATUS Restart(NDIS_HANDLE MiniportAdapterContext, PNDIS_MINIPORT_RESTART_PARAMETERS RestartParameters)
{
    UNREFERENCED_PARAMETER(RestartParameters);
    AXIS_ADAPTER *A = MiniportAdapterContext;
    InterlockedExchange(&A->Running, 1);
    IndicateLink(A, MediaConnectStateConnected);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS QueryU32(NDIS_OID_REQUEST *R, ULONG V)
{
    if (R->DATA.QUERY_INFORMATION.InformationBufferLength < sizeof(ULONG)) {
        R->DATA.QUERY_INFORMATION.BytesNeeded = sizeof(ULONG);
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }
    *(ULONG *)R->DATA.QUERY_INFORMATION.InformationBuffer = V;
    R->DATA.QUERY_INFORMATION.BytesWritten = sizeof(ULONG);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS QueryU64(NDIS_OID_REQUEST *R, ULONG64 V)
{
    ULONG Len = R->DATA.QUERY_INFORMATION.InformationBufferLength;
    if (Len < sizeof(ULONG)) {
        R->DATA.QUERY_INFORMATION.BytesNeeded = sizeof(ULONG64);
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }
    if (Len >= sizeof(ULONG64)) {
        *(ULONG64 *)R->DATA.QUERY_INFORMATION.InformationBuffer = V;
        R->DATA.QUERY_INFORMATION.BytesWritten = sizeof(ULONG64);
    } else {
        *(ULONG *)R->DATA.QUERY_INFORMATION.InformationBuffer = (ULONG)V;
        R->DATA.QUERY_INFORMATION.BytesWritten = sizeof(ULONG);
    }
    return NDIS_STATUS_SUCCESS;
}

static MINIPORT_OID_REQUEST OidRequest;
_Use_decl_annotations_
static NDIS_STATUS OidRequest(NDIS_HANDLE MiniportAdapterContext, PNDIS_OID_REQUEST R)
{
    AXIS_ADAPTER *A = MiniportAdapterContext;
    switch (R->RequestType) {
    case NdisRequestQueryInformation:
    case NdisRequestQueryStatistics:
        switch (R->DATA.QUERY_INFORMATION.Oid) {
        case OID_GEN_MAXIMUM_TOTAL_SIZE:
        case OID_GEN_TRANSMIT_BLOCK_SIZE:
        case OID_GEN_RECEIVE_BLOCK_SIZE:
        case OID_GEN_CURRENT_LOOKAHEAD:
            return QueryU32(R, AXIS_NT_MTU);
        case OID_GEN_TRANSMIT_BUFFER_SPACE:
        case OID_GEN_RECEIVE_BUFFER_SPACE:
            return QueryU32(R, AXIS_NT_MTU * 1024);
        case OID_GEN_VENDOR_ID:
            return QueryU32(R, 0x00ffffff);
        case OID_GEN_VENDOR_DRIVER_VERSION:
            return QueryU32(R, (0 << 16) | 1);
        case OID_GEN_XMIT_OK:
            return QueryU64(R, (ULONG64)ReadNoFence64(&A->TxPackets));
        case OID_GEN_RCV_OK:
            return QueryU64(R, (ULONG64)ReadNoFence64(&A->RxPackets));
        case OID_GEN_VENDOR_DESCRIPTION: {
            static const char Desc[] = "AXIS Tunnel";
            if (R->DATA.QUERY_INFORMATION.InformationBufferLength < sizeof(Desc)) {
                R->DATA.QUERY_INFORMATION.BytesNeeded = sizeof(Desc);
                return NDIS_STATUS_BUFFER_TOO_SHORT;
            }
            RtlCopyMemory(R->DATA.QUERY_INFORMATION.InformationBuffer, Desc, sizeof(Desc));
            R->DATA.QUERY_INFORMATION.BytesWritten = sizeof(Desc);
            return NDIS_STATUS_SUCCESS;
        }
        case OID_GEN_INTERRUPT_MODERATION: {
            NDIS_INTERRUPT_MODERATION_PARAMETERS *M = R->DATA.QUERY_INFORMATION.InformationBuffer;
            if (R->DATA.QUERY_INFORMATION.InformationBufferLength < NDIS_SIZEOF_INTERRUPT_MODERATION_PARAMETERS_REVISION_1) {
                R->DATA.QUERY_INFORMATION.BytesNeeded = NDIS_SIZEOF_INTERRUPT_MODERATION_PARAMETERS_REVISION_1;
                return NDIS_STATUS_BUFFER_TOO_SHORT;
            }
            M->Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
            M->Header.Revision = NDIS_INTERRUPT_MODERATION_PARAMETERS_REVISION_1;
            M->Header.Size = NDIS_SIZEOF_INTERRUPT_MODERATION_PARAMETERS_REVISION_1;
            M->Flags = 0;
            M->InterruptModeration = NdisInterruptModerationNotSupported;
            R->DATA.QUERY_INFORMATION.BytesWritten = NDIS_SIZEOF_INTERRUPT_MODERATION_PARAMETERS_REVISION_1;
            return NDIS_STATUS_SUCCESS;
        }
        case OID_PNP_QUERY_POWER:
            R->DATA.QUERY_INFORMATION.BytesWritten = 0;
            return NDIS_STATUS_SUCCESS;
        case OID_GEN_STATISTICS: {
            NDIS_STATISTICS_INFO *S = R->DATA.QUERY_INFORMATION.InformationBuffer;
            if (R->DATA.QUERY_INFORMATION.InformationBufferLength < NDIS_SIZEOF_STATISTICS_INFO_REVISION_1) {
                R->DATA.QUERY_INFORMATION.BytesNeeded = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
                return NDIS_STATUS_BUFFER_TOO_SHORT;
            }
            RtlZeroMemory(S, NDIS_SIZEOF_STATISTICS_INFO_REVISION_1);
            S->Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
            S->Header.Revision = NDIS_STATISTICS_INFO_REVISION_1;
            S->Header.Size = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
            S->SupportedStatistics = NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV | NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT |
                                     NDIS_STATISTICS_FLAGS_VALID_DIRECTED_BYTES_RCV | NDIS_STATISTICS_FLAGS_VALID_DIRECTED_BYTES_XMIT |
                                     NDIS_STATISTICS_FLAGS_VALID_RCV_DISCARDS | NDIS_STATISTICS_FLAGS_VALID_XMIT_DISCARDS;
            S->ifHCInUcastPkts = (ULONG64)A->RxPackets, S->ifHCInUcastOctets = (ULONG64)A->RxBytes;
            S->ifHCOutUcastPkts = (ULONG64)A->TxPackets, S->ifHCOutUcastOctets = (ULONG64)A->TxBytes;
            S->ifInDiscards = (ULONG64)(A->RxDrops + A->RxAuthFail), S->ifOutDiscards = (ULONG64)A->TxDrops;
            R->DATA.QUERY_INFORMATION.BytesWritten = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
            return NDIS_STATUS_SUCCESS;
        }
        }
        return NDIS_STATUS_NOT_SUPPORTED;
    case NdisRequestSetInformation:
        switch (R->DATA.SET_INFORMATION.Oid) {
        case OID_GEN_CURRENT_PACKET_FILTER:
        case OID_GEN_CURRENT_LOOKAHEAD:
        case OID_GEN_INTERRUPT_MODERATION:
        case OID_GEN_LINK_PARAMETERS:
        case OID_PNP_SET_POWER:
        case OID_TCP_OFFLOAD_PARAMETERS:
            R->DATA.SET_INFORMATION.BytesRead = R->DATA.SET_INFORMATION.InformationBufferLength;
            return NDIS_STATUS_SUCCESS;
        }
        return NDIS_STATUS_NOT_SUPPORTED;
    default:
        return NDIS_STATUS_INVALID_PARAMETER;
    }
}

static MINIPORT_CANCEL_OID_REQUEST CancelOidRequest;
_Use_decl_annotations_
static VOID CancelOidRequest(NDIS_HANDLE MiniportAdapterContext, PVOID RequestId)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(RequestId);
}

VOID AxisSendNbls(AXIS_ADAPTER *A, NET_BUFFER_LIST *Nbls, BOOLEAN AtDispatch)
{
    if (ReadAcquire(&A->Running))
        AxisTx(A, Nbls); // copies each packet out: the lists complete now
    else
        for (NET_BUFFER_LIST *L = Nbls; L; L = NET_BUFFER_LIST_NEXT_NBL(L))
            NET_BUFFER_LIST_STATUS(L) = NDIS_STATUS_PAUSED;
    NdisMSendNetBufferListsComplete(A->MiniportAdapterHandle, Nbls, AtDispatch ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0);
}

static MINIPORT_SEND_NET_BUFFER_LISTS SendNetBufferLists;
_Use_decl_annotations_
static VOID SendNetBufferLists(NDIS_HANDLE MiniportAdapterContext, PNET_BUFFER_LIST NetBufferLists, NDIS_PORT_NUMBER PortNumber,
                               ULONG SendFlags)
{
    UNREFERENCED_PARAMETER(PortNumber);
    AXIS_ADAPTER *A = MiniportAdapterContext;
    if (KeGetCurrentIrql() == DISPATCH_LEVEL && A->Defer) { // inside our own indication on this processor?
        AXIS_DEFER *D = &A->Defer[KeGetCurrentProcessorNumberEx(NULL)];
        if (D->On) {
            *D->Tail = NetBufferLists;
            NET_BUFFER_LIST *L = NetBufferLists;
            while (NET_BUFFER_LIST_NEXT_NBL(L))
                L = NET_BUFFER_LIST_NEXT_NBL(L);
            D->Tail = &NET_BUFFER_LIST_NEXT_NBL(L);
            D->Held++;
            return; // sent with the drain's held sends (data.c)
        }
    }
    AxisSendNbls(A, NetBufferLists, NDIS_TEST_SEND_AT_DISPATCH_LEVEL(SendFlags));
}

static MINIPORT_RETURN_NET_BUFFER_LISTS ReturnNetBufferLists;
_Use_decl_annotations_
static VOID ReturnNetBufferLists(NDIS_HANDLE MiniportAdapterContext, PNET_BUFFER_LIST NetBufferLists, ULONG ReturnFlags)
{
    UNREFERENCED_PARAMETER(ReturnFlags);
    AxisRxReturn(MiniportAdapterContext, NetBufferLists);
}

static MINIPORT_CANCEL_SEND CancelSend;
_Use_decl_annotations_
static VOID CancelSend(NDIS_HANDLE MiniportAdapterContext, PVOID CancelId)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(CancelId);
}

static MINIPORT_DEVICE_PNP_EVENT_NOTIFY DevicePnPEventNotify;
_Use_decl_annotations_
static VOID DevicePnPEventNotify(NDIS_HANDLE MiniportAdapterContext, PNET_DEVICE_PNP_EVENT NetDevicePnPEvent)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(NetDevicePnPEvent);
}

static MINIPORT_SHUTDOWN ShutdownEx;
_Use_decl_annotations_
static VOID ShutdownEx(NDIS_HANDLE MiniportAdapterContext, NDIS_SHUTDOWN_ACTION ShutdownAction)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(ShutdownAction);
}

NTSTATUS AxisDeviceDriverEntry(DRIVER_OBJECT *DriverObject, UNICODE_STRING *RegistryPath, MINIPORT_UNLOAD *Unload)
{
    ULONG V = NdisGetVersion();
    if (V < AXIS_NDIS_MIN)
        return NDIS_STATUS_UNSUPPORTED_REVISION;
    if (V > AXIS_NDIS_MAX)
        V = AXIS_NDIS_MAX;
    NdisVersion = V;
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS M = {
        .Header = { .Type = NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS,
                    .Revision = NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2,
                    .Size = NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2 },
        .MajorNdisVersion = (UCHAR)(V >> 16),
        .MinorNdisVersion = (UCHAR)V,
        .MajorDriverVersion = 0,
        .MinorDriverVersion = 1,
        .InitializeHandlerEx = InitializeEx,
        .HaltHandlerEx = HaltEx,
        .UnloadHandler = Unload,
        .PauseHandler = Pause,
        .RestartHandler = Restart,
        .OidRequestHandler = OidRequest,
        .SendNetBufferListsHandler = SendNetBufferLists,
        .ReturnNetBufferListsHandler = ReturnNetBufferLists,
        .CancelSendHandler = CancelSend,
        .DevicePnPEventNotifyHandler = DevicePnPEventNotify,
        .ShutdownHandlerEx = ShutdownEx,
        .CancelOidRequestHandler = CancelOidRequest,
    };
    return NdisMRegisterMiniportDriver(DriverObject, RegistryPath, NULL, &M, &MiniportDriverHandle);
}

VOID AxisDeviceUnload(VOID)
{
    NdisMDeregisterMiniportDriver(MiniportDriverHandle);
}
