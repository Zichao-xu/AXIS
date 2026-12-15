#!/usr/bin/env python3
"""Separate the background traffic path from the latency probe path."""
import itertools
import json
import subprocess as sp
import sys
import time
from contextlib import ExitStack
from pathlib import Path

import load

PATHS = {"direct": 79, "wg": 78, "axis": 77}
SCRIPT = str(Path(__file__).resolve())


def child(mode, path):
    subnet = PATHS[path]
    load.SRC = f"10.{subnet}.0.1"
    load.DST = f"10.{subnet}.0.2"
    if mode == "echo":
        load.echo()
    elif mode == "probe":
        print(json.dumps(load.probe(3, 64)))


def cpu():
    with open("/proc/stat") as f:
        ticks = list(map(int, f.readline().split()[1:9]))
    return sum(ticks), ticks[3] + ticks[4]


def sample(index, path, order, target):
    with ExitStack() as cleanup:
        if path != "idle":
            dst = f"10.{PATHS[path]}.0.2"
            port = 31000 + index * 8
            sink = load.peer("taskset", "-c", "1", "iperf3", "-s", "-1",
                             "-B", dst, "-p", str(port), output=sp.DEVNULL)
            cleanup.callback(load.finish, sink)
            time.sleep(.2)
            cmd = ["iperf3", "-J", "-B", f"10.{PATHS[path]}.0.1", "-c", dst, "-p", str(port), "--cport", str(port+1000),
                   "-t", "5", "-P", "4", "-b", str(target*1_000_000//4)]
            client = sp.Popen(cmd, stdout=sp.PIPE, text=True)
            cleanup.callback(load.finish, client)
            time.sleep(.8)
        processes = {}
        start, idle = cpu()
        for name in order:
            p = sp.Popen([sys.executable, SCRIPT, "probe", name], stdout=sp.PIPE, text=True)
            cleanup.callback(load.finish, p)
            processes[name] = p
        results = {name: json.loads(p.communicate(timeout=7)[0]) for name, p in processes.items()}
        end, left = cpu()
        rate = 0
        if path != "idle":
            report = json.loads(client.communicate(timeout=7)[0])
            if "error" in report:
                raise RuntimeError(report["error"])
            if client.returncode or sink.wait(timeout=5):
                raise RuntimeError("TCP load generator failed")
            rate = report["end"]["sum_received"]["bits_per_second"]/1e9
            if rate <= 0:
                raise RuntimeError("No background throughput")
        print(json.dumps(dict(round=index, background=path, mbps=target if rate else 0,
                              gbps=rate, busy=1-(left-idle)/(end-start), probes=results)), flush=True)


def run(target):
    with ExitStack() as cleanup:
        for path in PATHS:
            echo = load.peer(sys.executable, SCRIPT, "echo", path)
            cleanup.callback(load.finish, echo)
            if echo.stdout.readline().strip() != "ready":
                raise RuntimeError("Missing echo server")
        for index, order in enumerate(itertools.permutations(PATHS)):
            if index in (0, 3):
                sample(index, "idle", order, target)
            for path in order:
                sample(index, path, order, target)


if __name__ == "__main__":
    if len(sys.argv) == 3:
        child(*sys.argv[1:])
    else:
        target = int(sys.argv[1])
        if target <= 0:
            raise SystemExit("Expected a positive aggregate TCP rate in Mbps")
        run(target)
