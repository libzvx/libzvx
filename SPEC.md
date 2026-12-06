# ZVX — Zero-loss Video eXtended

## Specification v0.1 (DRAFT)

- **Format name:** ZVX — *Zero-loss Video eXtended*
- **File extension:** `.zvx`
- **MIME type:** `video/x-zvx` (proposed)
- **Magic bytes:** `ZVX1` (`0x5A 0x56 0x58 0x31`) at offset 0
- **License:** MIT (proposed, royalty-free, patent-free goal)
- **Status:** DRAFT — open questions marked with [?]

## 1. Goals

1. **Bit-exact lossless video.** Decoding a `.zvx` file must reproduce the
   source frames pixel-for-pixel. No quality loss, ever.
2. **Better compression than current lossless formats** (FFV1, HuffYUV,
   Ut Video, H.264/AV1 lossless modes) on real-world video.
3. **Fast decode.** Multithreaded, tile-based decode; smooth 4K playback on
   ordinary hardware.
4. **Complete container.** Video + audio + metadata + chapters in one file.
5. **Modern features.** HDR (PQ/HLG), alpha channel (transparency),
   8/10/12/16-bit depth, high frame rates.
6. **Simple, open spec.** Small enough for one person to implement; no
   royalties, no patents.

## 2. Non-goals (v1)

- Lossy compression. (A lossy mode may come later as a separate profile,
  never inside the lossless core.)
- DRM or encryption.
- Live low-latency streaming protocol (the file format must stay
  streamable, but a streaming protocol is out of scope).

## 3. Container layout

A `.zvx` file is a sequence of boxes (length-prefixed chunks):

```
[ File Header ] [ Stream Descriptors ] [ Frame Data ... ] [ Index ] [ Metadata ]
```

### 3.1 File header (fixed size)

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `ZVX1` |
| version | 1 byte | `1` for v1 |
| flags | 1 byte | bit 0: has audio, bit 1: has alpha, bit 2: has index |
| header size | 2 bytes | size of this header (for forward compat) |

### 3.2 Stream descriptors

One descriptor per stream (video is stream 0; audio streams follow):

- **Video:** width, height, frame rate (num/den), color format
  (RGB / YCbCr 4:4:4 / 4:2:2 / 4:2:0), bit depth (8/10/12/16),
  color transfer (SDR / PQ / HLG), has alpha.
- **Audio:** sample rate, channel count, sample format (PCM 16/24-bit
  in v1; FLAC stream as a later option [?]).

### 3.3 Frame data

- Video frames are split into **independent rectangular tiles**
  (default: frame split so each tile is ~512×512 or smaller). Tiles can
  be decoded in parallel and are the unit of multithreading.
- Each frame: header (frame number, type, tile count) + one chunk per tile.
- Audio is stored in interleaved chunks, timestamped to video frames.

### 3.4 Index

Optional but recommended: a table of byte offsets for every Nth frame
(default every 30 frames) so players can seek without scanning the file.

### 3.5 Metadata

Key/value text (UTF-8): title, creator, creation time, chapters
(start time + title), encoder name and version.

## 4. Video codec (lossless core)

Pipeline per tile: **predict → residual → entropy-code**.

### 4.1 Prediction

- **Intra prediction:** directional prediction from already-decoded
  neighbouring pixels (top/left), like a simplified version of AV1
  intra modes. Start with a small mode set (DC, horizontal, vertical,
  2 diagonals); more modes later if they pay off.
- **Inter prediction:** motion-compensated prediction from previous
  frames (block-based, integer + half-pel motion vectors). A frame may
  be intra-only (keyframe) or predicted.
- **Residual:** the difference between the pixel and its prediction.
  For lossless coding there is no transform/quantization step — the
  residual is coded directly (like FFV1 and JPEG-LS).

### 4.2 Entropy coding

- **rANS (range Asymmetric Numeral Systems)** for residual symbols:
  near-arithmetic-coding compression ratio at near-Huffman speed.
  This is the main innovation over FFV1 (range coding) and HuffYUV
  (Huffman).
- A small adaptive context model per residual magnitude class [?].

### 4.3 Why this should beat FFV1

- rANS beats range coding on speed at equal ratio.
- Tiles give real multithreaded decode (FFV1 slices exist but are
  rarely used by encoders).
- Modern inter prediction (FFV1 is intra-only) cuts size a lot on
  normal video with little camera/subject motion.

## 5. Audio

- v1: uncompressed PCM (16/24-bit) interleaved with video.
- Later: an embedded lossless audio codec option (FLAC-compatible
  stream) to shrink audio without quality loss [?].

## 6. Tools (planned)

- `libzvx` — C11 library: encoder + decoder, no dependencies.
- `zvxenc` — CLI: raw video (or image sequence) → `.zvx`.
- `zvxdec` — CLI: `.zvx` → raw video / frames; also verifies
  bit-exact round-trip.
- `zvxinfo` — CLI: print header, streams, metadata, index.

## 7. Testing

- Round-trip test: encode → decode → byte-compare against source.
  Any single differing pixel is a failure.
- Reference test clips: synthetic (gradients, noise, text, flat
  colors) + real footage, SD through 4K.
- Benchmarks vs FFV1 and H.264 lossless: file size + encode/decode time.

## 8. Roadmap

1. **v0.1** — This spec + repo skeleton + build system (CMake).
2. **v0.2** — Prototype: intra-only encoder/decoder, PCM audio,
   round-trip tests passing.
3. **v0.3** — Inter prediction + rANS + tiles (multithreaded decode).
4. **v0.4** — Index/seeking, chapters, HDR + alpha.
5. **v1.0** — Public release on GitHub, demo clips, README, benchmarks.

## 9. Open questions [?]

- Exact rANS parameters and context model (to be settled by experiment).
- Tile size default and maximum.
- Audio: PCM-only in v1, or FLAC from the start?
- Keyframe interval default.
- FourCC/magic registration and MIME registration process.
