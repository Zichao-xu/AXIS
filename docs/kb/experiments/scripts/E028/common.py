import sys
from pathlib import Path

sys.path.insert(0, str(Path("platform/linux/kmod/test").resolve()))
import cross
import load

__all__ = ["counts", "cross", "drops", "load", "setmode"]

if not __debug__:
    raise SystemExit("Run without -O")

params = Path("/sys/module/axis/parameters")


def counts():
    v = list(map(int, (params / "samples").read_text().split(",")))
    return [sum(v[i::16]) for i in range(8)]


def setmode(m):
    (params / "mode").write_text(str(m))
    assert int((params / "mode").read_text()) == m


def drops():
    return [
        int(Path("/sys/class/net/axis0/statistics/" + k).read_text())
        for k in ("tx_dropped", "tx_errors", "rx_dropped", "rx_errors")
    ]
