/* zvxinfo - print the header and frame table of a .zvx file (v0.4). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"
#include "../src/index.h"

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
    long frames_end = -1;
    zvx_container_state cstate;
    zvx_index_entry *index_entries = NULL;
    zvx_chapter *index_chapters = NULL;
    size_t index_count = 0, index_nchapters = 0, i;
    int index_rc;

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
    /* Where the frame data ends (start of the index trailer), or -1
     * when the file has no index. The file position is restored. */
    frames_end = zvx_index_frames_end(f);
    if (fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "zvxinfo: cannot read %s\n", argv[1]);
        fclose(f);
        return 1;
    }
    r = zvx_read_header_ex(f, &vi, &ai, &has_audio, &version);
    zvx_container_state_init(&cstate, version);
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

        /* Stop at the index trailer instead of parsing its bytes. */
        if (frames_end >= 0 && ftell(f) >= frames_end)
            break;
        r = zvx_read_frame_ex(f, &cstate, &type, &frame_no,
                              &payload, &payload_len);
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
            /* v2..v20 payloads carry the frame type in byte
             * 8, v21+ 8-bit RGB in byte 0 (flags bit 0 =
             * predicted); v1 frames are all keyframes.
             * HDR/alpha payloads are the v3 codec (byte 8)
             * in container v3 and v26-v28 alike. */
            if ((version >= 21 && vi.bit_depth == 8 &&
                 !vi.has_alpha && payload_len >= 1 &&
                 (payload[0] & 0x01) != 0) ||
                (((version >= 2 && version < 21) ||
                  vi.bit_depth > 8 || vi.has_alpha) &&
                 payload_len >= 9 &&
                 (payload[8] & 0x01) != 0))
                predicted++;
            else
                keyframes++;
        } else {
            audio_frames++;
            audio_bytes += payload_len;
        }
        free(payload);
    }

    index_rc = zvx_read_index(f, &index_entries, &index_count,
                              &index_chapters, &index_nchapters);

    printf("frames: %zu video (%zu keyframes, %zu predicted, "
           "%zu bytes coded), %zu audio (%zu bytes)\n",
           video_frames, keyframes, predicted, video_bytes,
           audio_frames, audio_bytes);
    if (index_rc == 0) {
        size_t i, kkeys = 0;
        for (i = 0; i < index_nchapters; i++)
            printf("chapter %u: %s\n", index_chapters[i].start_frame,
                   index_chapters[i].title);
        for (i = 0; i < index_count; i++) {
            if (index_entries[i].type == 'V' &&
                index_entries[i].keyframe != 0)
                kkeys++;
        }
        printf("index: %zu entries, %zu keyframes\n", index_count,
               kkeys);
    } else if (index_rc == 1) {
        printf("index: none\n");
    } else {
        fprintf(stderr, "zvxinfo: corrupt index\n");
        fclose(f);
        return 1;
    }
    for (i = 0; i < index_nchapters; i++)
        free(index_chapters[i].title);
    free(index_chapters);
    free(index_entries);
    fclose(f);
    return 0;
}
