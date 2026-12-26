"""Offline CI routing checks. Run with Python 3 and PyYAML after editing workflow filters."""
from fnmatch import fnmatchcase
from pathlib import Path
import yaml

root = Path(__file__).resolve().parents[1] / ".github/workflows"
workflows = {p.stem: yaml.load(p.read_text(), Loader=yaml.BaseLoader) for p in root.glob("*.yml") if p.stem != "checks"} # checks runs on everything


def selected(trigger, path, tag=False, branch="feature"):
    if trigger is None:
        return False
    trigger = trigger or {} # no filter: every branch and path
    if tag:
        return any(fnmatchcase(path, pattern) for pattern in trigger.get("tags", ["*"] if "branches" not in trigger else []))
    if "tags" in trigger and "branches" not in trigger:
        return False
    if "branches" in trigger:
        match = False
        for pattern in trigger["branches"]:
            if fnmatchcase(branch, pattern.lstrip("!")):
                match = not pattern.startswith("!")
        if not match:
            return False
    if any(fnmatchcase(path, pattern) for pattern in trigger.get("paths-ignore", [])):
        return False
    result = "paths" not in trigger
    for pattern in trigger.get("paths", []):
        # Representative cases for our prefix globs and ordered exclusions.
        if fnmatchcase(path, pattern.lstrip("!")):
            result = not pattern.startswith("!")
    return result


drivers = {"windows-driver", "linux-kmod", "macos-kext"}
cases = {
    "README.md": set(),
    "core/tools/axis.c": {"engine", "linux-kmod"}, # the driver tests run the engine
    "core/src/handshake.c": {"engine", "x86-tiers"},
    "core/src/dataplane.c": drivers | {"engine", "x86-tiers"},
    "platform/kernel/kcore.c": drivers | {"engine"},
    "platform/windows/kmod/data.c": {"engine", "windows-driver"},
    "v7": set(workflows) - {"gate"},
}
for branch in ("feature", "main"):
    for change, expected in cases.items():
        actual = {name for name, job in workflows.items()
                  if selected(job["on"].get("push"), change, change == "v7", branch)}
        assert actual == expected, (branch, change, actual, expected)
for path in root.glob("*.yml"):
    for token in ("gh release", "contents: write", "actions/upload-artifact"):
        assert token not in path.read_text(), (path, token)
print(f"{2*len(cases)} routing checks passed across {len(workflows)} workflows")
