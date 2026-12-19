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
