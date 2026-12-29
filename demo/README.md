# Demo clip

`gradient-ball.zvx` — a 320x240, 30-frame clip at 30 fps: a smooth RGB
gradient with a white ball moving across it. Encoded with ZVX 0.48.0 (container v25; the 0.49.0-0.54.0 encoders write the identical file for this video-only clip, containers v26-v29 being audio-only, the 0.55.0 encoder writes a container v30 file of the same 15,352 bytes, the 0.56.0/0.57.0 encoders write the identical video-only file (container v31 is audio-only; the v0.56/v0.57 video work is byte-identical speed recovery), the 0.58.0 encoder writes a container v32 file of the same 15,352 bytes (flag-adaptive does not pick on this clip), the 0.59.0 encoder writes the identical video-only file (container v33 is audio-only; the v0.59 video work is byte-identical speed recovery), the 0.60.0 encoder writes the identical file (byte-identical speed recovery), the 0.61.0 encoder writes the identical file (container v34 is audio-only; video unchanged), the 0.62.0 encoder writes the identical file (byte-identical speed recovery), the 0.63.0 encoder writes the identical file (container v35 is audio-only; video work is byte-identical speed recovery), the 0.64.0 encoder writes the identical file (byte-identical audio decode speed recovery; video unchanged), the 0.65.0 encoder writes the identical file (byte-identical speed recovery), the 0.66.0 encoder writes the identical file (container v36 is audio-only; video unchanged), the 0.67.0 encoder writes the identical file (byte-identical speed recovery), the 0.68.0 encoder writes the identical file (container v37 is audio-only; video work is byte-identical speed recovery), the 0.69.0 encoder writes the identical file (byte-identical speed recovery), the 0.70.0 encoder writes the identical file (container v38 is audio-only; video work is byte-identical encode speed recovery), the 0.71.0 encoder writes the identical file (container v39 is audio-only; video work is byte-identical encode speed recovery), the 0.72.0 encoder writes the identical file (byte-identical speed recovery), the 0.73.0 encoder writes the identical video-only file (container v40 is audio-only; video unchanged), the 0.74.0 encoder writes the identical file (byte-identical speed recovery), the 0.75.0 encoder writes the identical video-only file (container v41 is audio-only; video byte-identical, default thread count now capped at the online CPU count), the 0.76.0 encoder writes the identical file (byte-identical speed recovery), the 0.77.0 encoder writes the identical file (byte-identical speed recovery), the 0.78.0 encoder writes the identical video-only file (container v42 is audio-only; video encode tile order is byte-identical LPT), the 0.79.0 encoder writes the identical file (byte-identical speed recovery), the 0.80.0 encoder writes the identical file (byte-identical speed recovery), the 0.81.0 encoder writes the identical file (byte-identical speed recovery), the 0.82.0 encoder writes the identical file (byte-identical speed recovery; video unchanged), the 0.83.0 encoder writes the identical file (byte-identical speed recovery; video unchanged), the 0.84.0 encoder writes the identical video-only file (container v43 is audio-only; video unchanged), the 0.85.0 encoder writes the identical file (byte-identical speed recovery; video unchanged), the 0.86.0 encoder writes the identical video-only file (container v44 is audio-only; video work is byte-identical speed recovery), the 0.87.0 encoder writes the identical file (byte-identical speed recovery), the 0.88.0 encoder writes the identical video-only file (container v45 is audio-only; video work is byte-identical speed recovery), the 0.89.0 encoder writes the identical file (byte-identical speed recovery), and the 0.90.0 encoder writes the identical video-only file (level 19 is audio-only; video unchanged); the shipped file itself is v24 packed framing plus coded-audio signalling, over the v23 payload codec: lane-gated tiles, sign scheme 8; byte-identical to the 0.47.0 file, same 15,352 bytes as the 0.45.0/0.46.0 container v24 file — -301 bytes vs the 15,653-byte 0.44.0 file, -1,086 vs the 16,438-byte 0.42.0/0.43.0 file; eighth schemes, EG-order choice, predictor retune and mode-decision calibration shrink it from 16,819 bytes in 0.40.0/0.41.0 and 17,285 bytes in 0.38.0/0.39.0 and 18,432 bytes in 0.36.0/0.37.0, and the entropy-coded mode/MV section from 20,457 bytes in 0.34.0/0.35.0 and 20,599 bytes in 0.31.0-0.33.0 and 23,819 bytes in 0.26.0-0.29.0 — the same clip was 27,528 bytes with 0.19.0-0.25.0, 27,216 bytes with 0.18.0, 27,186 bytes with 0.16.0/0.17.0, 46,041 bytes with 0.15.0, 68,806 bytes with 0.13.0/0.14.0, 79,152 bytes with 0.12.0, 89,943 bytes with 0.11.0 and 128,468 bytes with 0.10.0).

- Raw size: 6,912,000 bytes (320 x 240 x 3 bytes x 30 frames)
- ZVX size: 15,352 bytes (**0.22% of raw**)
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
