/* zvxenc - encode raw video into a .zvx file (v0.4).
 *
 * usage: zvxenc -w <width> -h <height> [-r <fps>] [-a <audio.pcm>
 *               --rate <sample-rate> --channels <n>]
 *               [--keyint <n>] [--no-inter]
 *               [--depth <8|10|12|16>] [--alpha]
 *               [--chapter <frame>:<title>] (repeatable)
 *               -o <out.zvx> <in.raw>
 *
 * The input is packed frames: 3 channels (RGB) or 4 with --alpha,
 * 1 byte per sample at 8-bit, 2 bytes (little-endian uint16) at
 * 10/12/16-bit. The audio file is raw PCM, stored as one audio
 * frame. Frames 0, keyint, 2*keyint, ... are keyframes (default
 * keyint 30); --no-inter encodes every frame as a keyframe.
 * A seek index and the chapters are written after the last frame.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"
#include "../src/index.h"

static void usage(const char *prog)
{
    fprintf(stderr,
        "zvxenc %s - ZVX lossless video encoder\n"
        "usage: %s -w <width> -h <height> [-r <fps>] [-a <audio.pcm>\n"
        "               --rate <sample-rate> --channels <n>]\n"
        "               [--keyint <n>] [--no-inter]\n"
        "               [--depth <8|10|12|16>] [--alpha]\n"
        "               [--chapter <frame>:<title>]\n"
        "               -o <out.zvx> <in.raw>\n",
        zvx_version_string(), prog);
}

static uint8_t *read_whole_file(const char *path, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    size_t len, got;

    if (f == NULL)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    len = (size_t)ftell(f);
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc(len > 0 ? len : 1);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    got = fread(buf, 1, len, f);
    fclose(f);
    if (got != len) {
        free(buf);
        return NULL;
    }
    *len_out = len;
    return buf;
}

int main(int argc, char **argv)
{
    uint32_t width = 0, height = 0, fps = 30;
    uint32_t rate = 0, keyint = 30;
    int channels = 0, bit_depth = 8, has_alpha = 0;
    const char *audio_path = NULL;
    const char *out_path = NULL;
    const char *in_path = NULL;
    zvx_video_info vi;
    zvx_audio_info ai;
    zvx_encoder *enc;
    uint8_t *raw = NULL, *coded = NULL, *pcm = NULL;
    size_t raw_len = 0, pcm_len = 0, frame_bytes, max_coded;
    size_t frames, i;
    size_t total_out = 0;
    size_t keyframes = 0, predicted = 0, key_bytes = 0, pred_bytes = 0;
    zvx_container_state cstate;
    zvx_chapter *chapters = NULL;
    size_t nchapters = 0, chapters_cap = 0;
    zvx_index_entry *index_entries = NULL;
    size_t nindex = 0;
    uint16_t *planes[4] = { NULL, NULL, NULL, NULL };
    FILE *out = NULL;
    int rc = 1, r;

    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxenc %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0) {
        usage(argv[0]);
        return 0;
    }

    for (i = 1; i < (size_t)argc; i++) {
        if (strcmp(argv[i], "-w") == 0 && i + 1 < (size_t)argc)
            width = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "-h") == 0 && i + 1 < (size_t)argc)
            height = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "-r") == 0 && i + 1 < (size_t)argc)
            fps = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "-a") == 0 && i + 1 < (size_t)argc)
            audio_path = argv[++i];
        else if (strcmp(argv[i], "--rate") == 0 && i + 1 < (size_t)argc)
            rate = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--channels") == 0 && i + 1 < (size_t)argc)
            channels = atoi(argv[++i]);
        else if (strcmp(argv[i], "--keyint") == 0 && i + 1 < (size_t)argc)
            keyint = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--no-inter") == 0)
            keyint = 1;
        else if (strcmp(argv[i], "--depth") == 0 && i + 1 < (size_t)argc) {
            bit_depth = atoi(argv[++i]);
            if (bit_depth != 8 && bit_depth != 10 &&
                bit_depth != 12 && bit_depth != 16) {
                fprintf(stderr,
                        "zvxenc: --depth must be 8, 10, 12 or 16\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--alpha") == 0)
            has_alpha = 1;
        else if (strcmp(argv[i], "--chapter") == 0 && i + 1 < (size_t)argc) {
            const char *spec = argv[++i];
            char *colon = strchr(spec, ':');
            char *end = NULL;
            long fno;
            if (colon == NULL || colon == spec || colon[1] == '\0') {
                fprintf(stderr,
                        "zvxenc: --chapter needs <frame>:<title>\n");
                return 1;
            }
            fno = strtol(spec, &end, 10);
            if (end != colon || fno < 0) {
                fprintf(stderr,
                        "zvxenc: bad chapter frame number in '%s'\n", spec);
                return 1;
            }
            if (nchapters == chapters_cap) {
                size_t ncap = chapters_cap > 0 ? chapters_cap * 2 : 4;
                zvx_chapter *nc = (zvx_chapter *)realloc(
                    chapters, ncap * sizeof(*nc));
                if (nc == NULL) {
                    fprintf(stderr, "zvxenc: out of memory\n");
                    return 1;
                }
                chapters = nc;
                chapters_cap = ncap;
            }
            chapters[nchapters].start_frame = (uint32_t)fno;
            chapters[nchapters].title = (char *)malloc(
                strlen(colon + 1) + 1);
            if (chapters[nchapters].title == NULL) {
                fprintf(stderr, "zvxenc: out of memory\n");
                return 1;
            }
            strcpy(chapters[nchapters].title, colon + 1);
            nchapters++;
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < (size_t)argc)
            out_path = argv[++i];
        else if (argv[i][0] != '-')
            in_path = argv[i];
        else {
            fprintf(stderr, "zvxenc: unknown option %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }
    if (width == 0 || height == 0 || out_path == NULL || in_path == NULL) {
        usage(argv[0]);
        return 1;
    }
    if (audio_path != NULL && (rate == 0 || channels <= 0)) {
        fprintf(stderr, "zvxenc: audio needs --rate and --channels\n");
        return 1;
    }
    if (keyint == 0)
        keyint = 1;

    memset(&vi, 0, sizeof(vi));
    vi.width = width;
    vi.height = height;
    vi.fps_num = fps;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = (uint8_t)bit_depth;
    vi.transfer = ZVX_TRANSFER_SDR;
    vi.has_alpha = (uint8_t)has_alpha;

    memset(&ai, 0, sizeof(ai));
    if (audio_path != NULL) {
        ai.sample_rate = rate;
        ai.channels = (uint16_t)channels;
        ai.bits_per_sample = 16;
    }

    enc = zvx_encoder_create(&vi, audio_path != NULL ? &ai : NULL);
    if (enc == NULL) {
        fprintf(stderr, "zvxenc: bad video parameters\n");
        return 1;
    }

    raw = read_whole_file(in_path, &raw_len);
    if (raw == NULL) {
        fprintf(stderr, "zvxenc: cannot read %s\n", in_path);
        goto done;
    }
    frame_bytes = (size_t)width * height * (size_t)(has_alpha ? 4 : 3) *
                  (size_t)(bit_depth == 8 ? 1 : 2);
    if (raw_len == 0 || raw_len % frame_bytes != 0) {
        fprintf(stderr, "zvxenc: %s size is not a whole number of frames\n",
                in_path);
        goto done;
    }
    frames = raw_len / frame_bytes;

    for (i = 0; i < nchapters; i++) {
        if (chapters[i].start_frame >= frames) {
            fprintf(stderr,
                    "zvxenc: chapter at frame %u is past the last "
                    "frame (%zu)\n",
                    chapters[i].start_frame, frames - 1);
            goto done;
        }
    }

    if (audio_path != NULL) {
        pcm = read_whole_file(audio_path, &pcm_len);
        if (pcm == NULL) {
            fprintf(stderr, "zvxenc: cannot read %s\n", audio_path);
            goto done;
        }
    }

    /* wb+: the v24 index writer peeks the header back to
     * learn where the frame region starts. */
    out = fopen(out_path, "wb+");
    if (out == NULL) {
        fprintf(stderr, "zvxenc: cannot write %s\n", out_path);
        goto done;
    }
    /* Container v38 when the stream has audio (coded audio
     * payload v12, every video type); video-only stays
     * byte-identical v32 (8-bit RGB) / v3 (HDR/alpha). */
    zvx_container_state_init(
        &cstate, zvx_container_version_for_stream(
                     &vi, audio_path != NULL ? &ai : NULL));
    r = zvx_write_header_ex(out, &vi,
                            audio_path != NULL ? &ai : NULL,
                            cstate.version);
    if (r != ZVX_OK) {
        fprintf(stderr, "zvxenc: cannot write header\n");
        goto done;
    }

    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    index_entries = (zvx_index_entry *)malloc(
        (frames + pcm_len / 8192 + 2) * sizeof(*index_entries));
    planes[0] = (uint16_t *)malloc((size_t)width * height * sizeof(uint16_t));
    planes[1] = (uint16_t *)malloc((size_t)width * height * sizeof(uint16_t));
    planes[2] = (uint16_t *)malloc((size_t)width * height * sizeof(uint16_t));
    if (has_alpha)
        planes[3] = (uint16_t *)malloc((size_t)width * height *
                                       sizeof(uint16_t));
    if (coded == NULL || index_entries == NULL || planes[0] == NULL ||
        planes[1] == NULL || planes[2] == NULL ||
        (has_alpha && planes[3] == NULL)) {
        fprintf(stderr, "zvxenc: out of memory\n");
        goto done;
    }

    {
        long hdr_end = ftell(out);
        total_out = hdr_end > 0 ? (size_t)hdr_end : 0;
    }
    for (i = 0; i < frames; i++) {
            const uint8_t *src = raw + i * frame_bytes;
            zvx_frame frame;
            size_t out_len = 0;
            uint32_t x, y;
            int is_key = (i % keyint == 0);
            int nch = has_alpha ? 4 : 3;
            int sb = bit_depth == 8 ? 1 : 2;

            /* Packed samples -> planar. */
            for (y = 0; y < height; y++) {
                for (x = 0; x < width; x++) {
                    size_t s = ((size_t)y * width + x) * (size_t)nch *
                               (size_t)sb;
                    size_t d = (size_t)y * width + x;
                    int ch;
                    for (ch = 0; ch < nch; ch++) {
                        planes[ch][d] =
                            sb == 1
                                ? src[s + (size_t)ch]
                                : (uint16_t)(src[s + (size_t)ch * 2] |
                                             ((uint16_t)src[s + (size_t)ch * 2 +
                                                           1]
                                              << 8));
                    }
                }
            }
            memset(&frame, 0, sizeof(frame));
            frame.width = width;
            frame.height = height;
            frame.planes[0] = planes[0];
            frame.planes[1] = planes[1];
            frame.planes[2] = planes[2];
            frame.planes[3] = has_alpha ? planes[3] : NULL;
            frame.stride[0] = frame.stride[1] = frame.stride[2] =
                frame.stride[3] = width;

            r = is_key
                    ? zvx_encode_keyframe(enc, &frame, coded, max_coded,
                                          &out_len)
                    : zvx_encode_frame(enc, &frame, coded, max_coded,
                                       &out_len);
            if (r != ZVX_OK) {
                fprintf(stderr, "zvxenc: frame %zu failed (%d)\n", i, r);
                goto done;
            }
            /* v0.38 keyframe flip: a requested predicted
             * frame with (near-)all-intra decisions may be
             * coded as a keyframe. Mark the index (and the
             * stats) from the coded frame flag byte (v21
             * 8-bit RGB payload: u8 flags first, bit 0 =
             * predicted) so seeking can start at flipped
             * frames. HDR/alpha (v3 codec) never flips. */
            if (bit_depth == 8 && !has_alpha && out_len > 0)
                is_key = (coded[0] & 0x01) == 0;
            {
                long off = ftell(out);
                if (off < 0) {
                    fprintf(stderr,
                            "zvxenc: cannot tell output position\n");
                    goto done;
                }
                index_entries[nindex].frame_no = (uint32_t)i;
                index_entries[nindex].offset = (uint64_t)off;
                index_entries[nindex].payload_len = (uint32_t)out_len;
                index_entries[nindex].type = 'V';
                index_entries[nindex].keyframe = is_key ? 1 : 0;
                index_entries[nindex].coded = 0;
                nindex++;
            }
            r = zvx_write_frame_header_ex(out, &cstate, 'V',
                                          (uint32_t)i,
                                          (uint32_t)out_len);
            if (r != ZVX_OK ||
                fwrite(coded, 1, out_len, out) != out_len) {
                fprintf(stderr, "zvxenc: cannot write frame %zu\n", i);
                goto done;
            }
            total_out += out_len; /* header bytes counted at end */
            if (is_key) {
                keyframes++;
                key_bytes += out_len;
            } else {
                predicted++;
                pred_bytes += out_len;
            }
    }

    if (pcm != NULL && cstate.version >= 26) {
        /* Coded audio (v38): 16384 samples per channel per
         * frame, exact-choice coded vs PCM per frame. The
         * segmented-Rice mode refreshes predictors inside
         * the frame, so large frames no longer lose the
         * per-block predictor fit. */
        size_t chunk = 16384u * (size_t)ai.channels *
                       (size_t)(ai.bits_per_sample / 8);
        size_t done_pcm = 0;
        uint32_t aframe = 0;
        while (done_pcm < pcm_len) {
            size_t m = pcm_len - done_pcm < chunk
                           ? pcm_len - done_pcm
                           : chunk;
            long off = ftell(out);
            int coded = 0;
            uint32_t payload_len = 0;
            if (off < 0) {
                fprintf(stderr,
                        "zvxenc: cannot tell output position\n");
                goto done;
            }
            r = zvx_write_audio_frame(out, &cstate, &ai, aframe,
                                      pcm + done_pcm, m, &coded,
                                      &payload_len);
            if (r != ZVX_OK) {
                fprintf(stderr,
                        "zvxenc: cannot write audio frame\n");
                goto done;
            }
            index_entries[nindex].frame_no = aframe;
            index_entries[nindex].offset = (uint64_t)off;
            index_entries[nindex].payload_len = payload_len;
            index_entries[nindex].type = 'A';
            index_entries[nindex].keyframe = 0;
            index_entries[nindex].coded = coded ? 1 : 0;
            nindex++;
            total_out += payload_len;
            done_pcm += m;
            aframe++;
        }
    } else if (pcm != NULL) {
        long off = ftell(out);
        if (off < 0) {
            fprintf(stderr, "zvxenc: cannot tell output position\n");
            goto done;
        }
        index_entries[nindex].frame_no = 0;
        index_entries[nindex].offset = (uint64_t)off;
        index_entries[nindex].payload_len = (uint32_t)pcm_len;
        index_entries[nindex].type = 'A';
        index_entries[nindex].keyframe = 0;
        index_entries[nindex].coded = 0;
        nindex++;
        r = zvx_write_frame_header_ex(out, &cstate, 'A', 0,
                                      (uint32_t)pcm_len);
        if (r != ZVX_OK ||
            fwrite(pcm, 1, pcm_len, out) != pcm_len) {
            fprintf(stderr, "zvxenc: cannot write audio frame\n");
            goto done;
        }
        total_out += pcm_len;
    }

    r = zvx_write_index_ex(out, index_entries, nindex, chapters,
                           nchapters, cstate.version);
    if (r < 0) {
        fprintf(stderr, "zvxenc: cannot write index\n");
        goto done;
    }
    if (r == 1)
        printf("index: legacy form (entries not compactable)\n");
    {
        long end = ftell(out);
        if (end >= 0)
            total_out = (size_t)end;
    }
    printf("index: %zu entries, %zu chapters\n", nindex, nchapters);

    printf("encoded %zu frame(s) (%zu keyframes, %zu predicted), "
           "%zu bytes in, %zu bytes out (%.1f%%)\n",
           frames, keyframes, predicted, raw_len + pcm_len,
           total_out,
           raw_len + pcm_len > 0
               ? 100.0 * (double)total_out / (double)(raw_len + pcm_len)
               : 0.0);
    if (predicted > 0)
        printf("keyframe avg %zu bytes, predicted avg %zu bytes\n",
               keyframes > 0 ? key_bytes / keyframes : 0,
               pred_bytes / predicted);
    rc = 0;

done:
    if (out != NULL)
        fclose(out);
    if (rc != 0 && out_path != NULL)
        remove(out_path);
    free(raw);
    free(coded);
    free(pcm);
    free(index_entries);
    for (i = 0; i < nchapters; i++)
        free(chapters[i].title);
    free(chapters);
    free(planes[0]);
    free(planes[1]);
    free(planes[2]);
    free(planes[3]);
    zvx_encoder_destroy(enc);
    return rc;
}
