# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
"""Set one commit status, `gate`, from every push and pull request run on a commit.

Path filters skip workflows that a change does not touch, so none of them can be
required on its own. Only a listed good conclusion counts; anything else blocks.
"""
import json
import os
import re
import subprocess
import sys
from pathlib import Path

WORKFLOWS = Path(__file__).with_name("workflows")
GOOD = {"success", "skipped", "neutral"}
BASE = "Documentation and size"  # runs on every push and pull request


def decide(runs):
    latest = {}
    for run in runs:
        if run["event"] in ("push", "pull_request"):
            key = run["name"], run["event"]
            if key not in latest or run["id"] > latest[key]["id"]:
                latest[key] = run
    done = {k: r["conclusion"] for k, r in latest.items() if r["status"] == "completed"}
    bad = sorted({k[0] for k, c in done.items() if c not in GOOD})
    waiting = sorted({k[0] for k in latest if k not in done})
    if bad:
        return "failure", "Not passed: " + ", ".join(bad)
    if waiting or not any(name == BASE for name, _ in latest):
        return "pending", "Waiting for: " + ", ".join(waiting or [BASE])
    return "success", f"All {len(done)} runs passed"


def self_test():
    def run(i, name, status, conclusion=None, event="push"):
        return dict(id=i, name=name, event=event, status=status, conclusion=conclusion)
    ok = run(1, BASE, "completed", "success")
    cases = [
        ([], "pending"),
        ([ok], "success"),
        ([run(2, "a", "completed", "success")], "pending"),
        ([ok, run(2, "a", "queued")], "pending"),
        ([ok, run(2, "a", "completed", "failure"), run(3, "b", "queued")], "failure"),
        ([ok, run(2, "a", "completed", "cancelled")], "failure"),
        ([ok, run(2, "a", "completed", "timed_out")], "failure"),
        ([ok, run(2, "a", "completed", "cancelled"), run(3, "a", "completed", "success")], "success"),
        ([ok, run(2, "a", "completed", "failure"), run(3, "a", "completed", "success", "pull_request")], "failure"),
        ([ok, run(2, "a", "completed", "failure", "workflow_dispatch")], "success"),
    ]
    for runs, expected in cases:
        assert decide(runs)[0] == expected, (runs, expected)
    # Every workflow that checks a branch must wake the gate when it finishes.
    listed = set(json.loads(re.search(r"workflows: (\[.*\])", (WORKFLOWS / "gate.yml").read_text())[1]))
    checks = set()
    for path in WORKFLOWS.glob("*.yml"):
        text = path.read_text()
        name = re.search(r"^name: (.+)$", text, re.M)[1]
        if name != "gate" and re.search(r"^  (push|pull_request):", text, re.M):
            checks.add(name)
    assert listed == checks, f"gate.yml must list {sorted(checks)}"
    print(f"gate: {len(cases)} cases and {len(checks)} workflows agree")


def api(*args):
    return subprocess.check_output(["gh", "api", *args], text=True)


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    else:
        repo, sha = "repos/" + os.environ["GITHUB_REPOSITORY"], os.environ["HEAD_SHA"]
        lines = api("--paginate", f"{repo}/actions/runs?head_sha={sha}&per_page=100",
                    "--jq", ".workflow_runs[] | {id, name, event, status, conclusion}")
        state, text = decide([json.loads(line) for line in lines.splitlines()])
        print(sha, state, text)
        if sys.argv[1:] != ["--dry-run"]:
            api(f"{repo}/statuses/{sha}", "-f", "context=gate", "-f", "state=" + state, "-f", "description=" + text[:140])
