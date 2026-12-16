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
#define ZVX_VERSION_MINOR 43
#define ZVX_VERSION_PATCH 0

/* Magic bytes at the start of every .zvx file: "ZVX1" */
#define ZVX_MAGIC "ZVX1"
#define ZVX_MAGIC_LEN 4

/* Container version written in the file header (v22 for 8-bit
 * RGB, v3 when the stream needs HDR or alpha). */
#define ZVX_CONTAINER_VERSION 22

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

/* Library version as "0.43.0". */
const char *zvx_version_string(void);

/* --- Encoder (v0.43: container v22 -- speed
 * recovery over v0.42, bitstream unchanged; v0.42:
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
 * alpha uses the v22 codec (per-tile gate among RGB /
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
/* Container version of the files this decoder reads: 22
 * (current, v0.42/v0.43 8-bit RGB), 21 (v0.40/v0.41 files),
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
 * single-tile Rice format). Defaults to 22. */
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

/* --- Container I/O (see SPEC.md §3) --- */
/* Write the file header + stream descriptors. audio may be NULL. */
int zvx_write_header(FILE *f, const zvx_video_info *video,
                     const zvx_audio_info *audio);
/* Write one frame header. type is 'V' (video) or 'A' (audio). */
int zvx_write_frame_header(FILE *f, uint8_t type, uint32_t frame_no,
                           uint32_t payload_len);
/* Read the file header + stream descriptors. audio is filled only
 * when *has_audio comes back 1. *version reports the container
 * version (1..21). */
int zvx_read_header_ex(FILE *f, zvx_video_info *video,
                       zvx_audio_info *audio, int *has_audio,
                       int *version);
/* Same as zvx_read_header_ex, without the version. */
int zvx_read_header(FILE *f, zvx_video_info *video,
                    zvx_audio_info *audio, int *has_audio);
/* Read one frame: type, frame number and a malloc'd payload the
 * caller must free. Returns ZVX_ERR_EOF at a clean end of file. */
int zvx_read_frame(FILE *f, uint8_t *type, uint32_t *frame_no,
                   uint8_t **payload, size_t *payload_len);

#ifdef __cplusplus
}
#endif

#endif /* ZVX_H */
