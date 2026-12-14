# Browser WebAssembly decoder experiment

This experiment compiles the freestanding AV2 decoder directly to WebAssembly
and displays a dropped `.obu` frame in a browser canvas. Decoding and explicit
display conversion from 8-bit I400/I420/I444 or 10-bit `yuv420p10le` and
`yuv444p10le` planar output to canvas pixels remain local to the browser. The
exported result keeps the native planar bytes and reports bit depth, bytes per
sample, and byte order.

## Build

From the repository root:

```sh
make wasm
```

The build requires Python, Clang with the WebAssembly backend and `wasm-ld`.
It writes `docs/decoder.wasm` and validates the viewer against the existing
assets. By default `clang` selects its own linker. To reproduce the compact
build with Ubuntu Clang 22.1.2, LLD 21.1.8 and Binaryen 120 (`wasm-opt` on
`PATH`, invoked by Clang), run:

```sh
make wasm VIEWER_BUILD_ARGS="--skip-assets --clang clang-22 --wasm-ld wasm-ld-21"
```

To build only the module in a separate directory:

```sh
python3 experimental/wasm/build.py \
	--clang clang-22 --wasm-ld wasm-ld-21 \
	--output-directory build/wasm-validation
```

## Run

The browser must load the module over HTTP rather than `file://`:

```sh
python -m http.server 8080 --directory docs
```

Open <http://localhost:8080>, then drop a single-frame closed-loop-key `.obu` file onto the page.

The wrapper accepts inputs up to 64 MiB and allows WebAssembly memory to grow to 512 MiB. The current decoder supports the same bitstream surface as the native decoder.
