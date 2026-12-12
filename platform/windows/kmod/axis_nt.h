// SPDX-License-Identifier: MIT
#pragma once
#include <ndis.h>

#define AXIS_NT_MTU 1420
#define AXIS_NT_LINK_SPEED 100000000000ULL // 100 Gb/s, as reported to the stack

typedef struct _AXIS_ADAPTER {
    NDIS_HANDLE MiniportAdapterHandle;
    LONG64 TxPackets, RxPackets;
} AXIS_ADAPTER;

NTSTATUS AxisDeviceDriverEntry(DRIVER_OBJECT *DriverObject, UNICODE_STRING *RegistryPath, MINIPORT_UNLOAD *Unload);
VOID AxisDeviceUnload(VOID);
