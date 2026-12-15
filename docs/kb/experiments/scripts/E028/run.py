import itertools
import json
import os
import subprocess as sp
import sys
import tempfile
import time
from contextlib import ExitStack

from common import counts, cross, drops, load, setmode


def one(r, case, order):
    port = 20100 + r * 128 + case * 16
    flows = 1 if case == 0 else 4
    setmode(order[0])
    with ExitStack() as stack:
        rx = stack.enter_context(tempfile.TemporaryFile())
        sink = load.peer(
            "taskset", "-c", "1", "iperf3", "-s", "-1", "-p", str(port), "-J", output=rx
        )
        stack.callback(load.finish, sink)
        time.sleep(0.15)
        cmd = [
            "iperf3",
            "-c",
            load.DST,
            "-p",
            str(port),
            "--cport",
            str(port + 2000),
            "-P",
            str(flows),
            "-t",
            str(3 * len(order) + 1),
        ]
        if case == 2:
            cmd += ["-b", "1250000000"]
        client = sp.Popen(cmd, stdout=sp.DEVNULL)
        stack.callback(load.finish, client)
        start = time.monotonic()
        rows = []
        for pos, mode in enumerate(order):
            tick = start + pos * 3
            time.sleep(max(0, tick + 0.35 - time.monotonic()))
            setmode(mode)
            time.sleep(max(0, tick + 1 - time.monotonic()))
            before = counts()
            d = drops()
            total, idle = cross.cpu()
            result = load.probe(2, 64)
            t, i = cross.cpu()
            after = counts()
            assert time.monotonic() < tick + 3.35 and client.poll() is None
            diffs = [b - a for a, b in zip(before, after)]
            assert diffs[3] > 0
            rows.append(
                dict(
                    pair=r,
                    case=case,
                    position=pos,
                    mode=mode,
                    busy=100 * (1 - (i - idle) / (t - total)),
                    **dict(
                        zip(
                            [
                                "gso",
                                "input_bytes",
                                "pages",
                                "gathered",
                                "retained",
                                "direct",
                                "fallback",
                                "singles",
                            ],
                            diffs,
                        )
                    ),
                    **dict(
                        zip(
                            ["txdrop", "txerr", "rxdrop", "rxerr"],
                            [b - a for a, b in zip(d, drops())],
                        )
                    ),
                    **result,
                )
            )
        assert client.wait(timeout=6) == sink.wait(timeout=6) == 0
        rx.seek(0)
        intervals = json.load(rx)["intervals"]
        for pos, row in enumerate(rows):
            block = intervals[1 + 3 * pos : 3 + 3 * pos]
            assert len(block) == 2 and all(0.90 < x["sum"]["seconds"] < 1.1 for x in block)
            rates = [
                sum(v["bytes"] for v in xs) * 8e-9 / sum(v["seconds"] for v in xs)
                for xs in zip(*(x["streams"] for x in block))
            ]
            assert len(rates) == flows
            print(json.dumps(dict(**row, gbps=sum(rates), slowest=min(rates))), flush=True)


os.sched_setaffinity(0, {0})
server = load.peer("taskset", "-c", "1", sys.executable, load.__file__, "--echo")
try:
    assert server.stdout.readline().strip() == "ready"
    orders = list(itertools.permutations([0, 1, 2]))
    for r in range(6):
        for j in range(3):
            case = (j + r) % 3
            one(r, case, orders[(r + 2 * case) % 6])
finally:
    setmode(0)
    load.finish(server)
