import itertools
import json
import os
import subprocess as sp
import sys
import tempfile
import time
from contextlib import ExitStack

from common import counts, drops, load, setmode

os.sched_setaffinity(0, {0})
server = load.peer("taskset", "-c", "1", sys.executable, load.__file__, "--echo")
try:
    assert server.stdout.readline().strip() == "ready"
    for r, order in enumerate(itertools.permutations(range(3))):
        for case in (3, 4):
            for mode in order:
                setmode(mode)
                row = {"case": case, "mode": mode, "pair": r}
                with ExitStack() as stack:
                    if case == 4:
                        port = str(25000 + r * 4 + mode)
                        rx = stack.enter_context(tempfile.TemporaryFile())
                        sink = load.peer(
                            "taskset", "-c", "1", "iperf3", "-s", "-1", "-p", port, "-J", output=rx
                        )
                        stack.callback(load.finish, sink)
                        time.sleep(0.15)
                        client = sp.Popen(
                            [
                                "iperf3",
                                "-c",
                                load.DST,
                                "-p",
                                port,
                                "-u",
                                "-l",
                                "64",
                                "-b",
                                "102400000",
                                "--pacing-timer",
                                "100",
                                "-t",
                                "3",
                            ],
                            stdout=sp.DEVNULL,
                        )
                        stack.callback(load.finish, client)
                        time.sleep(0.5)
                    d = drops()
                    before = counts()
                    row.update(load.probe(2, 64))
                    row["groups" if "--placement" in sys.argv else "gso"] = counts()[0] - before[0]
                    row.update(
                        zip(
                            ["txdrop", "txerr", "rxdrop", "rxerr"],
                            [b - a for a, b in zip(d, drops())],
                        )
                    )
                    if case == 4:
                        assert client.wait(timeout=5) == sink.wait(timeout=5) == 0
                        rx.seek(0)
                        end = json.load(rx)["end"]["sum"]
                        row.update(
                            udp_loss=end["lost_packets"],
                            udp_total=end["packets"],
                        )
                    print(json.dumps(row), flush=True)
finally:
    setmode(0)
    load.finish(server)
