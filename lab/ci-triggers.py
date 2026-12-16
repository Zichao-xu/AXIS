"""Offline CI routing checks. Run with Python 3 and PyYAML after editing workflow filters."""
from fnmatch import fnmatchcase
from pathlib import Path
import yaml

root = Path(__file__).resolve().parents[1] / ".github/workflows"
workflows = {p.stem: yaml.load(p.read_text(), Loader=yaml.BaseLoader) for p in root.glob("*.yml")}


def selected(trigger, path, tag=False):
    if tag:
        return any(fnmatchcase(path, pattern) for pattern in trigger.get("tags", ["*"] if "branches" not in trigger else []))
    if "tags" in trigger and "branches" not in trigger:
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
    "packages/feeds/setup.sh": {"feeds"},
    "packages/scripts/feeds.py": {"feeds"},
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
    actual = {name for name, job in workflows.items() if selected(job["on"]["push"], change, change == "v7")}
    if expected != actual:
        raise SystemExit(f"{change} expected {sorted(expected)}, got {sorted(actual)}")
release = workflows["release"]
if release["jobs"]["feeds"]["needs"] != "publish" or "workflow_call" not in workflows["feeds"]["on"]:
    raise SystemExit("Feeds must run after release publication")
for name in ("windows-driver", "macos-kext", "feeds"):
    if release["jobs"][name]["uses"] != f"./.github/workflows/{name}.yml":
        raise SystemExit(f"Release no longer builds {name}")
print(f"{len(cases)} routing checks passed across {len(workflows)} workflows")
