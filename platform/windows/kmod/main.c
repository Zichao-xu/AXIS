// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// AXIS Windows kernel data path (D010), driver entry. Structure after wireguard-nt
// (driver/main.c + device.c): an NDIS 6 miniport for a virtual IP adapter; the data plane
// lives here, the handshake in a userspace service.
#include <ndis.h>
#include "axis_nt.h"

DRIVER_INITIALIZE DriverEntry;
static MINIPORT_UNLOAD Unload;

_Use_decl_annotations_
NTSTATUS DriverEntry(DRIVER_OBJECT *DriverObject, UNICODE_STRING *RegistryPath)
{
    ExInitializeDriverRuntime(DrvRtPoolNxOptIn);
    NTSTATUS St = AxisAeadSetup();
    if (!NT_SUCCESS(St))
        return St;
    St = AxisDeviceDriverEntry(DriverObject, RegistryPath, Unload);
    if (!NT_SUCCESS(St))
        AxisAeadExit();
    return St;
}

_Use_decl_annotations_
static VOID Unload(DRIVER_OBJECT *DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    AxisDeviceUnload();
    AxisWskExit();
    AxisAeadExit();
}
