/* zvx.h - public API of libzvx (ZVX lossless video format). */
#ifndef ZVX_H
#define ZVX_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZVX_VERSION_MAJOR 0
#define ZVX_VERSION_MINOR 55
#define ZVX_VERSION_PATCH 0

/* Magic bytes at the start of every .zvx file: "ZVX1" */
#define ZVX_MAGIC "ZVX1"
#define ZVX_MAGIC_LEN 4

/* Newest container version (v30). v30 is the packed v24
 * framing (header/descriptors, frame headers, index/footer,
 * SPEC.md section 3) with the v24 payload codec for 8-bit
 * RGB: new-mode frames exact-choose per frame between the
 * pooled rANS sign streams and an adaptive-arithmetic sign
 * stream (per-tile-reset capped-count parent-mixed model
 * over the winning sign scheme's contexts), so no frame
 * regresses vs the v23 payload; coded audio payload v5 is
 * carried as in v29. v30 is written for every 8-bit RGB
 * stream; HDR/alpha keep v29 with audio / v3 video-only.
 * Older containers (v1-v29) still decode bit-exact. */
#define ZVX_CONTAINER_VERSION 30

/* Error codes (0 = ok, negative = error). */
#define ZVX_OK 0
#define ZVX_ERR_NOT_IMPLEMENTED (-1)
#define ZVX_ERR_BAD_MAGIC (-2)
#define ZVX_ERR_BAD_PARAM (-3)
#define ZVX_ERR_IO (-4)
#define ZVX_ERR_BUFFER (-5)
#define ZVX_ERR_CORRUPT (-6)
#define ZVX_ERR_EOF (-7)

/* Colour formats supported by the video stream. */
typedef enum {
    ZVX_COLOR_RGB = 0,
    ZVX_COLOR_YCBCR444,
    ZVX_COLOR_YCBCR422,
    ZVX_COLOR_YCBCR420
} zvx_color_format;

/* Colour transfer characteristics. */
typedef enum {
    ZVX_TRANSFER_SDR = 0,
    ZVX_TRANSFER_PQ,   /* HDR10-style perceptual quantizer */
    ZVX_TRANSFER_HLG   /* Hybrid log-gamma */
} zvx_transfer;

/* Video stream description (see SPEC.md §3.2). */
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t fps_num;      /* frame rate numerator   */
    uint32_t fps_den;      /* frame rate denominator */
    zvx_color_format color;
    uint8_t bit_depth;     /* 8, 10, 12 or 16 */
    zvx_transfer transfer;
    uint8_t has_alpha;     /* 1 if an alpha channel is present */
} zvx_video_info;

/* Audio stream description (PCM in v1). */
typedef struct {
    uint32_t sample_rate;
    uint16_t channels;
    uint8_t bits_per_sample; /* 16 or 24 */
} zvx_audio_info;

/* A single decoded video frame (planar, 16-bit containers). */
typedef struct {
    uint32_t width;
    uint32_t height;
    uint16_t *planes[4];   /* Y/R, Cb/G, Cr/B, A (optional) */
    size_t stride[4];      /* samples per row, per plane */
} zvx_frame;

/* Opaque encoder / decoder contexts. */
typedef struct zvx_encoder zvx_encoder;
typedef struct zvx_decoder zvx_decoder;

/* Library version as "0.55.0". */
const char *zvx_version_string(void);

/* --- Encoder (v0.55: container v30 adaptive-arithmetic
 * sign stream exact-chosen per frame (footage -0.19%,
 * encode/decode CPU +5-9% on footage, disclosed) + audio
 * speed recovery byte-identical to v0.54 (encode ~4%
 * faster level 4, decode ~4% faster). v0.54: audio
 * encode/decode speed recovery,
 * bitstream unchanged from v0.53 (byte-identical output
 * at every encode level); container stays v29 with
 * audio, v25/v3 video-only. v0.53: container v29 coded audio payload
 * v5 for streams with audio; video payload unchanged,
 * audio encode ~1.76x v0.52 at the new level. v0.52:
 * audio encode speed recovery,
 * bitstream unchanged from v0.51 (byte-identical output
 * at every encode level); container stays v28 with
 * audio, v25/v3 video-only. v0.51: container v28 coded
 * audio payload v4
 * (refined adaptive-arithmetic contexts) for streams with
 * audio; video payload unchanged. v0.50: container v27
 * coded audio payload v3. v0.49:
 * container v26 coded audio payload v2. v0.48: speed recovery, bitstream unchanged
 * from v0.47 -- audio encode 6-19x faster (cached LPC
 * analysis + histogram Rice costing), AVX-512 present-row
 * scans; container stays v25. v0.47: container v25 coded
 * lossless audio,
 * 1-lane gate for small tiles, AVX2 encode clones; video
 * payload unchanged from v0.46; v0.46 speed recovery,
 * bitstream unchanged from v0.45; container v24 framing
 * over the v23 payload
 * codec: lane-gated rANS tiles (2 lanes for small coded
 * tiles), sign scheme 8 (sign3 x WW-sign), old-mode EG
 * dk=-2, plus the v0.45 encode speed work; over the v0.44
 * container v23 / v22 payload codec; v0.42:
 * eighth
 * exact-costed context schemes, old-mode quant shifts
 * 4-5 + EG-order choice, new-mode EG-order choice and
 * mode/MV variants 2a/2b via a second extension byte,
 * retuned gradient-branch predictor split by domain,
 * Ylift c2 coefficient 85/256, RGB branch-0/1 term and
 * encoder-only mode-decision calibration, over the
 * v0.41/v0.40 container v21 codec (v0.41 speed
 * recovery, bitstream unchanged from v0.40): chroma-lift
 * Ylift, RGB mode-shift bias splits, gradient-branch
 * predictor terms, mode/MV section variant, retuned
 * quantization sets, seventh exact-costed context
 * schemes and a flag-first payload, over the v0.39
 * container v20 codec: sixth
 * exact-costed context schemes, every quantization index
 * exact-costed, old-mode table quantization, trimmed
 * tile/stream signalling and an encoder-only keyframe
 * flip for (near-)all-intra predicted frames, over the
 * v0.36/v0.37 container v19 codec: a fifth per-stream
 * new-mode context scheme (flag checkerboard phase, sign
 * NN-sign x W-sign, magnitude wmag7 x nmag3, tail grad x
 * nmag5), per-frame exact-costed frequency-table
 * quantization for the flag/sign/magnitude streams, an
 * entropy-coded mode/MV section (written only when
 * smaller than the raw bitmaps), a retuned Ylift
 * cross-channel coefficient and a per-frame tile-edge
 * neighbour rule, over
 * the v18 schemes, v17 per-stream scheme choice and v16
 * packed table bitstreams, rich new-mode contexts chosen
 * per frame by exact costing (frame flag bit 3), on top
 * of five
 * per-tile colour transforms
 * (RGB / YCoCg-R / Gdiff / Rdiff / Ylift), the per-frame
 * entropy-mode choice with previous-frame hint, freq-opt
 * allocation, interleaved 4-state rANS and frame-pooled
 * tables) --- */
zvx_encoder *zvx_encoder_create(const zvx_video_info *video,
                                const zvx_audio_info *audio);
void zvx_encoder_destroy(zvx_encoder *enc);
/* Worst-case coded size of one frame (for sizing the output buffer). */
size_t zvx_encode_frame_max_size(const zvx_video_info *video);
/* Encode one frame into out (out_cap must hold the max size).
 * Predicted frame: motion-compensated against the previous frame.
 * The first frame, or one encoded without a previous frame, is
 * automatically a keyframe. RGB only, 8/10/12/16-bit, with or
 * without alpha; YCbCr is still rejected. 8-bit RGB without
 * alpha uses the v23 codec, framed as container v24
 * (per-tile gate among RGB /
 * YCoCg-R / Gdiff / Rdiff, or per-frame forced Ylift
 * transform, + MED/gradient-branch prediction +
 * frame-pooled packed-bitstream frequency tables with a
 * per-frame entropy-mode choice, entropy-based
 * intra/inter mode decision, bit-packed mode/MV section,
 * mode-shift intra bias); HDR or
 * alpha still use the v3 codec. */
int zvx_encode_frame(zvx_encoder *enc, const zvx_frame *frame,
                     uint8_t *out, size_t out_cap, size_t *out_len);
/* Encode one frame as a keyframe (intra-only, no reference). */
int zvx_encode_keyframe(zvx_encoder *enc, const zvx_frame *frame,
                        uint8_t *out, size_t out_cap, size_t *out_len);

/* --- Decoder --- */
zvx_decoder *zvx_decoder_create(void);
void zvx_decoder_destroy(zvx_decoder *dec);
/* Container version of the files this decoder reads: 29
 * (current; v23 payload codec for 8-bit RGB -- for v26-v29
 * HDR/alpha files, whose payload is the v3 codec, set 3),
 * 28 (v0.51/v0.52, coded audio payload v4),
 * 27 (v0.50, coded audio payload v3),
 * 26 (v0.49, coded audio payload v2),
 * 25 (v0.47/v0.48 8-bit RGB, coded audio payload v1),
 * 24 (v0.45/v0.46 8-bit RGB; v23 payload codec, packed
 * framing),
 * 23 (v0.44 8-bit RGB; v22 payload codec, compact framing),
 * 22 (v0.42/v0.43 8-bit RGB), 21 (v0.40/v0.41 files),
 * 20 (v0.38/v0.39 files),
 * 19 (v0.36/v0.37 files), 18 (v0.34/v0.35 files),
 * 17 (v0.31-v0.33 files),
 * 16 (v0.30 files),
 * 15 (v0.29 files), 14
 * (v0.28 files), 13
 * (v0.26/v0.27 files), 12
 * (v0.19-v0.25 files), 11
 * (v0.18 files), 10
 * (v0.16/v0.17 files), 9
 * (v0.15 files), 8 (v0.13/v0.14 files), 7 (v0.12 files), 6
 * (v0.11 files), 5 (v0.10 files), 4 (v0.8/v0.9 files), 3
 * (v0.4+ HDR/alpha files), 2 (v0.3 files) or 1 (v0.2 files,
 * single-tile Rice format). Defaults to 29. */
void zvx_decoder_set_container_version(zvx_decoder *dec, int version);
/* Decode one coded frame payload into frame. frame must have width,
 * height and planes[0..2] allocated (stride = width samples);
 * planes[3] must be allocated too when the payload carries alpha.
 * Predicted frames decode against the previously decoded frame,
 * which the decoder keeps internally. */
int zvx_decode_frame(zvx_decoder *dec, const uint8_t *data, size_t len,
                     zvx_frame *frame);
/* Check the 4 magic bytes. Returns ZVX_OK or ZVX_ERR_BAD_MAGIC. */
int zvx_check_magic(const uint8_t *data, size_t len);

/* --- Container I/O (see SPEC.md section 3) --- */
/* Container version zvx_write_header writes for this stream:
 * 30 for 8-bit RGB without alpha (v24 payload codec with the
 * exact-chosen adaptive-arithmetic sign stream), 3 for HDR
 * or alpha. */
int zvx_container_version_for(const zvx_video_info *video);
/* Container version for a stream with this audio (NULL for
 * none): 30 for 8-bit RGB with or without audio (coded
 * audio payload v5 as in v29), 29 for HDR/alpha with audio
 * (packed framing + coded audio), 3 for HDR/alpha
 * video-only. Pair with zvx_write_header_ex and a container
 * state of the same version. */
int zvx_container_version_for_stream(const zvx_video_info *video,
                                     const zvx_audio_info *audio);
/* Write the file header + stream descriptors. audio may be NULL. */
int zvx_write_header(FILE *f, const zvx_video_info *video,
                     const zvx_audio_info *audio);
/* Like zvx_write_header, with an explicit container version:
 * either zvx_container_version_for(video) (30/3, the
 * zvx_write_header behaviour), 25, 26, 27, 28, 29 or 30
 * (25 and 30 are 8-bit RGB without alpha only). */
int zvx_write_header_ex(FILE *f, const zvx_video_info *video,
                        const zvx_audio_info *audio, int version);

/* Sequential container state for frame headers. Container v24
 * frame headers are one packed uvarint, (payload_len << 2) |
 * tag (tag bit 0 = audio, bit 1 = explicit frame number
 * follows as a uvarint); container v23 headers are a tag byte
 * ('V'/'A', or lowercase 'v'/'a' for explicit) plus a uvarint
 * payload length. In both, the frame number is
 * implicit: video and audio frames each count up from 0 in
 * file order, so interleaved audio keeps its own numbering.
 * A frame whose number is not the next implicit one (a gap, a
 * restart) is written with the lowercase tag and an explicit
 * uvarint frame number, so any numbering stays representable.
 * The state tracks the next implicit number per type; after a
 * seek, set the counters from the index entry landed on (video:
 * that entry's frame_no; audio: one past the last audio entry
 * before it, or 0) before reading further frames. For container
 * versions <= 22 the _ex functions read/write the legacy
 * 12-byte frame header and keep the counters in sync. */
typedef struct {
    int version;                 /* container version, 1..29 */
    uint32_t next_video_frame_no;
    uint32_t next_audio_frame_no;
    int last_audio_coded;        /* set by zvx_read_frame_ex:
                                    the frame just read was a
                                    coded audio frame (v25-v29) */
} zvx_container_state;

void zvx_container_state_init(zvx_container_state *state, int version);
/* Write one frame header for the state's container version.
 * type is 'V' (video) or 'A' (audio). */
int zvx_write_frame_header_ex(FILE *f, zvx_container_state *state,
                              uint8_t type, uint32_t frame_no,
                              uint32_t payload_len);
/* Legacy 12-byte frame header (container <= 22 only). Returns
 * ZVX_ERR_BAD_PARAM on a v23/v24 file, and also when the container
 * version cannot be determined from the stream (write-only or
 * non-seekable, or no header written yet) — use
 * zvx_write_frame_header_ex with an explicit state there. */
int zvx_write_frame_header(FILE *f, uint8_t type, uint32_t frame_no,
                           uint32_t payload_len);
/* Read the file header + stream descriptors. audio is filled only
 * when *has_audio comes back 1. *version reports the container
 * version (1..29). */
int zvx_read_header_ex(FILE *f, zvx_video_info *video,
                       zvx_audio_info *audio, int *has_audio,
                       int *version);
/* Same as zvx_read_header_ex, without the version. */
int zvx_read_header(FILE *f, zvx_video_info *video,
                    zvx_audio_info *audio, int *has_audio);
/* Read one frame for the state's container version: type, frame
 * number and a malloc'd payload the caller must free. Returns
 * ZVX_ERR_EOF at a clean end of file, ZVX_ERR_CORRUPT on a
 * truncated or implausible frame header/payload. */
int zvx_read_frame_ex(FILE *f, zvx_container_state *state,
                      uint8_t *type, uint32_t *frame_no,
                      uint8_t **payload, size_t *payload_len);
/* Legacy frame reader (container <= 22 only). Returns
 * ZVX_ERR_BAD_PARAM on a v23/v24 file, and also when the container
 * version cannot be determined (non-seekable stream); use
 * zvx_read_frame_ex with the version from zvx_read_header_ex. */
int zvx_read_frame(FILE *f, uint8_t *type, uint32_t *frame_no,
                   uint8_t **payload, size_t *payload_len);
/* Write one audio frame (container v25, v26, v27, v28 or
 * v29):
 * interleaved PCM (16/24-bit LE per the audio descriptor)
 * is lossless-coded (fixed/LPC prediction + Rice
 * residuals, exact-costed per frame; v26 also exact-costs
 * left/side and right/side coupling and context Rice; v27
 * also exact-costs adaptive binary arithmetic residual
 * coding, payload v3; v28 also exact-costs the refined-
 * context payload v4; v29 also exact-costs payload v5)
 * and written
 * coded only when strictly smaller than the PCM form
 * including header signalling, so a frame never regresses.
 * Coded frames are signalled by an explicit frame number
 * with bit 31 set (the low 31 bits are the frame number,
 * which must be < 2^31); PCM frames are byte-identical to
 * v24. A v25 state emits exactly the v0.48 payload, a
 * v26 state exactly the v0.49 payload, a v27 state
 * exactly the v0.50 payload and a v28 state exactly the
 * v0.51/v0.52 payload.
 * *coded_out (when non-NULL) reports the form written and
 * *payload_len_out its payload length, for index entries.
 * Recommended frame size is ~4096 samples per channel. */
int zvx_write_audio_frame(FILE *f, zvx_container_state *state,
                          const zvx_audio_info *audio,
                          uint32_t frame_no, const uint8_t *pcm,
                          size_t pcm_len, int *coded_out,
                          uint32_t *payload_len_out);
/* Expand a coded audio payload (state.last_audio_coded after
 * zvx_read_frame_ex) to interleaved PCM. *pcm_len_out is the
 * PCM length; when pcm is NULL only the length is reported.
 * Returns ZVX_ERR_CORRUPT on an invalid payload. */
int zvx_decode_audio_payload(const uint8_t *data, size_t len,
                             const zvx_audio_info *audio,
                             uint8_t *pcm, size_t pcm_cap,
                             size_t *pcm_len_out);

#ifdef __cplusplus
}
#endif

#endif /* ZVX_H */
