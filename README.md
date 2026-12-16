# AV2-HEIF experiment

This repository explores storing and decoding AV2 still images in HEIF files.
The file format is project-defined and experimental; it is not a standardized
successor to AVIF.

The decoder core is CC0, freestanding C11, allocation-free, and libc-free. It
uses caller-provided workspace and output buffers. Pinned AVM tools generate
reference files and verify decoded pixels, but are not production dependencies.

The project uses the CC0-licensed
[newos](https://github.com/MathiasSchindler/newos) project as a source
substrate for suitable freestanding support code. Needed code is copied and
adapted into this repository rather than adding newos as a build or runtime
dependency. Imported source revisions, paths, and adaptations are recorded in
[provenance/cc0-sources.md](provenance/cc0-sources.md).

> [!WARNING]
> This is research software and has not received a production security review.
> Do not use it in production to process untrusted files. See
> [SECURITY.md](SECURITY.md).

## Decoder contract

The public decoder accepts this project's canonical single-image HEIF layout
and produces tightly packed planar output in five formats:

| Output | Contract |
| --- | --- |
| I400 | 8-bit full-resolution Y |
| I420 | 8-bit Y with half-resolution U and V in both directions |
| I444 | 8-bit full-resolution Y, U, and V |
| `yuv420p10le` | Profile-0 10-bit 4:2:0 in little-endian 16-bit storage |
| `yuv444p10le` | Profile-4 10-bit 4:4:4 in little-endian 16-bit storage |

The caller can query exact output and workspace sizes before decoding and owns
every buffer. `Av2hHeifImage.pixel_format` describes sample depth, storage,
byte order, and plane order; plane offsets, row strides, capacities, and public
buffer sizes are byte counts.

The decoder advertises the bounded `spatial-still-8bit` profile: one 8-bit
I400, I420, or I444 closed-loop key picture, including admitted spatial tiles,
lossless/lossy quantization, segmentation and QMs, TCQ/parity hiding,
FSC/CCTX, IntraBC, and the still-image filter pipeline. This is a complete
statement for the documented profile envelope, not a claim of general AV2
video conformance.

The authoritative supported and fail-closed boundaries are in
[docs/capabilities.md](docs/capabilities.md). Current unfinished work is in
[docs/roadmap.md](docs/roadmap.md), and [docs/README.md](docs/README.md)
classifies current documentation, release evidence, and historical records.

## Validation

"Exact" means every decoded Y, U, and V sample matches output from pinned AVM
v1.0.0 at revision `966a7d7cd6fcf60360caf5dc413b2aeeb65e144d`.

Current evidence includes:

- 88 legacy photographic reference streams;
- 14 high-effort target-baseline photographic streams exercising the recently
  admitted coding tools;
- exact native and published WebAssembly output for all 102 streams;
- 16 retained `spatial-still-8bit` streams plus eight hash-bound focused
  cross-product witnesses, exact on hosted, Linux no-libc, and WebAssembly;
- dedicated 8-bit I400, I420, and I444 corpora;
- 10-bit 4:2:0 and 4:4:4 synthetic and photographic release gates, including
  recent-AVM Intra-DIP and restoration regressions; and
- hosted sanitizer, freestanding symbol, Linux/macOS no-libc, Windows, fuzz, and
  malformed-input checks.

This evidence covers the tested files and tuples. It does not establish general
AV2 conformance or security.

## Build and test

GNU Make, Clang, `ar`, Python 3, and standard Unix command-line tools are
required. Build the platform default with:

```sh
make
```

On Linux, plain `make` builds and validates the size-optimized no-libc static
ELF at `build/linux-nolibc/av2heif-decoder-nolibc`; it is equivalent to
`make nolibc`. Build the libc-backed POSIX decoder explicitly with:

```sh
make decoder
```

That hosted executable is written to `build/native/av2heif-decoder`.
The hosted macOS CLI automatically uses four, six, or eight decode workers
for filter-heavy photos, depending on image size, and two or four for
smaller eligible tiled images. Set `AV2H_DISABLE_THREADS=1`
to run it serially; `--diagnostics` also uses serial decoding. The public
library and no-libc builds are unchanged.

On Linux, build the same hosted decoder with GCC using `make decoder CC=gcc`.
Use a separate `NATIVE_BUILD_DIR` when switching compilers to avoid reusing
objects from another toolchain.

### Native SIMD

Clang and GCC 9+ use a shared 128-bit CDEF kernel on x86-64 with SSE2 and
AArch64 with NEON. AArch64 also uses NEON to accumulate 8-bit GDF spatial
taps for four pixels at a time; wide-sample GDF keeps its scalar path there.
On x86-64 the decoder checks CPU and OS support
before selecting AVX2 kernels for GDF, CDEF and inverse transforms.
No global `-mavx2` or `-march=native` flag is needed. Other targets, including
the default WebAssembly build, keep the scalar paths.

To compare the baseline SIMD and scalar paths, use separate build directories:

```sh
make decoder CC="clang -DAV2H_DISABLE_AVX2" NATIVE_BUILD_DIR=build/native-no-avx2
make decoder CC="clang -DAV2H_DISABLE_SIMD" NATIVE_BUILD_DIR=build/native-scalar
```

These switches disable the decoder specializations, not the compiler's
normal optimization of portable C.

### Formatting

Production C formatting uses clang-format 22.x and the root `.clang-format`:

```sh
make format-check
make format
```

Set `CLANG_FORMAT` to select the executable, for example
`make format-check CLANG_FORMAT=/opt/homebrew/opt/llvm/bin/clang-format`.
The Python source-consistency tests also require this formatter. Formatting covers
`src/` and `include/` C sources, headers, typed kernels, and sample-kernel setup/reset
includes. Generated data-only `.inc` tables retain their generator's layout;
explicit `clang-format off/on` regions preserve compact transform matrices.
Include sorting is deliberately disabled to preserve C2 ordering and typed
instantiations.

### Build targets

The Makefile contains the authoritative source lists and invokes the compiler,
archiver, linker, and tests directly. It does not use CMake, Ninja, generated
dependency files, or a separate test registry.

Builds use one GNU Make job per available processor by default and use `ccache`
when it is installed. An explicit job count takes precedence, for example
`make -j4`; `make JOBS=4` changes the project-wide default. Set
`USE_CCACHE=0` to compile without the cache. Compile-only commands also use
`-pipe` to avoid temporary preprocessor files.

Remove generated outputs under `build/`, including custom and refactoring
build directories, with:

```sh
make clean
```

This preserves `build/reference/` so the pinned and current AVM oracle builds
do not need rebuilding. The `build/` directory itself remains; outputs
configured outside it are not removed.

With the generated corpus assets present, run the hosted, corpus,
reference-lock, freestanding, and Python gates:

```sh
make test
```

The generated artifact corpora are not all tracked by Git. Without them, the
hosted, lock-only, and freestanding portions remain independently callable as
`make test-c test-reference-locks test-freestanding`.

Run the extended gate, including exact decoding of every locally present
`images/reference` stream:

```sh
make test-extended
```

The reference files are intentionally not all tracked by Git. When they are
present, the exact reference gate can also be run directly:

```sh
make test-reference-images
```

Run the same reference locks through the published browser module with:

```sh
make test-reference-images-wasm
```

Build the no-libc decoder on Linux x86-64/AArch64 or macOS ARM64 with:

```sh
make nolibc
```

The Makefile selects a static ELF executable on Linux and a no-import Mach-O
executable on macOS. Linux x86-64 and macOS ARM64 use the CC0 project linker
copied from newos; Clang only compiles their freestanding objects. Linux
AArch64 retains LLD because the project linker does not yet provide an AArch64
ELF backend. The macOS build requires the Apple Command Line Tools. The
resulting binaries have no libc or other dynamic library dependency. Both
platform paths run their artifact inspection and exact decode parity tests as
part of `make nolibc`.

No-libc builds follow newos's size-first policy: Clang `-Oz`, full LTO, section
garbage collection, and safe identical-code folding. On Linux x86-64 this
reduces the decoder ELF by about 15.5% compared with the former `-O2` build.
The size build was about 40% slower on the local high-detail fixture, so use the
speed-oriented profile when decode throughput matters:

```sh
make nolibc NOLIBC_BUILD_DIR=build/linux-nolibc-o2 \
  NOLIBC_OPT_CFLAGS=-O2 NOLIBC_LTO=0
```

Using `-Os` with LTO disabled is a middle ground. Use a separate build directory
or run `make clean` when changing compiler flags.

Build the browser decoder and viewer assets with:

```sh
make wasm
```

Optional pinned-AVM reference and accounting setup uses AVM's own upstream
build system; that external build is separate from this project's Makefile.

Keep that v1.0.0 baseline while checking a separately built, moving upstream
oracle with:

```sh
make reference-avm-current
make check-avm-current
```

Only the first command fetches current upstream `main`. The check records the
resolved revision and binary hashes rather than adding another revision pin.
It compares old golden streams and fresh encodes without rewriting prepared
inputs, references, or locks. Missing local media fails by default; use
`ORACLE_ARGS='--allow-missing'` to explicitly report it as skipped. See the
[current-oracle workflow](images/README.md#moving-avm-oracle) for filters and
interpretation of encoder drift.

The public API is declared in [include/av2heif.h](include/av2heif.h). Detailed
platform, corpus, and release procedures are indexed from
[docs/README.md](docs/README.md).

## Security

The fixed limits, caller-owned memory, strict compiler settings, and fail-closed
syntax checks reduce some risks; they do not prove memory safety. Read
[SECURITY.md](SECURITY.md) before embedding the decoder or opening files from
outside this repository.

## Licensing

The decoder source and other material covered by [LICENSE](LICENSE) are
released under CC0 1.0. The photographs under `images/`, their prepared forms,
encoded derivatives, previews, and decoded references are separately licensed.
This includes the Baya Weaver regression fixtures under `tests/fixtures/`,
licensed CC-BY-SA-4.0 with [original](tests/fixtures/baya-weaver-current-i420-qp152.json)
and [additional 8-bit](tests/fixtures/baya-weaver-partition-restoration.json)
and [10-bit](tests/fixtures/10bit/baya-weaver-current.json) attribution records.
See [images/README.md](images/README.md) and
[images/ATTRIBUTION.md](images/ATTRIBUTION.md).