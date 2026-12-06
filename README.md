# ZVX — Zero-loss Video eXtended

**ZVX** is a new open-source lossless video format: bit-exact quality,
better compression than today's lossless formats, fast multithreaded
decode, and a complete container (video + audio + chapters + metadata).

- **Extension:** `.zvx`
- **Magic bytes:** `ZVX1`
- **License:** MIT (proposed)
- **Language:** C11, no dependencies
- **Status:** v0.1 — specification draft + repo skeleton. Encoder/decoder
  are not implemented yet.

## What is ZVX?

Most video formats throw away picture data to get small files. ZVX does
not: every pixel survives, bit for bit. It still beats current lossless
formats (FFV1, HuffYUV, H.264/AV1 lossless) by combining:

1. **Modern prediction** — directional intra prediction plus
   motion-compensated inter prediction (FFV1 is intra-only).
2. **rANS entropy coding** — near-arithmetic-coding ratio at
   near-Huffman speed.
3. **Tiles** — frames split into independent tiles for real
   multithreaded decode, smooth even at 4K.

The container also carries audio (PCM in v1), HDR (PQ/HLG), an alpha
channel, chapters, and a seek index — all in one `.zvx` file.

Full design: see [SPEC.md](SPEC.md).

## Building

```sh
cmake -S . -B build
cmake --build build
```

Or with plain GCC:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxenc tools/zvxenc.c src/zvx.c
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxdec tools/zvxdec.c src/zvx.c
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxinfo tools/zvxinfo.c src/zvx.c
```

## Tools

- `zvxenc` — encode raw video into `.zvx` (coming in v0.2)
- `zvxdec` — decode `.zvx` back to raw video (coming in v0.2)
- `zvxinfo` — print header, streams, metadata, index

## Roadmap

1. **v0.1** — spec draft + repo skeleton (this stage)
2. **v0.2** — prototype: intra-only codec, PCM audio, round-trip tests
3. **v0.3** — inter prediction + rANS + tiles (multithreaded decode)
4. **v0.4** — index/seeking, chapters, HDR + alpha
5. **v1.0** — public release, demo clips, benchmarks vs FFV1

## Contributing

The spec lives in [SPEC.md](SPEC.md). Open questions are marked `[?]`
there — discussion and experiments welcome.
