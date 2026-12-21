/* index.h - seek index + chapters for ZVX files (v0.4, container v2;
 * compact index for container v23, packed index/footer
 * for v24-v32).
 *
 * File trailer layout (SPEC.md section 3.4/3.5):
 *   [ frames ... ][ metadata (only if chapters exist) ][ index ][ footer ]
 * Legacy footer (16 bytes, the last bytes of the file):
 *   magic, u32 index_offset, u32 index_count, u32 metadata_offset
 *   (0 = none). The magic is "ZVXI" for the legacy index and
 *   "ZVXJ" for the compact (container v23) index.
 * Legacy index (at index_offset): u32 count, then count x 20-byte
 * entries: u32 frame_no, u64 offset, u32 payload_len, u8 type,
 * u8 keyframe, u16 reserved.
 * Compact index (container v23 only): count entries with no count
 * field (the footer carries it), each:
 *   uvarint offset_delta (from the previous entry's offset; the
 *     first entry's delta is its absolute offset),
 *   u8 flags: bit 0 type (0 video, 1 audio), bit 1 keyframe,
 *     bit 2 explicit frame_no follows, bits 3..7 reserved (0),
 *   [uvarint frame_no] (only when bit 2 is set).
 * Packed index (container v24-v32): entries tile the frame region
 * exactly (first entry at the first frame, each next entry where
 * the previous frame ended, last entry ending at the trailer),
 * each:
 *   uvarint (offset_delta << 3) | flags (flags as above; the
 *     first entry's delta is from the frame-region start, so 0;
 *     a v25-v32 coded audio frame is explicit in the index and its
 *     header frame number carries bit 31, which the reader
 *     cross-checks and reports as entry.coded),
 *   [uvarint frame_no] (only when flags bit 2 is set).
 * Packed footer (container v24-v32, the last bytes of the file):
 *   uvarint metadata_len, uvarint index_len, u8 tail_len
 * where tail_len is the footer's own length (3..11), so the
 * metadata/index regions are located by counting back from EOF.
 * A v24-v32 file whose entries cannot tile (or whose header cannot
 * be peeked, e.g. a write-only stream) falls back to the legacy
 * ZVXI index/footer, which the reader tells apart by the magic
 * plus exact legacy region bounds; a structurally plausible
 * packed footer whose index/metadata then fails validation is
 * corrupt, while a tail that cannot be a packed footer at all
 * means no index.
 * frame_no is otherwise implicit (video and audio each count up
 * from 0 in entry order, matching the v23/v24 frame headers),
 * and payload_len is read back from the frame header at the
 * entry's offset, which the reader cross-checks (tag, type,
 * frame_no, bounds, non-overlap) before trusting the entry.
 * Metadata: u32 chapter_count, then per chapter:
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
    uint64_t offset; /* absolute offset of the frame header */
    uint32_t payload_len;
    uint8_t type;    /* 'V' (0x56) or 'A' (0x41) */
    uint8_t keyframe; /* 1 or 0; audio frames are 0 */
    uint8_t coded;    /* 1 = coded audio frame (v25-v32) */
} zvx_index_entry;

typedef struct {
    uint32_t start_frame;
    char *title; /* malloc'd, caller frees */
} zvx_chapter;

/* Write metadata (when nchapters > 0), then the legacy index,
 * then the footer, at the current file position (end of the
 * frames). Valid for any container version, including v23-v32
 * (where it is the fallback form). Returns 0 on success, -1 on
 * I/O error or implausible input. */
int zvx_write_index(FILE *f, const zvx_index_entry *entries, size_t count,
                    const zvx_chapter *chapters, size_t nchapters);

/* Like zvx_write_index, but for container_version 23 writes the
 * compact index, and for 24-31 the packed index/footer, when
 * the entries allow it (v23: offsets strictly increasing and
 * non-overlapping inside the frame region; v24-v32: entries tile
 * the frame region exactly). Entries that cannot be
 * represented fall back to the legacy index (still a valid
 * file, just larger). Returns 0 = compact/packed (or legacy,
 * for other container versions) written, 1 = legacy fallback
 * written for a v23-v32 file, -1 on error. When the stream is
 * readable and its header version differs, this fails with -1
 * instead of writing an unreadable trailer; on a write-only
 * stream container_version is trusted for v23, while v24-v32
 * falls back to the legacy index (the frame-region start
 * cannot be peeked). */
int zvx_write_index_ex(FILE *f, const zvx_index_entry *entries,
                       size_t count, const zvx_chapter *chapters,
                       size_t nchapters, int container_version);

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
