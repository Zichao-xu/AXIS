// SPDX-License-Identifier: MIT
// AXIS Windows kernel data path (D010), driver entry. Structure after wireguard-nt
// (driver/main.c + device.c): an NDIS 6 miniport for a virtual IP adapter; the data plane
// will live here, the handshake in a userspace service. Skeleton: the adapter comes up and
// drops what it is given.
#include <ndis.h>
#include "axis_nt.h"

DRIVER_INITIALIZE DriverEntry;
static MINIPORT_UNLOAD Unload;

_Use_decl_annotations_
NTSTATUS DriverEntry(DRIVER_OBJECT *DriverObject, UNICODE_STRING *RegistryPath)
{
    ExInitializeDriverRuntime(DrvRtPoolNxOptIn);
    return AxisDeviceDriverEntry(DriverObject, RegistryPath, Unload);
}

_Use_decl_annotations_
static VOID Unload(DRIVER_OBJECT *DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    AxisDeviceUnload();
}
