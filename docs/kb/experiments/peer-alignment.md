# E047 peer storage alignment

Each peer embeds key slots with cache-line-aligned lanes. Ordinary calloc
does not guarantee that alignment. Keep the index and peers in one zeroed
allocation, align the array after the index and free only the base pointer.
The size checks reject overflow before allocation. The wire encoding helpers
now have one implementation for handshake, data and device processing.

The device test keeps 16 allocations live with capacities zero, one and two.
Two Linux ARM64 VMs on c2566af had 16 and 10 misaligned allocations respectively.
On the second VM the fix passed all 16 checks, both oversized requests were
rejected, and the core suite including the E047 vectors passed. Namespace
traffic passed between kernel and userspace peers (15/15 pings) and two
kernel peers (5/5). These are virtual links.

macOS ARM64 passed make test and the device test under AddressSanitizer and
UndefinedBehaviorSanitizer. The musl ARM64 core and handshake tests ran in
the VM. Windows x64 and ARM64, Linux x64 tunnel and iOS ARM64 flow were
compile checks only. No physical router or phone was tested.

## Port to the current code (2026-12-23)

With the new test, the previous allocation left 11 of 16 peer arrays
misaligned in a static musl build on Linux x86-64. It passed on macOS
ARM64, where the allocator happens to align these sizes. The ported code
passed on both, and under AddressSanitizer and UndefinedBehaviorSanitizer
on macOS. On a Linux ARM64 guest with the rebuilt driver, pings passed
between two kernel peers (5/5) and between kernel and userspace peers (5/5).
