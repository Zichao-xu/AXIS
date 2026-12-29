# E058 — License checks and SDK notices

For [D021](../decisions/D021-licensing.md), compare the first-party file
headers with the transition point. Thirteen Windows and macOS headers
changed. Nine existing dual-license headers remain intact. Linux module
metadata and the binary distribution restriction remain in force.

`make check` checks the license texts, current notices and driver headers.
The SDK packer compares the staged files to their sources and rejects stale
notices. These checks establish file identity, not legal compliance of a
particular release. AXIS publishes source.
