"""Run inside kma with the instrumented module. Supply the kmod/test path."""
import json
import os
import subprocess as sp
import sys
import tempfile
import time
from contextlib import ExitStack
from pathlib import Path

sys.path.insert(0, sys.argv[1])
import cross
import load

params = Path("/sys/module/axis/parameters")


def counts():
    values = list(map(int, (params / "samples").read_text().split(",")))
    return sum(values[::16]), sum(values[1::16])


def pair(index, target, echo):
    port = 21000 + 16 * index + (8 if target else 0)
    with ExitStack() as stack:
        rx = stack.enter_context(tempfile.TemporaryFile())
        sink = load.peer("taskset", "-c", "1", "iperf3", "-s", "-1", "-p", str(port), "-J", output=rx)
        stack.callback(load.finish, sink)
        time.sleep(.15)
        cmd = ["taskset", "-c", "0", "iperf3", "-c", load.DST, "-p", str(port),
               "--cport", str(port+1000), "-P", "4", "-t", "7"]
        if target:
            cmd.extend(["-b", str(target * 10**9 // 4)])
        rows = []
        order = (0, 1) if index % 2 == 0 else (1, 0)
        (params / "vector").write_text(str(order[0]))
        client = sp.Popen(cmd, stdout=sp.DEVNULL)
        stack.callback(load.finish, client)
        start = time.monotonic()
        for pos, mode in enumerate(order):
            tick = start + pos * 3
            time.sleep(max(0, tick + .35 - time.monotonic()))
            (params / "vector").write_text(str(mode))
            assert (params / "vector").read_text().strip() == "NY"[mode]
            time.sleep(max(0, tick + 1 - time.monotonic()))
            items, groups = counts()
            total, idle = cross.cpu()
            probe = load.probe(2, 64)
            t, i = cross.cpu()
            x, y = counts()
            assert time.monotonic() < tick + 3.35 and x > items and y > groups
            rows.append(dict(pair=index, target=target, position=pos, vector=mode,
                             busy_pct=100*(1-(i-idle)/(t-total)), items=x-items,
                             groups=y-groups, **probe))
        assert client.wait(timeout=5) == sink.wait(timeout=5) == 0 and echo.poll() is None
        rx.seek(0)
        intervals = json.load(rx)["intervals"]
        for pos, row in enumerate(rows):
            block = intervals[1+3*pos:3+3*pos]
            assert len(block) == 2 and all(.90 < e["sum"]["seconds"] < 1.1 for e in block)
            rates = [sum(z["bytes"] for z in pair)*8e-9/sum(z["seconds"] for z in pair)
                     for pair in zip(*(e["streams"] for e in block))]
            assert len(rates) == 4
            print(json.dumps(dict(**row, gbps=sum(rates), slowest=min(rates))), flush=True)


os.sched_setaffinity(0, {0})
server = load.peer("taskset", "-c", "1", sys.executable, load.__file__, "--echo")
try:
    assert server.stdout.readline().strip() == "ready"
    for i in range(6):
        for target in ((5, 0) if i % 2 == 0 else (0, 5)):
            pair(i, target, server)
finally:
    load.finish(server)
