#!/usr/bin/env node
"use strict";

const crypto = require("node:crypto");
const fs = require("node:fs");
const path = require("node:path");

const json = file => JSON.parse(fs.readFileSync(file, "utf8"));
const hash = bytes => crypto.createHash("sha256").update(bytes).digest("hex");
const formats = { i400: [1, 1], i420: [3, 0], i444: [3, 2] };

async function main() {
  const [site, reportPath, gallery] = process.argv.slice(2);
  if (!site || !reportPath || !gallery) {
    throw new Error("usage: verify_web_streams.js SITE AVM_PARITY_REPORT GALLERY");
  }
  const assets = path.join(site, "assets");
  const report = json(reportPath);
  const comparison = json(path.join(assets, "manifest.json"));
  const galleryManifest = json(path.join(gallery, "manifest.json"));
  const { instance: { exports: wasm } } = await WebAssembly.instantiate(
    fs.readFileSync(path.join(site, "decoder.wasm")), {}
  );

  function verify(directory, variant, width, height, format, decodedBytes, decodedHash) {
    const input = fs.readFileSync(path.join(directory, variant.file));
    if (input.length !== variant.bytes || hash(input) !== variant.sha256) {
      throw new Error(`${variant.file}: encoded bytes differ from manifest`);
    }
    wasm.av2h_reset();
    const pointer = wasm.av2h_alloc(input.length);
    if (!pointer) throw new Error(`${variant.file}: input allocation failed`);
    new Uint8Array(wasm.memory.buffer, pointer, input.length).set(input);
    const status = wasm.av2h_decode(pointer, input.length);
    const result = new Uint32Array(wasm.memory.buffer, wasm.av2h_result_pointer(), 12);
    const [channels, chroma] = formats[format];
    if (status || result[4] || result[1] !== decodedBytes || result[2] !== width ||
        result[3] !== height || result[7] !== channels || result[8] !== chroma ||
        result[9] !== 8 || result[10] !== 1 || result[11] !== 0 ||
        hash(new Uint8Array(wasm.memory.buffer, result[0], result[1])) !== decodedHash) {
      throw new Error(`${variant.file}: Wasm output differs from AVM (${status}/${result[4]})`);
    }
  }

  for (const scene of comparison.scenes) {
    for (const variant of scene.variants) {
      const record = report.cases.find(entry => entry.obu === variant.file);
      if (record?.result !== "exact") {
        throw new Error(`${variant.file}: no exact native/AVM comparison`);
      }
      verify(assets, variant, scene.width, scene.height, "i420",
             record.expected_size, record.decoded_sha256);
    }
  }
  for (const source of galleryManifest.sources) {
    for (const file of [source.metadata, source.license.local_file]) {
      if (!fs.statSync(path.join(gallery, file)).isFile()) {
        throw new Error(`${source.id}: missing attribution file ${file}`);
      }
    }
    for (const variant of source.variants) {
      verify(gallery, variant, variant.width, variant.height, variant.pixel_format,
             variant.decoded_bytes, variant.decoded_sha256);
    }
  }
  console.log(`Wasm matches AVM on ${report.cases.length} comparison and ` +
              `${galleryManifest.variant_count} gallery streams`);
}

main().catch(error => {
  console.error(error.message);
  process.exitCode = 1;
});
