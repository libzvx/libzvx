/* zvx.h - public API of libzvx (ZVX lossless video format). */
#ifndef ZVX_H
#define ZVX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZVX_VERSION_MAJOR 0
#define ZVX_VERSION_MINOR 1
#define ZVX_VERSION_PATCH 0

/* Magic bytes at the start of every .zvx file: "ZVX1" */
#define ZVX_MAGIC "ZVX1"
#define ZVX_MAGIC_LEN 4

/* Error codes (0 = ok, negative = error). */
#define ZVX_OK 0
#define ZVX_ERR_NOT_IMPLEMENTED (-1)
#define ZVX_ERR_BAD_MAGIC (-2)
#define ZVX_ERR_BAD_PARAM (-3)
#define ZVX_ERR_IO (-4)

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

/* Library version as "0.1.0". */
const char *zvx_version_string(void);

/* --- Encoder (v0.2: intra-only first) --- */
zvx_encoder *zvx_encoder_create(const zvx_video_info *video,
                                const zvx_audio_info *audio);
void zvx_encoder_destroy(zvx_encoder *enc);
/* Encode one frame. Returns ZVX_ERR_NOT_IMPLEMENTED until v0.2. */
int zvx_encode_frame(zvx_encoder *enc, const zvx_frame *frame,
                     uint8_t *out, size_t out_cap, size_t *out_len);

/* --- Decoder --- */
zvx_decoder *zvx_decoder_create(void);
void zvx_decoder_destroy(zvx_decoder *dec);
/* Check the 4 magic bytes. Returns ZVX_OK or ZVX_ERR_BAD_MAGIC. */
int zvx_check_magic(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ZVX_H */
