#!/usr/bin/env python3
"""Cross TCP and echo CPU placement within live four-stream transfers."""
import json
import os
import subprocess as sp
import sys
import tempfile
import time
from contextlib import ExitStack
from pathlib import Path

import cross
import load

# Balanced order: each cell occurs once at each position and follows every
# other cell once. A pair uses its first CPU for send and second for receive.
ORDERS = ("0132", "1203", "2310", "3021")


def pin(process, cpu):
    threads = [int(t.name) for t in Path(f"/proc/{process.pid}/task").iterdir()]
    if len(threads) < 5:
        raise RuntimeError("Expected an iperf3 thread per TCP stream")
    for tid in threads:
        os.sched_setaffinity(tid, {cpu})
        if os.sched_getaffinity(tid) != {cpu}:
            raise RuntimeError("Affinity not applied")


def wait_ns(pid):
    return int(Path(f"/proc/{pid}/schedstat").read_text().split()[1])


def probe(name):
    subnet = cross.PATHS[name]
    load.SRC, load.DST = f"10.{subnet}.0.1", f"10.{subnet}.0.2"
    start = wait_ns("self")
    result = load.probe(2, 64)
    result["wait_ms"] = (wait_ns("self") - start) / 1e6
    print(json.dumps(result))


def steer(mask):
    # Only the disposable underlay, never the host or the tunnel devices.
    for suffix in "ab":
        ns = "km" + suffix
        knob = f"/sys/class/net/v{suffix}/queues/rx-0/rps_cpus"
        actual = sp.check_output(["ip", "netns", "exec", ns, "sh", "-ec",
                                  'echo "$1" > "$2"; cat "$2"', "sh", mask, knob], text=True)
        if int(actual.strip(), 16) != int(mask, 16):
            raise RuntimeError(f"Unexpected RPS mask in {ns}")


def net_rx():
    for line in Path("/proc/softirqs").read_text().splitlines():
        if line.lstrip().startswith("NET_RX:"):
            return list(map(int, line.split()[1:]))
    raise RuntimeError("Missing NET_RX counters")


def transfer(index, path, echoes, rps=False):
    subnet = cross.PATHS[path]
    src, dst = f"10.{subnet}.0.1", f"10.{subnet}.0.2"
    port = 31000 + index * 8
    rows = []
    with ExitStack() as stack:
        rx = stack.enter_context(tempfile.TemporaryFile())
        sink = load.peer("iperf3", "-s", "-1", "-B", dst, "-p", str(port), "-J", output=rx)
        stack.callback(load.finish, sink)
        time.sleep(.2)
        cmd = ["iperf3", "-B", src, "-c", dst, "-p", str(port), "--cport", str(port+1000),
               "-t", "13", "-P", "4", "-b", "1250000000"]
        client = sp.Popen(cmd, stdout=sp.DEVNULL)
        stack.callback(load.finish, client)
        start = time.monotonic()
        for pos, cell in enumerate(ORDERS[index]):
            bulk, small = (0, 0) if rps else divmod(int(cell), 2)
            tick = start + 3*pos
            time.sleep(max(0, tick+.55-time.monotonic()))
            if rps:
                mask = "03cf"[int(cell)]
                steer(mask)
            pin(client, 2*bulk)
            pin(sink, 2*bulk+1)
            for echo in echoes.values():
                os.sched_setaffinity(echo.pid, {2*small+1})
            time.sleep(max(0, tick+1-time.monotonic()))
            if rps:
                rx_before = net_rx()
                t0, idle0 = cross.cpu()
            before = {k: wait_ns(e.pid) for k, e in echoes.items()}
            tasks = {}
            for name in echoes:
                p = sp.Popen(["taskset", "-c", str(2*small), sys.executable, __file__, name],
                             stdout=sp.PIPE, text=True)
                stack.callback(load.finish, p)
                tasks[name] = p
            results = {k: json.loads(p.communicate(timeout=5)[0]) for k, p in tasks.items()}
            for k, e in echoes.items():
                results[k]["echo_wait_ms"] = (wait_ns(e.pid)-before[k])/1e6
            if time.monotonic() > tick+3.55:
                raise RuntimeError("Probe overran placement window")
            row = dict(round=index, background=path, bulk=bulk, small=small, probes=results)
            if rps:
                t1, idle1 = cross.cpu()
                row.update(rps=mask, busy=1-(idle1-idle0)/(t1-t0),
                           net_rx=[b-a for a, b in zip(rx_before, net_rx())])
            rows.append(row)
        if client.wait(timeout=5) or sink.wait(timeout=5):
            raise RuntimeError("TCP load failed")
        rx.seek(0)
        intervals = json.load(rx)["intervals"]
        for pos, row in enumerate(rows):
            segments = [i["sum"] for i in intervals[1+3*pos:3+3*pos]]
            if len(segments) != 2 or any(abs(s["seconds"]-1) > .1 for s in segments):
                raise RuntimeError("Invalid receiver interval")
            row["gbps"] = 8e-9*sum(s["bytes"] for s in segments)/sum(s["seconds"] for s in segments)
            print(json.dumps(row), flush=True)


def run(rps=False):
    paths = list(cross.PATHS)
    with ExitStack() as stack:
        echoes = {}
        if rps:
            stack.callback(steer, "c")  # cross.sh starts both interfaces on CPUs 2 and 3
        for path in paths:
            p = load.peer(sys.executable, cross.SCRIPT, "echo", path)
            stack.callback(load.finish, p)
            if p.stdout.readline().strip() != "ready":
                raise RuntimeError("Missing echo server")
            echoes[path] = p
        for i in range(len(ORDERS)):
            j = i % len(paths)
            for path in paths[j:] + paths[:j]:
                transfer(i, path, echoes, rps)


if __name__ == "__main__":
    if sys.argv[1:] == ["--rps"]:
        run(rps=True)
    elif sys.argv[1:] in ([], ["--placement"]):
        run()
    elif len(sys.argv) == 2 and sys.argv[1] in cross.PATHS:
        probe(sys.argv[1])
    else:
        raise SystemExit("Expected --placement or --rps")
