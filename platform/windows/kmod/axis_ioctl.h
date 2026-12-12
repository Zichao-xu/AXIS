/* SPDX-License-Identifier: MIT */
/* IOCTL interface of the AXIS Windows driver (D010 step 2), shared with tool/axis-ntctl.c.
 * Control device \\.\AxisCtl, administrators only. Step 2 addresses the first adapter. */
#pragma once
#define AXIS_IOC_DEVICE L"\\\\.\\AxisCtl"
#define AXIS_IOC(n) CTL_CODE(FILE_DEVICE_NETWORK, 0x800 + (n), METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define AXIS_IOC_SET_PORT AXIS_IOC(1)
#define AXIS_IOC_SET_PEER AXIS_IOC(2)
#define AXIS_IOC_GET_STATS AXIS_IOC(3)
#define AXIS_IOC_AIPS 8

typedef struct { unsigned short Port; } AXIS_IOC_PORT_IN;

typedef struct {
    unsigned char TxKey[32], RxKey[32]; /* session keys; zero = keep the current keypair */
    unsigned long LocalIndex, RemoteIndex;
    unsigned long EpAddr;   /* IPv4, network order; 0 = keep */
    unsigned short EpPort;  /* network order */
    unsigned short NAip;
    struct { unsigned long Addr; unsigned long Cidr; } Aip[AXIS_IOC_AIPS]; /* Addr in network order */
} AXIS_IOC_PEER_IN;

typedef struct {
    unsigned __int64 TxPackets, RxPackets, TxBytes, RxBytes, TxDrops, RxDrops, RxOther, RxAuthFail, RxCoalesced;
    unsigned long EpAddr;
    unsigned short EpPort, Port;
} AXIS_IOC_STATS_OUT;
