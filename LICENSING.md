# AXIS licensing

Copyright 2026 NERV Systems Lab

## Choosing a license

This edition follows the licensing decision made after revision
`51c15d18f4438ce2e30211a83c310b340f58c8f2`. Read each file's SPDX
identifier or its metadata in `REUSE.toml`. For files marked
`GPL-2.0-only OR Apache-2.0`, choose either [GNU GPL version 2 only](LICENSES/GPL-2.0-only.txt)
or [Apache License 2.0](LICENSES/Apache-2.0.txt).

| Directory or file | License | When the terms apply | Combining components |
| --- | --- | --- | --- |
| `core/src/`, `core/include/`, `core/tools/`, `core/tests/`, `core/Makefile` | GPL-2.0-only OR Apache-2.0 | Building, modifying or sharing the engine, headers and general tests | Choose the GPLv2 option for a GPLv2 module or Apache 2.0 for an Apache build. |
| `platform/kernel/`, `platform/linux/kmod/axis_uapi.h`, `platform/linux/kmod/kctl/` | GPL-2.0-only OR Apache-2.0 | Using shared driver code, the userspace interface or control tool | Choose the option compatible with the recipient component. |
| `platform/linux/kmod/` Linux driver, compatibility headers, build files and `test/`, plus `lab/kmod/` | GPL-2.0-only | Distributing Linux-only kernel code, dedicated builds or tests, excluding the shared files above | Use the GPLv2 option for shared inputs. The binary restriction below still applies. |
| `platform/macos/`, `platform/windows/`, `platform/openwrt/`, `packages/axiscore/` | GPL-2.0-only OR Apache-2.0 | Using host adapters, userspace integration or the C SDK | An Apache build may combine the Apache options. Keep the separate upstream notices. |
| Root files, `.github/`, `formal/`, other AXIS-owned `lab/`, `docs/` and platform files | GPL-2.0-only OR Apache-2.0 | Using general project tools, examples, records or tests | Choose per file. Historical grants and third-party terms take priority for their own material. |
| `docs/kb/decisions/D021-licensing.md`, `docs/kb/experiments/E058-license-packaging.md` and the preceding AGPL edition | AGPL-3.0-only | Reusing these historical records or code under that grant | Observe the AGPL terms for covered work. Section 13 applies to remote interaction with a modified network program. |
| `third_party/`, upstream material in `core/arch/` and `lab/dpbench/ossl-asm/` | Upstream terms per file | Using or distributing those components | Check compatibility separately. No AXIS license choice changes upstream rights. |

AXIS has no standalone server component. Distributing a GPLv2-covered
work can trigger source obligations even without a network service.
When combining files, meet all applicable terms for the resulting work.
Keep the applicable copyright, license and attribution notices.

## Commercial use

Commercial use, modification and distribution are permitted under the
applicable licenses. Under Apache 2.0 this includes commercial and
proprietary products, subject to its conditions. Selling GPL-covered
software is also allowed. Distributing a covered binary entails the
applicable source obligations.

If closed-source integration requires permissions beyond the restrictions
of GPLv2 or AGPLv3, [contact the project maintainers through AXIS
Issues](https://github.com/Zichao-xu/AXIS/issues) to obtain a commercial
license for AXIS-owned material. The Apache 2.0 option remains available
for eligible files without a separate commercial agreement.

## Linux distribution restriction

Do not distribute the current Linux binary module. It links third-party
Apache-2.0 assembly with GPL-only kernel symbols. The AXIS license choices
cannot resolve the incompatibility of Apache-2.0 with GPL-2.0-only.
The module's GPL metadata does not change any upstream terms.

## Earlier grants

All earlier grants remain available for the material they cover. Preserve
the [MIT notice](LICENSE-MIT) and [historical GPLv2 text](LICENSE-GPL-2.0)
for applicable earlier material. The nine former `MIT OR GPL-2.0` headers
in `platform/kernel/` and `platform/linux/kmod/` and two former
`Dual MIT/GPL` module declarations remain in the historical sources.

The preceding [GNU AGPL version 3 only](LICENSES/AGPL-3.0-only.txt)
edition retains that grant for its recipients, including section 13 for
modified versions supporting remote network interaction. Its decision
and evidence records retain their original license. These historical
grants do not extend automatically to new work.

## Other authors

Preserve upstream licenses and notices with applicable copies. The
OpenSSL and BoringSSL assembly in `core/arch/` and the OpenSSL material in
`lab/dpbench/ossl-asm/` retain their upstream terms. The headers and
licenses of mlkem-native and mldsa-native control their respective files,
including the CC-BY-4.0 documentation. The lab copy of libaegis retains
Frank Denis's MIT license. The Windows build includes a separate Wintun
license. SDK and macOS driver archives carry applicable upstream notices
in `notices/`.
