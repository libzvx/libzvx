/* codec25.c - v25 payload codec (container v32): codec23.c
 * compiled with the adaptive-sign and adaptive-flag paths
 * enabled and the public entry points renamed. See
 * codec25.h. */
#include "codec25.h"

#define ZVX_CODEC24 1
#define ZVX_CODEC25 1
#define zvx_codec23_encode_frame zvx_codec25_encode_frame
#define zvx_codec23_encode_frame_hint zvx_codec25_encode_frame_hint
#define zvx_codec23_max_size zvx_codec25_max_size
#define zvx_codec23_decode_frame zvx_codec25_decode_frame
#include "codec23.c"
