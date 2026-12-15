#!/usr/bin/env python3
"""Measure UDP response under load and TCP fairness inside the kmode-netns test pair."""
import argparse
import json
import math
import select
import socket
import subprocess as sp
import sys
import time
from pathlib import Path

DST = "10.77.0.2"
PORT = 30001
CLOCK = time.monotonic_ns


def echo():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind((DST, PORT))
        print("ready", flush=True)
        while True:
            data, addr = sock.recvfrom(64)
            sock.sendto(data, addr)


def probe(seconds):
    # One independent 64-byte UDP echo every 2 ms. Never catch up in bursts.
    # Report missed send slots separately from packets lost after sending.
    slots = seconds * 500
    sent = 0
    samples = {}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("10.77.0.1", PORT))
        sock.connect((DST, PORT))
        start = due = CLOCK()
        stop = start + seconds * 10**9
        while True:
            now = CLOCK()
            if now >= stop + 200_000_000:
                break
            if due <= now < stop:
                sock.send(now.to_bytes(8, "big") + bytes(56))
                sent += 1
                due = start + ((now - start) // 2_000_000 + 1) * 2_000_000
            deadline = due if now < stop and due < stop else stop + 200_000_000
            if select.select([sock], [], [], max(0, deadline - CLOCK()) / 1e9)[0]:
                stamp = int.from_bytes(sock.recv(64)[:8], "big")
                samples.setdefault(stamp, (CLOCK() - stamp) / 1e6)
    times = sorted(samples.values())
    if not times:
        raise RuntimeError("No UDP echo replies")
    return dict(sent=sent, missed=slots-sent, lost=sent-len(times),
                **{f"p{q}_ms": times[math.ceil(len(times)*q/100)-1] for q in (50, 99)})


def peer(*cmd, output=sp.PIPE):
    return sp.Popen(["ip", "netns", "exec", "kmb", *cmd], stdout=output, text=True)


def finish(process):
    if process.poll() is None:
        process.terminate()
    process.wait(timeout=5)


def run(args):
    server = peer(sys.executable, str(Path(__file__).resolve()), "--echo")
    try:
        if server.stdout.readline().strip() != "ready":
            raise RuntimeError("Echo server failed")
        print(json.dumps(dict(case="idle", **probe(args.seconds))), flush=True)
        for i, case in enumerate(("tcp1", "tcp4", "udp64", "udp128", "udp256")):
            port = str(args.port + i * 8)
            sink = peer("taskset", "-c", "1", "iperf3", "-s", "-1", "-p", port, output=sp.DEVNULL)
            try:
                time.sleep(.2)
                flags = ["-P", case[-1]] if case.startswith("tcp") else [
                    "-u", "-l", case[3:], "-b", str(int(case[3:])*8*args.pps)]
                cmd = ["iperf3", "-J", "-c", DST, "-p", port, "--cport",
                       str(int(port)+1000), "-t", str(args.seconds+2), *flags]
                with sp.Popen(cmd, stdout=sp.PIPE, text=True) as client:
                    try:
                        time.sleep(.8)
                        rtt = probe(args.seconds)
                        raw = client.communicate(timeout=10)[0]
                    finally:
                        finish(client)
                    if client.returncode:
                        raise RuntimeError(raw)
                end = json.loads(raw)["end"]
                if case.startswith("tcp"):
                    rates = [x["receiver"]["bits_per_second"]/1e9 for x in end["streams"]]
                    stats = dict(gbps=sum(rates), flows=rates, slowest=min(rates),
                                 jain=sum(rates)**2/(len(rates)*sum(x*x for x in rates)),
                                 retrans=end["sum_sent"]["retransmits"])
                else:
                    tx, rx = end["sum_sent"], end["sum_received"]
                    stats = dict(target=args.pps, offered=tx["packets"]/tx["seconds"],
                                 received=rx["bytes"]/int(case[3:])/rx["seconds"],
                                 loss_pct=rx["lost_percent"])
                print(json.dumps(dict(case=case, **stats, **rtt)), flush=True)
            finally:
                finish(sink)
    finally:
        finish(server)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--echo", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--seconds", type=int, default=5)
    parser.add_argument("--port", type=int, default=31000)
    parser.add_argument("--pps", type=int, default=100000)
    args = parser.parse_args()
    if args.seconds < 1 or args.pps < 1 or not 1024 <= args.port <= 64500:
        parser.error("Use positive rates and durations and a base port in 1024..64500")
    if args.echo:
        echo()
    else:
        run(args)
