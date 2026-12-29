# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
"""No silent way out of the kernel path (D016).

conf.h's leave_kernel is the only code that turns an automatic choice into
userspace, and every reason comes from conf.h's user_reason_name list.
"""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parents[2]
conf = root / "core/tools/conf.h"
names = re.search(r"user_reason_name\[USER_NREASONS\] = \{(.*?)\};", conf.read_text(), re.S)
reasons = set(re.findall(r'"([a-z0-9-]+)"', names.group(1))) if names else set()
errors = []

# 1. Only leave_kernel assigns PATH_USER. Comparisons and the DataPath parser stay allowed.
assign = re.compile(r'(?<![=!<>])=\s*PATH_USER\b|\?\s*PATH_USER\b|\bPATH_USER\s*:')
allowed = {  # (file, line): the DataPath parser and leave_kernel itself
    ("core/tools/conf.h", 'return !strcasecmp(s, "userspace") ? PATH_USER : -1;'),
    ("core/tools/conf.h", "if (cf->kernel == PATH_AUTO) cf->kernel = PATH_USER, cf->why = why;"),
}
for d in ("core", "platform"):
    for f in sorted((root / d).rglob("*")):
        if f.suffix not in (".c", ".h", ".m") or "build" in f.parts:
            continue
        for n, line in enumerate(f.read_text(errors="replace").splitlines(), 1):
            code = re.sub(r"//.*|/\*.*?\*/", "", line)
            if assign.search(code) and (str(f.relative_to(root)), line.strip()) not in allowed:
                errors.append(f"{f.relative_to(root)}:{n}: sets PATH_USER outside leave_kernel")

if not reasons or "configured" not in reasons:
    errors.append("core/tools/conf.h: user_reason_name not found")

for e in errors:
    print(e, file=sys.stderr)
if errors:
    sys.exit(1)
print(f"datapath: ok ({len(reasons)} reasons)")
