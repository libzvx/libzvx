/* zvxdec - decode a .zvx file back to raw video (v0.2).
 *
 * usage: zvxdec [-o <out.raw>] [-a <out.pcm>] <in.zvx>
 *
 * Video frames are written as packed RGB24. Audio, when present,
 * is written as raw PCM (only when -a is given).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"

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

int main(int argc, char **argv)
{
    const char *out_path = NULL;
    const char *pcm_path = NULL;
    const char *in_path = NULL;
    char *owned_out = NULL;
    FILE *in = NULL, *out = NULL, *pcm_out = NULL;
    zvx_video_info vi;
    zvx_audio_info ai;
    zvx_decoder *dec = NULL;
    uint16_t *planes[3] = { NULL, NULL, NULL };
    int has_audio = 0, version = 2, r, rc = 1;
    size_t i, frames = 0, audio_bytes = 0, total_in = 0;

    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxdec %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0) {
        fprintf(stderr,
            "usage: %s [-o <out.raw>] [-a <out.pcm>] <in.zvx>\n",
            argv[0]);
        return 0;
    }

    for (i = 1; i < (size_t)argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < (size_t)argc)
            out_path = argv[++i];
        else if (strcmp(argv[i], "-a") == 0 && i + 1 < (size_t)argc)
            pcm_path = argv[++i];
        else if (argv[i][0] != '-')
            in_path = argv[i];
        else {
            fprintf(stderr, "zvxdec: unknown option %s\n", argv[i]);
            return 1;
        }
    }
    if (in_path == NULL) {
        fprintf(stderr, "usage: %s [-o <out.raw>] [-a <out.pcm>] <in.zvx>\n",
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
    r = zvx_read_header_ex(in, &vi, &ai, &has_audio, &version);
    if (r != ZVX_OK) {
        fprintf(stderr, "zvxdec: bad header in %s (%d)\n", in_path, r);
        goto done;
    }
    if (vi.color != ZVX_COLOR_RGB || vi.bit_depth != 8) {
        fprintf(stderr, "zvxdec: v0.3 only decodes RGB 8-bit video\n");
        goto done;
    }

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
    if (dec != NULL)
        zvx_decoder_set_container_version(dec, version);
    planes[0] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                   sizeof(uint16_t));
    planes[1] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                   sizeof(uint16_t));
    planes[2] = (uint16_t *)malloc((size_t)vi.width * vi.height *
                                   sizeof(uint16_t));
    if (dec == NULL || planes[0] == NULL || planes[1] == NULL ||
        planes[2] == NULL) {
        fprintf(stderr, "zvxdec: out of memory\n");
        goto done;
    }

    for (;;) {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;

        r = zvx_read_frame(in, &type, &frame_no, &payload, &payload_len);
        if (r == ZVX_ERR_EOF)
            break;
        if (r != ZVX_OK) {
            fprintf(stderr, "zvxdec: corrupt frame (%d)\n", r);
            free(payload);
            goto done;
        }
        total_in += 12 + payload_len;
        if (type == 'V') {
            zvx_frame frame;
            uint8_t *packed;
            uint32_t x, y;

            memset(&frame, 0, sizeof(frame));
            frame.width = vi.width;
            frame.height = vi.height;
            frame.planes[0] = planes[0];
            frame.planes[1] = planes[1];
            frame.planes[2] = planes[2];
            frame.stride[0] = frame.stride[1] = frame.stride[2] =
                vi.width;
            r = zvx_decode_frame(dec, payload, payload_len, &frame);
            if (r != ZVX_OK) {
                fprintf(stderr, "zvxdec: frame %u failed to decode (%d)\n",
                        frame_no, r);
                free(payload);
                goto done;
            }
            /* Planar -> packed RGB24. */
            packed = (uint8_t *)malloc((size_t)vi.width * vi.height * 3);
            if (packed == NULL) {
                fprintf(stderr, "zvxdec: out of memory\n");
                free(payload);
                goto done;
            }
            for (y = 0; y < vi.height; y++) {
                for (x = 0; x < vi.width; x++) {
                    size_t d = ((size_t)y * vi.width + x) * 3;
                    size_t s = (size_t)y * vi.width + x;
                    packed[d + 0] = (uint8_t)(planes[0][s] & 0xffu);
                    packed[d + 1] = (uint8_t)(planes[1][s] & 0xffu);
                    packed[d + 2] = (uint8_t)(planes[2][s] & 0xffu);
                }
            }
            if (fwrite(packed, 1, (size_t)vi.width * vi.height * 3, out) !=
                (size_t)vi.width * vi.height * 3) {
                fprintf(stderr, "zvxdec: cannot write output\n");
                free(packed);
                free(payload);
                goto done;
            }
            free(packed);
            frames++;
        } else if (type == 'A') {
            audio_bytes += payload_len;
            if (pcm_out != NULL &&
                fwrite(payload, 1, payload_len, pcm_out) != payload_len) {
                fprintf(stderr, "zvxdec: cannot write audio output\n");
                free(payload);
                goto done;
            }
        }
        free(payload);
    }

    printf("decoded %zu frame(s), %zu video bytes, %zu audio byte(s)\n",
           frames, (size_t)vi.width * vi.height * 3 * frames, audio_bytes);
    rc = 0;

done:
    if (in != NULL)
        fclose(in);
    if (out != NULL)
        fclose(out);
    if (pcm_out != NULL)
        fclose(pcm_out);
    free(owned_out);
    free(planes[0]);
    free(planes[1]);
    free(planes[2]);
    zvx_decoder_destroy(dec);
    return rc;
}
