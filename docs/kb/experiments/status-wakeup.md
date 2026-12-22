# Unix status thread wakeup on shutdown

The status thread checked a stop flag only between polls with a 500 ms
timeout, and leaving a data path joins that thread first. It now polls a
pipe as well. Closing the write end wakes it, even if it has yet to start
polling. The timeout stays. No new thread, timer or wire message.
The pipe entry must request POLLIN: with no requested events, macOS `poll`
did not report the hangup.

Time in `uapi_stop` on macOS ARM64, from a temporary harness around the
real listener, standalone and Mesh engines alike:

| Listener state | Before, mean (20 each) | After, mean (100 each) | After, max |
|---|---:|---:|---:|
| Just started | 0.04–0.05 ms | 0.04 ms | 0.10 ms |
| Idle | 478 ms | 0.17–0.23 ms | 2.62 ms |
| Partial request | 495 ms | 0.18–0.20 ms | 0.84 ms |

No descriptor leaked. On a Linux ARM64 guest, a standalone service on the
kernel path took 101–502 ms (mean 300) from SIGTERM to exit in ten runs
before the change and 11–21 ms (mean 16) in ten runs after it.

The first version of this change (`646c0d5`) was
also traced on a Linux ARM64 guest while the kernel path was removed. The
median receive gap fell from 128 to 44 ms in five normal pairs and from
530 to 40 ms (A to B) in three phase-shifted pairs. That measurement was
not repeated on this port. Detection and tunnel rebuild times are unchanged.
Windows and iOS use separate status code.
