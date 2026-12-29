# AXIS licensing

Copyright (c) 2026 AXIS contributors

## Current edition

AXIS offers this edition of its own software under the GNU Affero General
Public License, version 3 only (`AGPL-3.0-only`). The [full license](LICENSE)
governs. This covers new AXIS contributions from the change following
`bcb28640e297e0b1e78bba765e2972c855929bbc`, subject to the exceptions below.

Commercial use and sale are allowed. When conveying covered work, preserve
notices, identify modifications and follow the license, including section 6
for Corresponding Source when conveying object code. If you modify the
Program and your version supports remote interaction over a computer
network, section 13 requires your version to prominently offer all users
interacting with it remotely the opportunity to receive its Corresponding
Source, free of charge, over a network. Provide the source matching that
version, including required build and installation scripts.

## Existing grants

Earlier releases, commits and contributions retain their original terms.
The [historical MIT notice](LICENSE-MIT) travels with the previously
MIT-licensed material incorporated here. New work does not acquire an MIT
license by inclusion in the same tree.

The nine existing `MIT OR GPL-2.0` notices in `platform/kernel/` and
`platform/linux/kmod/` continue to apply to the material previously released
under those terms. The Linux module metadata describes that existing code.
Preserve both choices for that material.

## Linux kernel sources

The [historical GPL version 2 option](LICENSE-GPL-2.0) remains available
for the previously dual-licensed files above. It does not automatically
extend to new contributions or third-party assembly. This change does
not authorize distributing a Linux binary module that combines Apache-2.0
assembly and GPL-only kernel symbols. See the [Linux build notes](platform/linux/kmod/README.md).

## Other authors

Third-party code, assembly and notices retain their respective licenses,
including material under `third_party/`, `core/arch/` and `lab/`. Keep the
applicable upstream notices and licenses with redistributed copies.
