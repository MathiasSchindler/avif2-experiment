# Experimental AV2 still-image encoder

Encode one 8-bit image as a raw AV2 bitstream. The output is a single
independently decodable key picture in an `.obu` file, **not an AVIF file**.
The encoder is a separate experiment alongside the repository's decoder.
It runs on Linux x86-64 without a C library or external codec at runtime.

The default search favors image quality over encoding speed. It tries
different ways to divide the picture, predict each block from reconstructed
neighbors and encode the remaining detail. It also tests filters to reduce
visible block edges. Large photographs can take several seconds to encode.

## Try it

From the repository root, with GNU Make and a C11 compiler:

```sh
make -C experimental/encoder
experimental/encoder/build/av2-encoder-experiment \
  experimental/encoder/fixtures/image-input/rgb-stored.png \
  -o experimental/encoder/build/example.obu
```

For your own image, omit `-o` to write `photo.obu` next to `photo.png`:

```sh
experimental/encoder/build/av2-encoder-experiment photo.png --qindex 80
```

`--qindex` accepts **1 through 255** and defaults to **100**. Lower values
generally preserve more detail and produce larger files. It is not a quality
percentage or a file-size target. The encoder reports the output size and
reconstruction error on standard error. A successful encode replaces an
existing output file; the input cannot also be the output.

## Accepted images

Each axis must be **1 to 1440 pixels**. Odd dimensions are supported.

| Input | What the encoder reads |
| --- | --- |
| `.png` | Non-interlaced 8-bit grayscale, RGB, RGBA or indexed color. Alpha is ignored, not composited. |
| `.bmp` | Uncompressed Windows BMP with an 8-bit palette or 24-bit BGR pixels, either row orientation. |
| `.i400` | One 8-bit luma plane. Optional `--stride` gives the row length in bytes. |
| `.i420` | Packed Y, U, V planes. Each chroma dimension is half the corresponding luma dimension, rounded up. |
| `.i444` | Packed Y, U, V planes, all at full resolution. |

Grayscale image files use I400. Color images use I444, without chroma
subsampling. For raw input, supply both dimensions unless the filename
contains a single `WIDTHxHEIGHT` token or a matching prepared-image
manifest provides them:

```sh
experimental/encoder/build/av2-encoder-experiment \
  frame.i420 --width 1280 --height 720 -o frame.obu
```

The encoder does not yet support lossless encoding, 10-bit input, multiple
tiles or target file sizes. It does not preserve metadata or encode animation.

## Documentation

- [Feature matrix](docs/featurematrix.md) — supported tools and their limits.
- [Feature checklist](docs/plan.md) — implementation status and remaining work.
- [Development guide](docs/development.md) — CLI reference, search modes, C APIs and tests.
- [Measurements](docs/results.md) and [experiment log](docs/log.md) — quality, speed and decoder comparisons.
- [Specification notes](docs/spec-notes/) and [provenance](docs/PROVENANCE.md) — derivations and reference inputs.

Released under [CC0 1.0](../../LICENSE).
