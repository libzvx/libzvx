/* codec24.c - v24 payload codec (container v30): codec23.c
 * compiled with the adaptive-sign paths enabled and the
 * public entry points renamed. See codec24.h. */
#include "codec24.h"

#define ZVX_CODEC24 1
#define zvx_codec23_encode_frame zvx_codec24_encode_frame
#define zvx_codec23_encode_frame_hint zvx_codec24_encode_frame_hint
#define zvx_codec23_max_size zvx_codec24_max_size
#define zvx_codec23_decode_frame zvx_codec24_decode_frame
#include "codec23.c"
