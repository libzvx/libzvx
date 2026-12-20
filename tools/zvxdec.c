/* zvxdec - decode a .zvx file back to raw video (v0.4).
 *
 * usage: zvxdec [-o <out.raw>] [-a <out.pcm>] [--seek <N>] <in.zvx>
 *
 * Video frames are written in the same packed format the encoder
 * took: 3 channels (RGB) or 4 with alpha, 1 byte per sample at
 * 8-bit, 2 bytes (little-endian uint16) at 10/12/16-bit. Audio,
 * when present, is written as raw PCM (only when -a is given).
 * With --seek N, only frame N is written: the decoder jumps to
 * the keyframe at or before N (via the file index) and decodes
 * forward, discarding the frames before N.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"
#include "../src/index.h"

static char *default_out_path(const char *in, const char *ext)
{
    size_t n = strlen(in);
    char *out = (char *)malloc(n + 8);
    if (out == NULL)
        return NULL;
    strcpy(out, in);
    if (n > 4 && strcmp(in + n - 4, ".zvx") == 0)
        strcpy(out + n - 4, ext);
    else
        strcat(out, ext);
    return out;
}

/* Planar 16-bit planes -> packed samples (3 or 4 channels,
 * 1 or 2 bytes per sample). */
static void pack_frame_out(uint16_t *const *planes, uint32_t w,
                           uint32_t h, int nch, int sb, uint8_t *out)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = ((size_t)y * w + x) * (size_t)nch * (size_t)sb;
            size_t s = (size_t)y * w + x;
            int ch;
            for (ch = 0; ch < nch; ch++) {
                uint16_t v = planes[ch][s];
                if (sb == 1) {
                    out[d + (size_t)ch] = (uint8_t)(v & 0xffu);
                } else {
                    out[d + (size_t)ch * 2] = (uint8_t)(v & 0xffu);
                    out[d + (size_t)ch * 2 + 1] =
                        (uint8_t)((v >> 8) & 0xffu);
                }
            }
        }
    }
}

int main(int argc, char **argv)
{
    const char *out_path = NULL;
    const char *pcm_path = NULL;
    const char *in_path = NULL;
    char *owned_out = NULL;
    FILE *in = NULL, *out = NULL, *pcm_out = NULL;
    zvx_video_info vi;
    zvx_audio_info ai = { 0, 0, 0 };
    zvx_decoder *dec = NULL;
    uint16_t *planes[4] = { NULL, NULL, NULL, NULL };
    int has_audio = 0, version = 2, r, rc = 1;
    size_t i, frames = 0, audio_bytes = 0, total_in = 0;
    long seek_frame = -1, frames_end = -1;
    int found_target = 0;
    int nch, sb;
    size_t frame_bytes;
    zvx_container_state cstate;
    zvx_index_entry *index_entries = NULL;
    size_t index_count = 0;
    zvx_chapter *index_chapters = NULL;
    size_t index_nchapters = 0;

    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxdec %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0) {
        fprintf(stderr,
            "usage: %s [-o <out.raw>] [-a <out.pcm>] [--seek <N>] <in.zvx>\n",
            argv[0]);
        return 0;
    }

    for (i = 1; i < (size_t)argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < (size_t)argc)
            out_path = argv[++i];
        else if (strcmp(argv[i], "-a") == 0 && i + 1 < (size_t)argc)
            pcm_path = argv[++i];
        else if (strcmp(argv[i], "--seek") == 0 && i + 1 < (size_t)argc) {
            char *end = NULL;
            seek_frame = strtol(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || seek_frame < 0) {
                fprintf(stderr,
                        "zvxdec: --seek needs a non-negative frame "
                        "number\n");
                return 1;
            }
        } else if (argv[i][0] != '-')
            in_path = argv[i];
        else {
            fprintf(stderr, "zvxdec: unknown option %s\n", argv[i]);
            return 1;
        }
    }
    if (in_path == NULL) {
        fprintf(stderr,
                "usage: %s [-o <out.raw>] [-a <out.pcm>] [--seek <N>] "
                "<in.zvx>\n",
                argv[0]);
        return 1;
    }
    if (out_path == NULL) {
        owned_out = default_out_path(in_path, ".raw");
        out_path = owned_out;
    }

    in = fopen(in_path, "rb");
    if (in == NULL) {
        fprintf(stderr, "zvxdec: cannot open %s\n", in_path);
        goto done;
    }
    /* Where the frame data ends (start of the index trailer), or -1
     * when the file has no index. The file position is restored. */
    frames_end = zvx_index_frames_end(in);
    if (fseek(in, 0, SEEK_SET) != 0) {
        fprintf(stderr, "zvxdec: cannot read %s\n", in_path);
        goto done;
    }
    r = zvx_read_header_ex(in, &vi, &ai, &has_audio, &version);
    zvx_container_state_init(&cstate, version);
    if (r != ZVX_OK) {
        fprintf(stderr, "zvxdec: bad header in %s (%d)\n", in_path, r);
        goto done;
    }
    if (vi.color != ZVX_COLOR_RGB) {
        fprintf(stderr, "zvxdec: only RGB video is supported\n");
        goto done;
    }
    nch = vi.has_alpha ? 4 : 3;
    sb = vi.bit_depth == 8 ? 1 : 2;
    frame_bytes = (size_t)vi.width * vi.height * (size_t)nch *
                  (size_t)sb;

    out = fopen(out_path, "wb");
    if (out == NULL) {
        fprintf(stderr, "zvxdec: cannot write %s\n", out_path);
        goto done;
    }
    if (has_audio && pcm_path != NULL) {
        pcm_out = fopen(pcm_path, "wb");
        if (pcm_out == NULL) {
            fprintf(stderr, "zvxdec: cannot write %s\n", pcm_path);
            goto done;
        }
    }

    dec = zvx_decoder_create();
    if (dec != NULL) {
        /* v26-v31 HDR/alpha payloads are the v3 codec;
         * their 8-bit RGB payloads are the v23 (v26-v29)
         * or v24 (v30/v31) codec, dispatched from the
         * header descriptors. */
        zvx_decoder_set_container_version(dec, version);
        zvx_decoder_set_video_info(dec, &vi);
    }
    planes[0] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                   sizeof(uint16_t));
    planes[1] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                   sizeof(uint16_t));
    planes[2] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                   sizeof(uint16_t));
    if (vi.has_alpha)
        planes[3] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                       sizeof(uint16_t));
    if (dec == NULL || planes[0] == NULL || planes[1] == NULL ||
        planes[2] == NULL || (vi.has_alpha && planes[3] == NULL)) {
        fprintf(stderr, "zvxdec: out of memory\n");
        goto done;
    }

    if (seek_frame >= 0) {
        size_t kpos;
        int irc = zvx_read_index(in, &index_entries, &index_count,
                                 &index_chapters, &index_nchapters);
        if (irc == 1) {
            fprintf(stderr,
                    "zvxdec: file has no index; encode with v0.4 or "
                    "later\n");
            goto done;
        }
        if (irc != 0) {
            fprintf(stderr, "zvxdec: corrupt index\n");
            goto done;
        }
        if (zvx_index_find_keyframe(index_entries, index_count,
                                    (uint32_t)seek_frame, &kpos) != 0) {
            fprintf(stderr,
                    "zvxdec: no keyframe at or before frame %ld\n",
                    seek_frame);
            goto done;
        }
        if (fseek(in, (long)index_entries[kpos].offset, SEEK_SET) != 0) {
            fprintf(stderr, "zvxdec: cannot seek to keyframe\n");
            goto done;
        }
        /* v23/v24 frame numbers are implicit: resume counting from
         * the index entry landed on (audio: one past the last
         * audio entry before it). */
        cstate.next_video_frame_no = index_entries[kpos].frame_no;
        cstate.next_audio_frame_no = 0;
        for (i = 0; i < kpos; i++) {
            if (index_entries[i].type == 'A')
                cstate.next_audio_frame_no =
                    index_entries[i].frame_no + 1;
        }
    }

    for (;;) {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;

        /* Stop at the index trailer instead of parsing its bytes. */
        if (frames_end >= 0 && ftell(in) >= frames_end)
            break;
        r = zvx_read_frame_ex(in, &cstate, &type, &frame_no,
                              &payload, &payload_len);
        if (r == ZVX_ERR_EOF)
            break;
        if (r != ZVX_OK) {
            fprintf(stderr, "zvxdec: corrupt frame (%d)\n", r);
            free(payload);
            goto done;
        }
        total_in += payload_len;
        if (type == 'V') {
            zvx_frame frame;
            uint8_t *packed;

            memset(&frame, 0, sizeof(frame));
            frame.width = vi.width;
            frame.height = vi.height;
            frame.planes[0] = planes[0];
            frame.planes[1] = planes[1];
            frame.planes[2] = planes[2];
            frame.planes[3] = vi.has_alpha ? planes[3] : NULL;
            frame.stride[0] = frame.stride[1] = frame.stride[2] =
                frame.stride[3] = vi.width;
            r = zvx_decode_frame(dec, payload, payload_len, &frame);
            if (r != ZVX_OK) {
                fprintf(stderr, "zvxdec: frame %u failed to decode (%d)\n",
                        frame_no, r);
                free(payload);
                goto done;
            }
            /* Planar -> packed samples. */
            packed = (uint8_t *)malloc(frame_bytes);
            if (packed == NULL) {
                fprintf(stderr, "zvxdec: out of memory\n");
                free(payload);
                goto done;
            }
            pack_frame_out(planes, vi.width, vi.height, nch, sb,
                           packed);
            if (seek_frame >= 0) {
                /* Decoded for the reference chain; write only the
                 * target frame. */
                if (frame_no > (uint32_t)seek_frame) {
                    fprintf(stderr, "zvxdec: frame %ld not found\n",
                            seek_frame);
                    free(packed);
                    free(payload);
                    goto done;
                }
                if (frame_no == (uint32_t)seek_frame) {
                    if (fwrite(packed, 1, frame_bytes, out) !=
                        frame_bytes) {
                        fprintf(stderr, "zvxdec: cannot write output\n");
                        free(packed);
                        free(payload);
                        goto done;
                    }
                    free(packed);
                    free(payload);
                    found_target = 1;
                    break;
                }
                free(packed);
            } else {
                if (fwrite(packed, 1, frame_bytes, out) != frame_bytes) {
                    fprintf(stderr, "zvxdec: cannot write output\n");
                    free(packed);
                    free(payload);
                    goto done;
                }
                free(packed);
                frames++;
            }
        } else if (type == 'A' && seek_frame < 0) {
            if (cstate.last_audio_coded && !has_audio) {
                fprintf(stderr,
                        "zvxdec: coded audio without audio header\n");
                free(payload);
                goto done;
            }
            if (cstate.last_audio_coded) {
                size_t pcm_len = 0;
                uint8_t *pcm = NULL;
                if (zvx_decode_audio_payload(payload, payload_len,
                                             &ai, NULL, 0,
                                             &pcm_len) != ZVX_OK ||
                    (pcm = (uint8_t *)malloc(pcm_len)) == NULL ||
                    zvx_decode_audio_payload(payload, payload_len,
                                             &ai, pcm, pcm_len,
                                             &pcm_len) != ZVX_OK) {
                    fprintf(stderr,
                            "zvxdec: corrupt coded audio\n");
                    free(pcm);
                    free(payload);
                    goto done;
                }
                audio_bytes += pcm_len;
                if (pcm_out != NULL &&
                    fwrite(pcm, 1, pcm_len, pcm_out) != pcm_len) {
                    fprintf(stderr,
                            "zvxdec: cannot write audio output\n");
                    free(pcm);
                    free(payload);
                    goto done;
                }
                free(pcm);
            } else {
                audio_bytes += payload_len;
                if (pcm_out != NULL &&
                    fwrite(payload, 1, payload_len, pcm_out) !=
                        payload_len) {
                    fprintf(stderr,
                            "zvxdec: cannot write audio output\n");
                    free(payload);
                    goto done;
                }
            }
        }
        free(payload);
    }

    if (seek_frame >= 0) {
        if (!found_target) {
            fprintf(stderr, "zvxdec: frame %ld not found\n", seek_frame);
            goto done;
        }
        printf("decoded frame %ld\n", seek_frame);
    } else {
        printf("decoded %zu frame(s), %zu video bytes, %zu audio "
               "byte(s)\n",
               frames, frame_bytes * frames, audio_bytes);
    }
    rc = 0;

done:
    if (in != NULL)
        fclose(in);
    if (out != NULL)
        fclose(out);
    if (pcm_out != NULL)
        fclose(pcm_out);
    free(owned_out);
    free(index_entries);
    for (i = 0; i < index_nchapters; i++)
        free(index_chapters[i].title);
    free(index_chapters);
    free(planes[0]);
    free(planes[1]);
    free(planes[2]);
    free(planes[3]);
    zvx_decoder_destroy(dec);
    return rc;
}
