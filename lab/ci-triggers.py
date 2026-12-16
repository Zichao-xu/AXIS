"""Offline CI routing checks. Run with Python 3 and PyYAML after editing workflow filters."""
from fnmatch import fnmatchcase
from pathlib import Path
import yaml
import runpy

root = Path(__file__).resolve().parents[1] / ".github/workflows"
workflows = {p.stem: yaml.load(p.read_text(), Loader=yaml.BaseLoader) for p in root.glob("*.yml")}


def selected(trigger, path, tag=False, branch="feature"):
    if trigger is None:
        return False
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


clients = {"axis-cli", "macos-terminal"}
drivers = {"windows-driver", "linux-kmod", "macos-kext"}
cases = {
    "README.md": set(),
    "app/README.md": set(),
    "mesh/native/README.md": set(),
    ".github/release-notes.md": set(),
    "packages/README.md": set(),
    "packages/feeds/setup.sh": set(),
    "packages/scripts/feeds.py": set(),
    "packages/scripts/build.py": {"packages"},
    "app/main.go": clients,
    "mesh/native/lan.c": {"axis-cli"},
    "core/tools/axis-tun.c": clients,
    "core/src/handshake.c": clients | {"x86-tiers"},
    "core/src/dataplane.c": clients | drivers | {"x86-tiers"},
    "platform/kernel/kcore.c": clients | drivers,
    "platform/windows/kmod/data.c": {"windows-driver"},
    "v7": {"release", "linux-kmod", "x86-tiers"},
}
for change, expected in cases.items():
    actual = {name for name, job in workflows.items() if selected(job["on"].get("push"), change, change == "v7")}
    if expected != actual:
        raise SystemExit(f"{change} expected {sorted(expected)}, got {sorted(actual)}")
main = {".github/workflows/release.yml": set(), "README.md": set(), "docs/HANDOFF.md": set(), "app/main.go": {"release"},
        "packages/scripts/build.py": {"release"}, "packages/feeds/setup.sh": {"release"},
        "platform/kernel/kcore.c": {"release", "linux-kmod"}}
for path, expected in main.items():
    actual = {n for n, job in workflows.items() if selected(job["on"].get("push"), path, branch="main")}
    assert actual == expected, (path, actual)
choose = runpy.run_path(str(root.parent / "preview.py"))["choose"]
tags = ["abc v6", "def v5", "old v0.1.3", "other v99-rc1"]
assert choose(tags, "next") == "v7"
assert choose(tags, "abc") == "v6"
assert choose(tags + ["ghi v10.2.1"], "next") == "v11"
release = workflows["release"]
if release["jobs"]["feeds"]["needs"] != "publish" or release["jobs"]["feeds"]["environment"]["name"] != "github-pages":
    raise SystemExit("Feeds must run after release publication")
for name in ("windows-driver", "macos-kext"):
    if release["jobs"][name]["uses"] != f"./.github/workflows/{name}.yml":
        raise SystemExit(f"Release no longer builds {name}")
print(f"{len(cases)+len(main)} routing checks passed across {len(workflows)} workflows")
