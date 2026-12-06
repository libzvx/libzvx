/* zvx.c - libzvx implementation (skeleton v0.1).
 *
 * The codec itself lands in v0.2 (intra-only) and v0.3 (inter + rANS).
 * This file only carries the parts that already have a meaning:
 * version reporting and magic-byte checking.
 */
#include "zvx/zvx.h"

#include <stdlib.h>
#include <string.h>

const char *zvx_version_string(void)
{
    return "0.1.0";
}

int zvx_check_magic(const uint8_t *data, size_t len)
{
    if (data == NULL || len < ZVX_MAGIC_LEN)
        return ZVX_ERR_BAD_PARAM;
    if (memcmp(data, ZVX_MAGIC, ZVX_MAGIC_LEN) != 0)
        return ZVX_ERR_BAD_MAGIC;
    return ZVX_OK;
}

struct zvx_encoder {
    zvx_video_info video;
    zvx_audio_info audio;
    int has_audio;
};

struct zvx_decoder {
    int unused;
};

zvx_encoder *zvx_encoder_create(const zvx_video_info *video,
                                const zvx_audio_info *audio)
{
    zvx_encoder *enc;
    if (video == NULL || video->width == 0 || video->height == 0)
        return NULL;
    enc = (zvx_encoder *)calloc(1, sizeof(*enc));
    if (enc == NULL)
        return NULL;
    enc->video = *video;
    if (audio != NULL) {
        enc->audio = *audio;
        enc->has_audio = 1;
    }
    return enc;
}

void zvx_encoder_destroy(zvx_encoder *enc)
{
    free(enc);
}

int zvx_encode_frame(zvx_encoder *enc, const zvx_frame *frame,
                     uint8_t *out, size_t out_cap, size_t *out_len)
{
    (void)enc;
    (void)frame;
    (void)out;
    (void)out_cap;
    (void)out_len;
    /* The codec lands in v0.2. */
    return ZVX_ERR_NOT_IMPLEMENTED;
}

zvx_decoder *zvx_decoder_create(void)
{
    return (zvx_decoder *)calloc(1, sizeof(zvx_decoder));
}

void zvx_decoder_destroy(zvx_decoder *dec)
{
    free(dec);
}
