# Demo clip

`gradient-ball.zvx` — a 320x240, 30-frame clip at 30 fps: a smooth RGB
gradient with a white ball moving across it. Encoded with ZVX 0.10.0 (container v5; tiles pick RGB on this clip, so the coded payload is byte-identical to the 0.9.0 file apart from the container version byte).

- Raw size: 6,912,000 bytes (320 x 240 x 3 bytes x 30 frames)
- ZVX size: 128,468 bytes (**1.9% of raw**)
- 1 keyframe + 29 predicted frames; decodes bit-exact.

## Play it

Decode back to raw video, then convert to something watchable:

```sh
./build/zvxdec -o demo-out.raw demo/gradient-ball.zvx
ffmpeg -f rawvideo -pix_fmt rgb24 -s 320x240 -r 30 -i demo-out.raw \
       -c:v libx264 -pix_fmt yuv420p demo.mp4
```

## Regenerate it

```sh
python3 ../bench/gen_clip.py ball demo.raw --frames 30
./build/zvxenc -w 320 -h 240 -r 30 -o demo/gradient-ball.zvx demo.raw
```

The same generator makes the benchmark clips (see `../BENCHMARKS.md`).
