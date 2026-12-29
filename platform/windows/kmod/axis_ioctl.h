/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/* IOCTL interface of the AXIS Windows driver (D010 step 2), shared with tool/axis-ntctl.c.
 * Control device \\.\AxisCtl, administrators only. Step 2 addresses the first adapter. */
#pragma once
#define AXIS_IOC_DEVICE L"\\\\.\\AxisCtl"
#define AXIS_IOC(n) CTL_CODE(FILE_DEVICE_NETWORK, 0x800 + (n), METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define AXIS_IOC_GET_STATS AXIS_IOC(3)  /* device counters (AXIS_IOC_STATS_OUT) */
/* D011 control interface: command c of axis_kif.h with its message struct as the input buffer;
 * GET_PEER answers axis_kif_stats; GET_EVENT pends until an event (axis_kif_event) is there. */
#define AXIS_IOC_KIF(c) AXIS_IOC(0x20 + (c))
#define AXIS_IOC_KIF_CMD(code) ((((code) >> 2) & 0xfff) - 0x820) /* the command of an AXIS_IOC_KIF code */
#define AXIS_IOC_GET_EVENT AXIS_IOC(0x30)
#define AXIS_IOC_GET_PROF AXIS_IOC(4)
typedef struct {
    unsigned __int64 TxPackets, RxPackets, TxBytes, RxBytes, TxDrops, RxDrops, RxOther, RxAuthFail, RxCoalesced;
    unsigned long Port;
} AXIS_IOC_STATS_OUT;

/* Per-stage cost of the data path (D010): ticks of KeQueryPerformanceCounter spent in each stage
 * and the packets that went through it, so ns per packet = Ticks * 1e9 / Freq / Packets. */
enum { AXIS_P_RX_COPY, AXIS_P_RX_OPEN, AXIS_P_RX_QUEUE, AXIS_P_RX_RESEQ, AXIS_P_RX_BUILD, AXIS_P_RX_INDICATE,
       AXIS_P_TX_COPY, AXIS_P_TX_SEAL, AXIS_P_TX_SUBMIT, AXIS_P_N };
typedef struct {
    unsigned __int64 Freq;
    unsigned __int64 Ticks[AXIS_P_N], Packets[AXIS_P_N], Calls[AXIS_P_N];
} AXIS_IOC_PROF_OUT;
