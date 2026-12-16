# AV2 quality viewer assets

The GitHub Pages application in `docs/` compares AV2 encodes of the same
Palazzo Pitti ceiling image and decodes local OBU files. AV2 frames are decoded
locally by the project WebAssembly decoder. Each scene also has browser-decoded
JPEG and WebP reference series at every quality from 1 through 10, steps of 5
through 95, and every quality from 95 through 98. AVIF uses Q5, Q6, Q8, Q10,
steps of 5 through Q95, Q96, and Q98; duplicate or non-monotonic ImageMagick
outputs are omitted. A logarithmic bits-per-pixel control selects the nearest
available AV2 and reference file. These formats use different quality scales;
matching bitrate does not imply matching visual quality. The AV2 sets use QP
steps of 8 through the main range and steps of 4 at both edges:

- the complete ceiling scaled to 960 x 960 pixels;
- a 1920 x 1920 source crop, rotated and scaled to 960 x 960 pixels for close
  inspection of lettering, stucco edges, and repeated texture.

## Build

The source derivative is stored at `source/palacio-pitti-2000.jpg`. Build the
current decoder module and validate the deployed page and existing assets with:

```sh
make wasm
```

This rebuilds the interface and decoder, then validates the existing OBU and
reference assets. Regenerate the AV2 series with current AVM's slowest built-in good-quality
preset (`--good --cpu-used=0`). Encode in a staging directory to preserve
the checked-in JPEG, WebP, and AVIF baseline bytes:

```sh
make reference-avm-current
python3 experimental/viewerdemo/generate_assets.py \
  --av2-only docs/assets --output build/viewer-refresh/assets --jobs 5 --resume
python3 experimental/viewerdemo/compare_decoders.py \
  --assets build/viewer-refresh/assets --output build/viewer-refresh/parity
```

Staging needs FFmpeg and the matching AVM build. Full baseline regeneration
also needs ImageMagick. `--resume` checks the staged encoder and source
identity before reusing completed AV2 files. Do not publish a partial series.
To rebuild both pages, also generate and stage the
[high-effort gallery](../../images/README.md#browser-gallery). Before
replacing published assets, validate the staged site and exact browser
output against AVM:

```sh
cp docs/index.html docs/viewer.css docs/viewer.js build/viewer-refresh/
cp docs/decoder.wasm build/viewer-refresh/
python3 experimental/viewerdemo/validate_site.py build/viewer-refresh
node experimental/viewerdemo/verify_web_streams.js \
  build/viewer-refresh build/viewer-refresh/parity/report.json build/viewer-refresh/reference
```

The same commands work on macOS, Linux, and Windows. Use `--clang`, `--wasm-ld`
or `--encoder` to select tools explicitly. See the [WebAssembly build](../wasm/README.md#build)
for the Clang 22 command used for the published module.

The build finishes by checking all 76 OBUs and 166 reference images under
`docs/assets/`, including sizes, hashes, format metadata, the current
WebAssembly module, strictly increasing quality-series sizes, and the absence
of intermediate I420 files.

Serve the result over HTTP:

```sh
python -m http.server 8080 --directory docs
```

Open <http://localhost:8080>. GitHub Pages publishes the same directory at
<https://mathiasschindler.github.io/avif2-experiment/>.

## Image license

The visual assets are derivatives of "Palacio Pitti, Florencia, Italia,
2022-09-18, DD 163-165 HDR.jpg" by Diego Delso, delso.photo, licensed under
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/legalcode). The
[source file and full description are on Wikimedia Commons](https://commons.wikimedia.org/wiki/File:Palacio_Pitti,_Florencia,_Italia,_2022-09-18,_DD_163-165_HDR.jpg).

The derivatives are distributed under the same CC BY-SA 4.0 license. Changes:
the Commons source derivative was scaled, cropped, rotated, converted to 8-bit
I420, and encoded as AV2, JPEG, WebP, and AVIF.