#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
"""Keep the agent-facing documents current: run from the repository root."""
from hashlib import sha256
from pathlib import Path
import os, re, subprocess, sys

HANDOFF_MAX = 80
errors = []

files = subprocess.run(["git", "ls-files", "*.md"], capture_output=True, text=True, check=True).stdout.split()
files = [f for f in files if not f.startswith("third_party/") and os.path.exists(f)]

# D022. Check the official texts, historical grants and module boundaries.
for name, digest in {
    "LICENSE-MIT": "3155a6e4a0ed3a71b40362e4691afae5d01675d69de4ff9d9bd9cafe81cbd756",
    "LICENSE-GPL-2.0": "8177f97513213526df2cf6184d8ff986c675afb514d4e68a404010521b880643",
    "LICENSES/AGPL-3.0-only.txt": "0d96a4ff68ad6d4b6f1f30f713b18d5184912ba8dd389f86aa7710db079abcb0",
    "LICENSES/GPL-2.0-only.txt": "edaef632cbb643e4e7a221717a6c441a4c1a7c918e6e4d56debc3d8739b233f6",
    "LICENSES/Apache-2.0.txt": "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30",
}.items():
    if sha256(Path(name).read_bytes().replace(b"\r\n", b"\n")).hexdigest() != digest:
        errors.append(f"{name}: license text changed")
dual = "GPL-2.0-only OR Apache-2.0"
for name in ("LICENSE", "README.md", "LICENSING.md", "packages/axiscore/README.md", "AGENTS.md", "docs/HANDOFF.md"):
    if dual not in Path(name).read_text(encoding="utf-8"):
        errors.append(f"{name}: missing the current license identifier")
for name in subprocess.check_output(["git", "ls-files", "platform", "core", "lab/kmod"], text=True).splitlines():
    p = Path(name)
    if name.startswith("core/arch/") or (p.suffix not in (".c", ".h", ".S", ".sh", ".ps1", ".inf", ".init", ".py") and p.name not in ("Kbuild", "Makefile")):
        continue
    private = name.startswith("lab/kmod/") or (name.startswith("platform/linux/kmod/") and
              not name.startswith("platform/linux/kmod/kctl/") and p.name != "axis_uapi.h")
    expected = "GPL-2.0-only" if private else dual
    lines = p.read_text().splitlines()
    header = lines[int(lines[0].startswith("#!")):][:2]
    if len(header) < 2 or not header[0].rstrip(" */").endswith("2026 NERV Systems Lab") or not header[1].rstrip(" */").endswith("SPDX-License-" + "Identifier: " + expected):
        errors.append(f"{name}: incorrect copyright or license for this layer")
    if p.name in ("main.c", "cbench.c") and private and 'MODULE_LICENSE("GPL");' not in lines:
        errors.append(f"{name}: unexpected Linux module declaration")

# Relative links must resolve.
link = re.compile(r"\]\(([^)\s]+)\)")
for f in files:
    for n, line in enumerate(open(f, encoding="utf-8"), 1):
        for target in link.findall(line):
            if re.match(r"[a-z]+:", target) or target.startswith("#"):
                continue
            path = os.path.normpath(os.path.join(os.path.dirname(f), target.split("#")[0]))
            if not os.path.exists(path):
                errors.append(f"{f}:{n}: broken link {target}")

# The handoff states the present, not a log.
handoff = open("docs/HANDOFF.md", encoding="utf-8").read().splitlines()
if len(handoff) > HANDOFF_MAX:
    errors.append(f"docs/HANDOFF.md: {len(handoff)} lines, limit {HANDOFF_MAX}; rewrite it to the current state")

# The entry points must name a current specification, not a historical one.
for f in ["AGENTS.md", "README.md", "docs/PRINCIPLES.md", "docs/REVIEW.md"]:
    for target in set(re.findall(r"(?:docs/)?spec/(axis-[\w-]+\.md)", open(f, encoding="utf-8").read())):
        head = open(os.path.join("docs/spec", target), encoding="utf-8").read(600)
        if "Historical" in head:
            errors.append(f"{f}: points to historical specification {target}")

# Every decision and experiment is in its index, every number leads there, every decision has a status.
index = {}
for kind, folder in [("D", "docs/kb/decisions"), ("E", "docs/kb/experiments")]:
    index[kind] = open(f"{folder}/README.md", encoding="utf-8").read()
    for f in files:
        name = os.path.basename(f)
        if os.path.dirname(f) != folder or name == "README.md":
            continue
        if f"]({name})" not in index[kind]:
            errors.append(f"{folder}/README.md: {name} is not listed")
        if kind == "D" and not re.search(r"^(- )?(Status: |状态：)", "".join(open(f, encoding="utf-8").readlines()[:8]), re.MULTILINE):
            errors.append(f"{f}: no status in the first lines")
for f in files:
    for n, line in enumerate(open(f, encoding="utf-8"), 1):
        for number in re.findall(r"\b[DE]0\d\d\b", line):
            if number not in index[number[0]]:
                errors.append(f"{f}:{n}: {number} is not in the index")

# The specification's message table and version match the code.
spec = open("docs/spec/axis-e047.md", encoding="utf-8").read()
code = open("core/include/axis/handshake.h").read() + open("core/include/axis/dataplane.h").read()
const = lambda name: int(re.search(rf"#define {name} (\d+)", code).group(1))
for name, macro in [("HELLO", "AXIS_HS1_LEN"), ("RESP", "AXIS_HS2_LEN"), ("COOKIE", "AXIS_COOKIE_LEN"),
                    ("CONF", "AXIS_HS3_LEN"), ("RESET", "AXIS_RESET_LEN")]:
    row = re.search(rf"^\| \d \| {name} \| (\d+) \|", spec, re.MULTILINE)
    if not row or int(row.group(1)) != const(macro):
        errors.append(f"docs/spec/axis-e047.md: {name} length differs from {macro}")
if f"Wire {const('AXIS_PROTOCOL_VERSION')}," not in spec:
    errors.append("docs/spec/axis-e047.md: wire version differs from AXIS_PROTOCOL_VERSION")

for e in errors:
    print(e, file=sys.stderr)
sys.exit(1 if errors else 0)
