/* zvxinfo - print the header and frame table of a .zvx file (v0.2). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"

static const char *color_name(zvx_color_format c)
{
    switch (c) {
    case ZVX_COLOR_RGB:
        return "RGB";
    case ZVX_COLOR_YCBCR444:
        return "YCbCr 4:4:4";
    case ZVX_COLOR_YCBCR422:
        return "YCbCr 4:2:2";
    case ZVX_COLOR_YCBCR420:
        return "YCbCr 4:2:0";
    default:
        return "unknown";
    }
}

static const char *transfer_name(zvx_transfer t)
{
    switch (t) {
    case ZVX_TRANSFER_SDR:
        return "SDR";
    case ZVX_TRANSFER_PQ:
        return "PQ (HDR)";
    case ZVX_TRANSFER_HLG:
        return "HLG (HDR)";
    default:
        return "unknown";
    }
}

int main(int argc, char **argv)
{
    FILE *f;
    zvx_video_info vi;
    zvx_audio_info ai;
    int has_audio = 0, version = 2, r;
    size_t video_frames = 0, audio_frames = 0, video_bytes = 0,
           audio_bytes = 0, keyframes = 0, predicted = 0;

    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxinfo %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0) {
        fprintf(stderr, "usage: %s <file.zvx>\n", argv[0]);
        return 0;
    }

    f = fopen(argv[1], "rb");
    if (f == NULL) {
        fprintf(stderr, "zvxinfo: cannot open %s\n", argv[1]);
        return 1;
    }
    r = zvx_read_header_ex(f, &vi, &ai, &has_audio, &version);
    if (r != ZVX_OK) {
        fprintf(stderr, "zvxinfo: %s is not a valid ZVX file (%d)\n",
                argv[1], r);
        fclose(f);
        return 1;
    }

    printf("file: %s\n", argv[1]);
    printf("format: ZVX container v%d\n", version);
    printf("video: %ux%u, %u/%u fps, %s, %u-bit, %s%s\n",
           vi.width, vi.height, vi.fps_num, vi.fps_den,
           color_name(vi.color), vi.bit_depth, transfer_name(vi.transfer),
           vi.has_alpha ? ", alpha" : "");
    if (has_audio)
        printf("audio: %u Hz, %u channel(s), %u-bit PCM\n",
               ai.sample_rate, ai.channels, ai.bits_per_sample);
    else
        printf("audio: none\n");

    for (;;) {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;

        r = zvx_read_frame(f, &type, &frame_no, &payload, &payload_len);
        if (r == ZVX_ERR_EOF)
            break;
        if (r != ZVX_OK) {
            fprintf(stderr, "zvxinfo: corrupt frame table (%d)\n", r);
            free(payload);
            fclose(f);
            return 1;
        }
        if (type == 'V') {
            video_frames++;
            video_bytes += payload_len;
            /* v2 payloads carry the frame type in byte 8 (flags
             * bit 0 = predicted); v1 frames are all keyframes. */
            if (version >= 2 && payload_len >= 9 &&
                (payload[8] & 0x01) != 0)
                predicted++;
            else
                keyframes++;
        } else {
            audio_frames++;
            audio_bytes += payload_len;
        }
        free(payload);
    }
    fclose(f);

    printf("frames: %zu video (%zu keyframes, %zu predicted, "
           "%zu bytes coded), %zu audio (%zu bytes)\n",
           video_frames, keyframes, predicted, video_bytes,
           audio_frames, audio_bytes);
    return 0;
}
