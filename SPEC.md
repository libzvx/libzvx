# ZVX — Zero-loss Video eXtended

## Specification v0.3 (DRAFT)

- **Format name:** ZVX — *Zero-loss Video eXtended*
- **File extension:** `.zvx`
- **MIME type:** `video/x-zvx` (proposed)
- **Magic bytes:** `ZVX1` (`0x5A 0x56 0x58 0x31`) at offset 0
- **License:** MIT (proposed, royalty-free, patent-free goal)
- **Status:** DRAFT — open questions marked with [?]. Container v2
  and the v0.3 codec below are implemented in libzvx 0.3.0.
  Container v1 files (written by v0.2) still decode; the v1
  payload format is documented in the v0.2 spec for reference.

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

All integers are little-endian. A `.zvx` file is:

```
[ File Header (8 bytes) ] [ Video Descriptor (24 bytes) ]
[ Audio Descriptor (8 bytes, only if the audio flag is set) ]
[ Frame ... ] [ Index ] [ Metadata ]
```

The index and metadata sections are defined in §3.4/§3.5 and land
in v0.4; v0.2 files end after the last frame.

### 3.1 File header (8 bytes, fixed size)

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `ZVX1` |
| version | 1 byte | `2` (files written by v0.3; `1` for v0.2 files) |
| flags | 1 byte | bit 0: has audio, bit 1: has alpha, bit 2: has index |
| header size | 2 bytes | `8` |

### 3.2 Stream descriptors

Video descriptor (24 bytes):

| Field | Size |
|---|---|
| width | u32 |
| height | u32 |
| fps_num | u32 |
| fps_den | u32 |
| color | u8 (0 RGB, 1 YCbCr 4:4:4, 2 YCbCr 4:2:2, 3 YCbCr 4:2:0) |
| bit_depth | u8 (8, 10, 12, 16) |
| transfer | u8 (0 SDR, 1 PQ, 2 HLG) |
| has_alpha | u8 (0 or 1) |
| reserved | u32 (0) |

Audio descriptor (8 bytes, present only when the audio flag is set):

| Field | Size |
|---|---|
| sample_rate | u32 |
| channels | u16 |
| bits_per_sample | u8 (16 or 24) |
| reserved | u8 (0) |

### 3.3 Frame data

Each frame starts with a 12-byte header:

| Field | Size |
|---|---|
| type | u8 (`V` = 0x56 video, `A` = 0x41 audio) |
| flags | u8 (0 in v0.3) |
| frame_no | u32 (video frames count from 0) |
| payload_len | u32 |
| reserved | u16 (0) |

- Video payload (v2): `u32 width, u32 height, u8 flags`
  (bit 0: predicted frame), then motion data for predicted
  frames (one byte per 16x16 block: 0 intra, 1 inter; inter
  blocks add two zigzag LEB128 varints, the motion vector in
  half-pel units), then tiles in raster order, each prefixed
  with its `u32` length. Tile layout is defined in §4.4.
- Audio payload: raw PCM bytes. In v0.3 the whole audio track is
  stored as a single audio frame after the video frames.

### 3.4 Index

Optional but recommended: a table of byte offsets for every Nth frame
(default every 30 frames) so players can seek without scanning the file.

### 3.5 Metadata

Key/value text (UTF-8): title, creator, creation time, chapters
(start time + title), encoder name and version.

## 4. Video codec (lossless core)

Pipeline per tile: **predict → residual → entropy-code**.

### 4.1 Prediction (implemented in v0.3)

- **Intra prediction:** the MED (median edge detector) predictor
  from JPEG-LS, applied per channel. For a pixel with left neighbour
  `a`, top neighbour `b` and top-left neighbour `c`:
  if `c >= max(a, b)` predict `min(a, b)`; if `c <= min(a, b)`
  predict `max(a, b)`; otherwise predict `a + b - c`. Missing
  neighbours at the tile edges are 0 (prediction never crosses a
  tile boundary).
- **Inter prediction:** block-based motion compensation, 16x16
  blocks, integer search range ±32 pixels (diamond search) plus
  half-pel refinement (bilinear interpolation). A block is coded
  inter only when its motion-compensated SAD beats the MED SAD
  for that block; otherwise it stays intra. The first frame and
  every keyframe (default every 30th frame) are intra-only.
  Because the codec is lossless, the encoder's reference frame
  is exactly what the decoder reconstructs — no drift.
- **Residual:** the difference between the pixel and its prediction.
  For lossless coding there is no transform/quantization step — the
  residual is coded directly (like FFV1 and JPEG-LS).

### 4.2 Entropy coding (implemented in v0.3)

- Residuals are zigzag-mapped to unsigned values 0..510 and coded
  with **rANS (range Asymmetric Numeral Systems)**, MSB-first
  byte output, state in [2^23, 2^31), frequencies normalized to
  sum 4096 (12 bits). Each tile carries its own frequency table
  (see §4.4), built from that tile's residuals.
- **Raw fallback:** if the coded form is larger than the raw pixels,
  the tile is stored raw instead. A tile therefore never grows
  beyond raw size + 9 bytes. Pure noise hits this fallback.
- A small adaptive context model per residual magnitude class [?]
  may replace the single table per tile later.

### 4.3 Why this should beat FFV1

- rANS beats range coding on speed at equal ratio.
- Tiles give real multithreaded decode (FFV1 slices exist but are
  rarely used by encoders).
- Modern inter prediction (FFV1 is intra-only) cuts size a lot on
  normal video with little camera/subject motion.

### 4.4 Tiles and tile payload (implemented in v0.3)

- Tile grid: `ceil(width / 512)` x `ceil(height / 512)`. Tiles are
  independent: own predictor state and own rANS table, so they can
  be decoded in parallel. (16x16 blocks never straddle a tile
  boundary, because 512 is a multiple of 16.)
- Tile payload:
```
u32 tile_w, u32 tile_h, u8 tile_flags, then pixel data
```
- tile_flags bit 0: 1 = raw packed RGB24 follows, 0 = rANS-coded.
- Coded form: `u16 table_count`, then that many
  `(u16 symbol, u16 freq)` pairs (symbols sorted ascending,
  frequencies summing to 4096), then the rANS stream: `u32` final
  state (little-endian) followed by the emitted bytes in reverse
  emission order. The decoder decodes exactly `tile_w * tile_h * 3`
  symbols; a stream that does not end at the initial state
  (2^23) with every byte consumed is corrupt.
- v0.3 supports RGB 8-bit only; other colour formats and bit
  depths are rejected by the encoder until v0.4.

## 5. Audio

- v1: uncompressed PCM (16/24-bit) interleaved with video.
- Later: an embedded lossless audio codec option (FLAC-compatible
  stream) to shrink audio without quality loss [?].

## 6. Tools

- `libzvx` — C11 library: encoder + decoder, no dependencies.
- `zvxenc` — CLI: raw RGB24 video (+ optional PCM audio) → `.zvx`.
- `zvxdec` — CLI: `.zvx` → raw video / PCM audio; also verifies
  bit-exact round-trip.
- `zvxinfo` — CLI: print header, streams, frame table.

## 7. Testing

- Round-trip test: encode → decode → byte-compare against source.
  Any single differing pixel is a failure.
- Reference test clips: synthetic (gradients, noise, text, flat
  colors) + real footage, SD through 4K.
- Benchmarks vs FFV1 and H.264 lossless: file size + encode/decode time.

## 8. Roadmap

1. **v0.1** — This spec + repo skeleton + build system (CMake). Done.
2. **v0.2** — Prototype: intra-only encoder/decoder, PCM audio,
   round-trip tests passing. Done (libzvx 0.2.0).
3. **v0.3** — Inter prediction + rANS + tiles (multithreaded decode).
   Done (libzvx 0.3.0).
4. **v0.4** — Index/seeking, chapters, HDR + alpha.
5. **v1.0** — Public release on GitHub, demo clips, README, benchmarks.

## 9. Open questions [?]

- Exact rANS parameters and context model (to be settled by experiment).
- Tile size default and maximum.
- Audio: PCM-only in v1, or FLAC from the start?
- Keyframe interval default.
- FourCC/magic registration and MIME registration process.
