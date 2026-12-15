# Explicit luma AC color admission gate

Historical result: **pass** for the original luma-only AC experiment.
At that point the default was `off` and UV used DC. The current
[RD gate](../development.md#quality-gate) exercises chroma AC as well.

`tools/ac8x8_color_gate.py` is the deterministic admission scaffold for
explicit production luma 8x8 AC in I400, I420, and I444. It builds 12 focused
cases from four luma classes (odd detail, even texture, an edge, and a
multisuperblock crop from the SHA-256-locked prepared corpus), both neutral and
non-neutral chroma, and qindex 60/100/180 contexts.

The original gate checked:

- successful explicit CLI and caller-workspace API reachability in all formats;
- exact local/API, pinned AVM, and project reconstruction;
- deterministic rerun hashes and default == explicit-search-off hashes;
- strict luma SSE wins over search-off on the targeted subset;
- unchanged U/V reconstruction when only luma search changes;
- at most 8,192 OBU bytes, 5 seconds per encode, 1 MiB workspace, and 32 MiB
  disposable gate workspace; and
- passing invalid-option, undersized-capacity, result atomicity, and CLI atomic
  output paths.

Default-on equal-rate admission is deliberately not required. Size is still
reported without hiding the cost.

Production result: all 12 cases are reachable and deterministic with exact
local, pinned AVM, and project reconstruction. U/V are byte-identical to the
DC path. Eleven cases improve luma SSE; the prepared multisuperblock I400 case
retains its valid baseline. Bounded streams total 1,686 bytes versus 777
search-off bytes (+909). Maximum workspace is 98,864 bytes, median runtime is
about 22 ms, and worst runtime is about 164 ms. No blockers remain.

To inspect the original gate and test its frozen report without rewriting it:

```sh
make -C experimental/encoder \
  build/av2-encoder-experiment build/ac8x8-test \
  build/ac8x8-color-gate-driver
python3 experimental/encoder/tools/ac8x8_color_gate.py --help
python3 -m unittest experimental/encoder/tests/test_quality_reports.py
```

Frozen evidence is `metrics/ac8x8-color-gate.json`; the runner always removes
its disposable workspace.
