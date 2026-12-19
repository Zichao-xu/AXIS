# Linux lane work ownership

2026-12-20. Experimental branch only. Compare the integrated E047 code
(d9c4b3b), [balanced targets](linux-lane-pipeline.md) (8c744bd) and
one worker per busy interval. No changes to peer identity, wire format,
replay or the choice of kernel path.

## What was being requeued

In the target 6.12.74 kernel, kernel/workqueue.c at __queue_work checks
whether the previous pool is still executing that work on this workqueue.
If so, it uses that pool even if the caller requested another CPU. This
keeps the callback non-reentrant. Merely choosing a different CPU when
the callback resubmits itself cannot override that rule.

With balanced targets on the board, 3,396 of 3,397 single-stream
callbacks came from producers. Only one came from the worker itself.
Of the producer requests that were accepted, 1,757 ran on a different
CPU from the target. 548 callbacks processed no batch. For four streams,
8,899 of 8,903 came from producers and 2,577 callbacks were empty.
A producer can successfully request another execution while the current
one is draining the queue. The current callback can consume that batch
before the next one starts. These observations identify redundant work.
They do not explain every CPU mismatch or every long RTT.

A test that kicked on an empty FIFO still produced 449 empty callbacks
out of 1,027 for one stream. Removing the last item from the FIFO leaves
a window while the worker is sealing it. A worker may also run multiple
queued batches from the CPU that submitted them as TCP processing moves
between CPUs.

## Trial

Use a per-lane count of outstanding queued batches, including the one
being sealed. Publish the buffer to the FIFO before incrementing the
count. Only the zero-to-one transition schedules work. Finish sealing
before decrementing. An arrival before the final decrement keeps the
worker going. An arrival after the count reaches zero schedules a new
turn, including when the previous callback has not returned yet.

The callback yields between batches. It no longer requeues itself after
16 batches. WQ_CPU_INTENSIVE keeps a long-running bound worker from
blocking other runnable work through pool concurrency accounting.
This does not reserve CPU time. Keep the inline path for idle small
packets and the existing full-queue fallback. The latter can still
overtake queued traffic. No new queue depth, affinity setting or worker
thread type. The count has a cost on each queued batch.

## Measurements

Read [dispatches](data/lane-requeue-dispatch.csv),
[board transfers](data/lane-requeue-board.csv) and
[VM transfers](data/lane-requeue-vm.csv) by run ID. In a lab build,
serialize logging of successful work submissions and callback starts
with a diagnostic spinlock. Match them FIFO per lane. Record requester,
requested and actual CPU and monotonic timestamps. For self-submission
the target is the current CPU. Also record every batch from just before
the queue decision until entry to sealing. No payloads or keys. Check
the unused tail of the 1,048,576-event buffer and match each queued
batch to an execution on that CPU. Tracing adds contention and is
excluded from the performance gate.

- callbacks counts starts. self counts accepted worker resubmissions.
  redirected counts producer requests executed off target. same_as_last
  counts consecutive starts for the same lane on the same CPU. empty
  counts starts with no queued batches before the next start or cutoff.
- batches includes inline sends. queued, same_submit_cpu and worker
  counts cover queued batches only. Dispatch percentiles measure time
  from accepted request initiation to callback entry. Wait percentiles
  measure queued batch delay, including time behind earlier batches.
  Neither measures pure scheduler run delay. Use nearest ranks.
- On OpenWrt ARM64 6.12.74 use the same temporary API adaptations and
  wired Linux x86-64 userspace receiver as the earlier pipeline test.
  Pin TCP to CPU 0 and echoes to CPU 1 on each end, sender service to 3
  and receiver service to 2 and 3. Measure five-second TCP receiver
  goodput and whole-board CPU from /proc/stat. Send direct and tunnel
  echoes concurrently, 480 each at 10 ms intervals. RTT percentiles
  cover replies only. Suffix s is one stream, m four, p four paced at
  300 Mbit/s each using 8192-byte writes and 50 us pacing.
- The initial a/b/b/a block compares integrated and balanced versions.
  Concurrent Mesh work resumed during this block. Exclude it. Traced
  f/g/h are integrated, balanced and empty-FIFO control. i3 is the
  counted trial under background load. These are diagnostic only. On
  i3s even direct echo p95 was 117.68 ms. No empty callbacks occurred
  in either i3 transfer. Other workload and lane choices differed.
- On a separate ARM64 Linux 7.0 VM, kernel sender to userspace receiver
  in network namespaces, l/m/n use integrated, balanced and counted
  builds respectively. Suffixes s/m indicate two-second one/four-flow
  transfers. The virtual link is a mechanism test only.
- For fixed-port repeats p/q/q/p use balanced and counted builds.
  Within each load send one then four streams for one second each,
  using the same source ports across versions. VM IDs append 1 or 4 to
  the dispatch ID. In r/s/s/r compare counted with queue depth 256
  and a lab-only depth of 16 (the earlier turn budget).

The two p loads started 12,493 callbacks, the two q loads 37. In q the
queues had no empty callbacks and no producer requests executed off
target. Single-stream VM throughput stayed within 8.56–8.74 Gbit/s
across these four runs. Four-stream throughput was 8.16–8.71 Gbit/s
for p and 8.73–8.74 for q. However combined queue wait p99 rose from
2.07/2.25 ms to 11.11/11.10 ms. A shorter queue gave 19,030 or more
retransmissions per transfer versus zero in r. Reject that change.
Stable target counts, fewer callbacks and goodput alone cannot clear
the latency gate.

The uninstrumented ARM64 kernel pair passed five initial pings and five
forced TCP retransmission checks. All 18 flows delivered bytes in
successive runs with 1, 4, 12 and 1 streams. All 12 subsequent pings
returned. The placement test now exercises the actual submission and
worker functions with deterministic arrivals during sealing and after
ownership release. It runs in make test. This is not a hotplug or
long-duration stress result.

## Final board comparison and decision

Hold the branch. During the uninstrumented d/e/e/d block (integrated /
counted / counted / integrated) every one of 76 receiver samples showed
competing Mesh tasks, ranging from 18 to 58. The wired receiver reported
1.57 Gbit/s before the block and 1.16 Gbit/s after it for a direct UDP
target of 1.8 Gbit/s. Its zero reported loss count disagrees with the
byte totals. Direct echo p95 reached 213.43 ms in e1m, alongside tunnel
p95 of 214.01 ms. No exclusive full-rate acceptance window was obtained.
The alternate virtual receiver lost 11.45% and 23.28% in direct tests.

Two-run medians per version, integrated / counted. Diagnostic only.

| Load | Mbit/s | Board CPU % | Echo p95 ms | Echo p99 ms |
|---|---:|---:|---:|---:|
| Four | 1683 / 1656 | 68.1 / 70.4 | 50.26 / 130.02 | 89.43 / 262.38 |
| One | 1679 / 1259 | 66.0 / 47.5 | 38.23 / 17.58 | 101.97 / 79.01 |
| Paced | 1176 / 1199 | 64.5 / 67.6 | 32.33 / 26.90 | 106.97 / 77.75 |

The single-stream drop and mixed CPU and latency observations prevent
clearance. Their magnitude cannot be attributed to the driver alone.
The counted worker can still keep one busy lane on a single CPU.
Retest only with a reserved receiver and a clean direct control.
