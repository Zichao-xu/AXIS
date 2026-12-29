# Engine boundary checks

At [61cbaf6](https://github.com/Zichao-xu/AXIS/tree/61cbaf6), nine network test files used the product's offline import command. Xtrim also copied installer scripts and the profile template from the engine.
The [lab](https://github.com/Zichao-xu/AXIS/tree/61cbaf6/lab) and its [comparison dependency](https://github.com/Zichao-xu/AXIS/tree/61cbaf6/third_party/libaegis) had no production consumers. Use that revision for historical experiments.

Run `make test` for controller input, test isolation, protocol vectors, path and device checks.
The disposable network tests now use `core/build/fixture` with fresh node seeds and independent pair secrets. Only the fixture reads these files. Live peer tests still use `core/build/axis`.
Check signed file enrollment and packaging in Xtrim. The wire and driver interface remain unchanged.
