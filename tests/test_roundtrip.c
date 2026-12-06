/* test_roundtrip.c - bit-exact round-trip test (skeleton v0.1).
 *
 * The real test (encode -> decode -> byte-compare) lands with the
 * codec in v0.2. For now it checks the pieces that already exist:
 * version string and magic-byte validation.
 */
#include <stdio.h>
#include <string.h>

#include "zvx/zvx.h"

static int failures = 0;

#define CHECK(cond, name) do { \
    if (cond) { printf("PASS %s\n", name); } \
    else { printf("FAIL %s\n", name); failures++; } \
} while (0)

int main(void)
{
    const uint8_t good[4] = { 'Z', 'V', 'X', '1' };
    const uint8_t bad[4] = { 'M', 'P', '4', ' ' };
    zvx_video_info vi;
    zvx_encoder *enc;

    CHECK(strcmp(zvx_version_string(), "0.1.0") == 0,
          "version string is 0.1.0");
    CHECK(zvx_check_magic(good, 4) == ZVX_OK,
          "good magic accepted");
    CHECK(zvx_check_magic(bad, 4) == ZVX_ERR_BAD_MAGIC,
          "bad magic rejected");
    CHECK(zvx_check_magic(good, 3) == ZVX_ERR_BAD_PARAM,
          "short input rejected");

    memset(&vi, 0, sizeof(vi));
    vi.width = 1920;
    vi.height = 1080;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_YCBCR444;
    vi.bit_depth = 8;
    vi.transfer = ZVX_TRANSFER_SDR;
    enc = zvx_encoder_create(&vi, NULL);
    CHECK(enc != NULL, "encoder context created");
    if (enc != NULL) {
        size_t out_len = 0;
        CHECK(zvx_encode_frame(enc, NULL, NULL, 0, &out_len)
              == ZVX_ERR_NOT_IMPLEMENTED,
              "encode reports not-implemented (v0.2)");
        zvx_encoder_destroy(enc);
    }

    if (failures == 0) {
        printf("all tests passed\n");
        return 0;
    }
    printf("%d test(s) failed\n", failures);
    return 1;
}
