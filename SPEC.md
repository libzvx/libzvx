# ZVX — Zero-loss Video eXtended

## Specification v0.7 (DRAFT)

- **Format name:** ZVX — *Zero-loss Video eXtended*
- **File extension:** `.zvx`
- **MIME type:** `video/x-zvx` (proposed)
- **Magic bytes:** `ZVX1` (`0x5A 0x56 0x58 0x31`) at offset 0
- **License:** MIT (see LICENSE)
- **Status:** DRAFT — open questions marked with [?]. Container v3
  and the v0.6 codec below are implemented in libzvx 0.7.0.
  Container v1 (v0.2) and v2 (v0.3) files still decode; the v1
  payload format is documented in the v0.2 spec for reference,
  the v2 payload in §3.3/§4.4 below. v0.5 adds benchmarks vs FFV1,
  a demo clip, release polish and the MIT license file (see
  BENCHMARKS.md). v0.6 adds multithreaded encode with an unchanged
  bitstream: outputs are byte-identical at any thread count.
  v0.7 adds no codec change: honest benchmarks on real camera
  footage (ParkJoy) plus a lossless x264rgb column — on real
  footage ZVX is currently 1.74x the size of FFV1, so §2 goal 2
  (beat current lossless formats on real-world video) is not yet
  met; the predictor/entropy stage is the next work.

## 1. Goals

1. **Bit-exact lossless video.** Decoding a `.zvx` file must reproduce the
   source frames pixel-for-pixel. No quality loss, ever.
2. **Better compression than current lossless formats** (FFV1, HuffYUV,
   Ut Video, H.264/AV1 lossless modes) on real-world video.
3. **Fast encode and decode.** Multithreaded, tile-based encode and
   decode; smooth 4K playback on ordinary hardware. Threaded encode
   (v0.6) must produce output byte-identical to single-threaded
   encode — the bitstream never depends on the thread count.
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
[ Frame ... ] [ Metadata (only if chapters exist) ] [ Index ] [ Footer ]
```

The index and metadata sections are defined in §3.4/§3.5; v0.2
and v0.3 files end after the last frame (no trailer).

### 3.1 File header (8 bytes, fixed size)

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `ZVX1` |
| version | 1 byte | `3` (files written by v0.4 when the stream needs HDR or alpha; `2` for 8-bit RGB files, `1` for v0.2 files) |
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

- Video payload (v3, container version 3): `u32 width, u32 height,
  u8 flags` (bit 0: predicted frame), `u8 bit_depth, u8 has_alpha,
  u8 reserved`, then motion data for predicted frames (one byte
  per 16x16 block: 0 intra, 1 inter; inter blocks add two zigzag
  LEB128 varints, the motion vector in half-pel units), then tiles
  in raster order, each prefixed with its `u32` length. Tile layout
  is defined in §4.4.
- Video payload (v2, container version 2): the same, without the
  `bit_depth` / `has_alpha` / `reserved` bytes (9-byte payload
  header instead of 12); always 8-bit RGB.
- Audio payload: raw PCM bytes. In v0.4 the whole audio track is
  stored as a single audio frame after the video frames.

### 3.4 Index

The file ends with an index and a 16-byte footer, written by the
encoder after the last frame (v0.4 and later). The full trailer
layout is:

```
[ Frame ... ] [ Metadata (only if chapters exist) ] [ Index ] [ Footer ]
```

Footer (16 bytes, the last bytes of the file):

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `ZVXI` |
| index_offset | u32 | absolute file offset of the index |
| index_count | u32 | number of index entries |
| metadata_offset | u32 | absolute file offset of the metadata, or 0 when there are no chapters |

Index (at index_offset): `u32 count`, then `count` entries of
20 bytes each:

| Field | Size |
|---|---|
| frame_no | u32 |
| offset | u64 (absolute offset of the frame's 12-byte frame header) |
| payload_len | u32 |
| type | u8 (`V` = 0x56 video, `A` = 0x41 audio) |
| keyframe | u8 (1 or 0; audio frames are 0) |
| reserved | u16 (0) |

A player seeks by reading the footer, loading the index, finding
the last video keyframe at or before the wanted frame, and decoding
forward from there. A file without the `ZVXI` footer has no index
(older files); that is not an error. Readers must validate the
offsets and counts (index_count <= 10,000,000, every entry must
point at a frame inside the file); anything implausible is corrupt.

### 3.5 Metadata

Metadata (at metadata_offset, present only when chapters exist):

| Field | Size |
|---|---|
| chapter_count | u32 (<= 10000) |
| per chapter: start_frame | u32 |
| per chapter: title_len | u16 (<= 1024) |
| per chapter: title | title_len bytes, UTF-8, no NUL terminator |

Chapters mark the start frame of a named section (for example the
start of a scene). There is no other metadata in v0.4; title,
creator and encoder name stay out of scope until v1.0.

## 4. Video codec (lossless core)

Pipeline per tile: **predict → residual → entropy-code**.

### 4.1 Prediction (implemented in v0.3, extended in v0.4)

- **Intra prediction:** the MED (median edge detector) predictor
  from JPEG-LS, applied per channel. For a pixel with left neighbour
  `a`, top neighbour `b` and top-left neighbour `c`:
  if `c >= max(a, b)` predict `min(a, b)`; if `c <= min(a, b)`
  predict `max(a, b)`; otherwise predict `a + b - c`. Missing
  neighbours at the tile edges are 0 (prediction never crosses a
  tile boundary). In v0.4 the same predictor runs on planar
  uint16 samples at 8/10/12/16 bits, with an optional 4th (alpha)
  channel predicted like the others.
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

### 4.2 Entropy coding (implemented in v0.3, extended in v0.4)

- Residuals are zigzag-mapped to unsigned values 0..2*(2^bit_depth
  - 1) (0..510 at 8-bit, 0..131070 at 16-bit) and coded with
  **rANS (range Asymmetric Numeral Systems)**, MSB-first byte
  output, state in [2^23, 2^31), frequencies normalized to
  sum 4096 (12 bits). Each tile carries its own frequency table
  (see §4.4), built from that tile's residuals.
- **Raw fallback:** if the coded form is larger than the raw pixels,
  the tile is stored raw instead. A tile therefore never grows
  beyond raw size + 9 bytes. Pure noise hits this fallback. A tile
  with more than 4096 distinct residual symbols cannot be rANS-coded
  at all (each present symbol needs a frequency slot, and the
  total is 4096), so it is stored raw too — 16-bit noise hits
  this path.
- A small adaptive context model per residual magnitude class [?]
  may replace the single table per tile later.

### 4.3 Why this should beat FFV1

- rANS beats range coding on speed at equal ratio.
- Tiles give real multithreaded decode (FFV1 slices exist but are
  rarely used by encoders).
- Modern inter prediction (FFV1 is intra-only) cuts size a lot on
  normal video with little camera/subject motion.

### 4.4 Tiles and tile payload (implemented in v0.3, extended in v0.4)

- Tile grid: `ceil(width / 512)` x `ceil(height / 512)`. Tiles are
  independent: own predictor state and own rANS table, so they can
  be encoded and decoded in parallel. (16x16 blocks never straddle
  a tile boundary, because 512 is a multiple of 16.)
- Tile payload (v3):
```
u32 tile_w, u32 tile_h, u8 tile_flags, then pixel data
```
- tile_flags bit 0: 1 = raw samples follow, 0 = rANS-coded.
  Raw samples are channel-interleaved (R,G,B, then A when present),
  raster order within the tile: 1 byte per sample at 8-bit,
  2 bytes (little-endian uint16) at 10/12/16-bit.
- Coded form: `u16 table_count`, then that many
  `(u32 symbol, u16 freq)` pairs (symbols sorted ascending,
  frequencies summing to 4096), then the rANS stream: `u32` final
  state (little-endian) followed by the emitted bytes in reverse
  emission order. The decoder decodes exactly
  `tile_w * tile_h * channels` symbols (channels = 3, or 4 with
  alpha); a stream that does not end at the initial state
  (2^23) with every byte consumed is corrupt.
- Tile payload (v2): the same, except the table entries are
  `(u16 symbol, u16 freq)` and raw samples are packed RGB24 bytes.
- v0.4 supports RGB 8/10/12/16-bit, with or without alpha; YCbCr
  is still rejected by the encoder.

## 5. Audio

- v1: uncompressed PCM (16/24-bit) interleaved with video.
- Later: an embedded lossless audio codec option (FLAC-compatible
  stream) to shrink audio without quality loss [?].

## 6. Tools

- `libzvx` — C11 library: encoder + decoder, no dependencies.
- `zvxenc` — CLI: raw video (+ optional PCM audio) → `.zvx`;
  `--depth <8|10|12|16>`, `--alpha`, `--chapter <frame>:<title>`,
  `--keyint <n>`, `--no-inter`.
- `zvxdec` — CLI: `.zvx` → raw video / PCM audio; `--seek <N>`
  decodes only frame N (via the seek index).
- `zvxinfo` — CLI: print header, streams, frame table, chapters
  and index summary.

## 7. Testing

- Round-trip test: encode → decode → byte-compare against source.
  Any single differing pixel is a failure.
- Reference test clips: synthetic (gradients, noise, text, flat
  colors) + real footage, SD through 4K.
- Benchmarks vs FFV1 and H.264 lossless: file size + encode/decode time.
  Measured by `bench/run_bench.py` on deterministic synthetic clips
  (see BENCHMARKS.md); a smoke version runs in `ctest` when ffmpeg
  is available.

## 8. Roadmap

1. **v0.1** — This spec + repo skeleton + build system (CMake). Done.
2. **v0.2** — Prototype: intra-only encoder/decoder, PCM audio,
   round-trip tests passing. Done (libzvx 0.2.0).
3. **v0.3** — Inter prediction + rANS + tiles (multithreaded decode).
   Done (libzvx 0.3.0).
4. **v0.4** — Index/seeking, chapters, HDR + alpha.
   Done (libzvx 0.4.0).
5. **v0.5** — Benchmarks vs FFV1, demo clip, release polish, MIT
   license file. Done (libzvx 0.5.0).
6. **v0.6** — Multithreaded encode (motion search + tile coding in
   parallel, `ZVX_THREADS` 1..64, default 16; bitstream unchanged,
   byte-identical output at any thread count). Done (libzvx 0.6.0).
7. **v0.7** — Honest benchmarks: real camera footage (ParkJoy,
   first 30 frames 1280x720) + lossless x264rgb column in
   BENCHMARKS.md. No codec change. Result: on real footage ZVX
   is 1.74x FFV1 (61.4% vs 35.2% of raw) — predictor/entropy
   stage is the next work. Done (libzvx 0.7.0).
8. **v0.8** — Next incremental release; scope set by the next cycle
   run (candidates: §9 open questions — stronger predictor /
   context model for real footage first).

## 9. Open questions [?]

- Exact rANS parameters and context model (to be settled by experiment).
- Tile size default and maximum.
- Audio: PCM-only in v1, or FLAC from the start?
- Keyframe interval default.
- FourCC/magic registration and MIME registration process.
