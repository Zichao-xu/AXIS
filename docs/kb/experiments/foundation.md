# Engine boundary checks

At [61cbaf6](https://github.com/Zichao-xu/AXIS/tree/61cbaf6), nine network test files used the product's offline import command. Xtrim also copied installer scripts and the profile template from the engine.
The [lab](https://github.com/Zichao-xu/AXIS/tree/61cbaf6/lab) and its [comparison dependency](https://github.com/Zichao-xu/AXIS/tree/61cbaf6/third_party/libaegis) had no production consumers. Use that revision for historical experiments.

Run `make test` for controller input, test isolation, protocol vectors, path and device checks.
The disposable network tests now use `core/build/fixture` with fresh node seeds and independent pair secrets. Only the fixture reads these files. Live peer tests still use `core/build/axis`.
Check signed file enrollment and packaging in Xtrim. The wire and driver interface remain unchanged.

## Local verification

The D014 base fell from 10,199 to 9,605 physical lines. The protocol stayed at 1,702.
On Apple silicon two reference engines used temporary utun interfaces and loopback UDP.
One inner datagram reached the receiving tunnel before removal and one after re-adding
the peers. The intervening send recorded one missing route. Both engines exited with
their controllers. This checks userspace only.

The engine built for macOS, Linux musl and Windows on arm64 and x86-64.
The macOS kernel extension linked without loading it. Other hosts, driver traffic
and downstream adoption are pending.
