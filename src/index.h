/* index.h - seek index + chapters for ZVX files (v0.4, container v2).
 *
 * File trailer layout (SPEC.md §3.4/§3.5):
 *   [ frames ... ][ metadata (only if chapters exist) ][ index ][ footer ]
 * Footer (16 bytes, the last bytes of the file):
 *   "ZVXI", u32 index_offset, u32 index_count, u32 metadata_offset (0 = none)
 * Index (at index_offset): u32 count, then count x 20-byte entries:
 *   u32 frame_no, u64 offset, u32 payload_len, u8 type, u8 keyframe,
 *   u16 reserved
 * Metadata (at metadata_offset): u32 chapter_count, then per chapter:
 *   u32 start_frame, u16 title_len, title bytes (UTF-8, no NUL)
 *
 * Standalone: only stdio/stdlib/string/stdint. No libzvx headers.
 */
#ifndef ZVX_INDEX_H
#define ZVX_INDEX_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint32_t frame_no;
    uint64_t offset; /* absolute offset of the frame's 12-byte header */
    uint32_t payload_len;
    uint8_t type;    /* 'V' (0x56) or 'A' (0x41) */
    uint8_t keyframe; /* 1 or 0; audio frames are 0 */
} zvx_index_entry;

typedef struct {
    uint32_t start_frame;
    char *title; /* malloc'd, caller frees */
} zvx_chapter;

/* Write metadata (when nchapters > 0), then the index, then the
 * footer, at the current file position (end of the frames).
 * Returns 0 on success, -1 on I/O error or implausible input. */
int zvx_write_index(FILE *f, const zvx_index_entry *entries, size_t count,
                    const zvx_chapter *chapters, size_t nchapters);

/* Read the footer, index and metadata. On success fills the outputs
 * (caller frees the entries array and each chapter title plus the
 * chapters array). Returns 0 = index present, 1 = no index in this
 * file (not an error), -1 = corrupt. */
int zvx_read_index(FILE *f, zvx_index_entry **entries_out,
                   size_t *count_out, zvx_chapter **chapters_out,
                   size_t *nchapters_out);

/* Position of the last VIDEO keyframe entry with frame_no <= the
 * target. Returns 0 on success, -1 when there is none. */
int zvx_index_find_keyframe(const zvx_index_entry *entries, size_t count,
                            uint32_t frame_no, size_t *pos_out);

/* Offset where frame data ends (start of the metadata/index trailer),
 * or -1 when the file has no footer. Lets sequential readers stop
 * cleanly at the last frame instead of parsing trailer bytes. */
long zvx_index_frames_end(FILE *f);

#endif /* ZVX_INDEX_H */
