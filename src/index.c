/* index.c - seek index + chapters for ZVX files (v0.4; compact
 * index for container v23, packed index/footer for v24).
 *
 * The writer appends metadata (only when chapters exist), the
 * index and a footer after the last frame: the 16-byte
 * "ZVXI"/"ZVXJ" footer for the legacy/compact forms, or the
 * length-prefixed packed footer for v24 (see index.h for the
 * layouts and the legacy-fallback discriminator). Offsets and
 * counts are validated before anything is trusted:
 * index_count <= 10,000,000, chapter_count <= 10000,
 * title_len <= 1024, every offset must stay inside the frame
 * region, v24 packed entries must tile it exactly, and compact
 * entries are cross-checked against the frame header they
 * point at.
 */
#include "index.h"

#include <stdlib.h>
#include <string.h>

#define ZVX_INDEX_MAX_ENTRIES 10000000u
#define ZVX_INDEX_MAX_CHAPTERS 10000u
#define ZVX_INDEX_MAX_TITLE 1024u
/* Same payload cap as the container reader in zvx.c. */
#define ZVX_INDEX_MAX_PAYLOAD (512u * 1024u * 1024u)

/* --- little-endian helpers --- */

static void write_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void write_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void write_u64le(uint8_t *p, uint64_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
    p[4] = (uint8_t)((v >> 32) & 0xffu);
    p[5] = (uint8_t)((v >> 40) & 0xffu);
    p[6] = (uint8_t)((v >> 48) & 0xffu);
    p[7] = (uint8_t)((v >> 56) & 0xffu);
}

static uint16_t read_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t read_u64le(const uint8_t *p)
{
    return (uint64_t)p[0] | ((uint64_t)p[1] << 8) |
           ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
           ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
           ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
}

/* --- uvarint helpers (canonical unsigned LEB128) --- */

static size_t uvarint_len(uint64_t v)
{
    size_t n = 1;
    while (v >= 0x80u) {
        v >>= 7;
        n++;
    }
    return n;
}

static int write_uvarint(FILE *f, uint64_t v)
{
    uint8_t buf[10];
    size_t n = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v != 0)
            b = (uint8_t)(b | 0x80u);
        buf[n++] = b;
    } while (v != 0);
    return fwrite(buf, 1, n, f) == n ? 0 : -1;
}

/* Parse a canonical uvarint from buf[*pos..end). max_bytes is 5
 * for a u32 value, 10 for a u64. Returns 0 on success. */
static int parse_uvarint(const uint8_t *buf, size_t *pos, size_t end,
                         int max_bytes, uint64_t *out)
{
    uint64_t v = 0;
    int shift = 0, n = 0;

    for (;;) {
        uint8_t b;
        if (*pos >= end)
            return -1;
        b = buf[(*pos)++];
        n++;
        if (n == max_bytes && (b & 0x7fu) > (max_bytes == 5 ? 0x0fu : 0x01u))
            return -1; /* would overflow */
        v |= (uint64_t)(b & 0x7fu) << shift;
        if ((b & 0x80u) == 0) {
            if (n > 1 && (b & 0x7fu) == 0)
                return -1; /* non-canonical */
            *out = v;
            return 0;
        }
        if (n == max_bytes)
            return -1;
        shift += 7;
    }
}

/* Read a canonical u32 uvarint from a file. Returns 0 on success. */
static int read_uvarint32_file(FILE *f, uint32_t *out)
{
    uint32_t v = 0;
    int shift = 0, n = 0;

    for (;;) {
        int c = fgetc(f);
        uint8_t b;
        if (c == EOF)
            return -1;
        b = (uint8_t)c;
        n++;
        if (n == 5 && (b & 0x7fu) > 0x0fu)
            return -1;
        v |= (uint32_t)(b & 0x7fu) << shift;
        if ((b & 0x80u) == 0) {
            if (n > 1 && (b & 0x7fu) == 0)
                return -1;
            *out = v;
            return 0;
        }
        if (n == 5)
            return -1;
        shift += 7;
    }
}

/* Container version + frame-region start from the file header,
 * without disturbing the position. Returns the version, or -1
 * when the header cannot be read (write-only stream, too
 * short, bad magic, or a malformed v24 descriptor).
 * *header_end (when non-NULL) gets the frame-region start:
 * 32 (+8 with audio) up to v23, the packed descriptor end
 * for v24. */
static int peek_header(FILE *f, uint64_t *header_end)
{
    uint8_t hdr[64];
    long pos = ftell(f);
    size_t got;

    if (pos < 0 || fseek(f, 0, SEEK_SET) != 0)
        return -1;
    got = fread(hdr, 1, sizeof(hdr), f);
    if (fseek(f, pos, SEEK_SET) != 0)
        return -1;
    if (got < 6 || memcmp(hdr, "ZVX1", 4) != 0)
        return -1;
    if (hdr[4] != 24 && hdr[4] != 25) {
        if (header_end != NULL)
            *header_end = 32 + ((hdr[5] & 0x01u) != 0 ? 8 : 0);
        return hdr[4];
    }
    {
        /* v24: uvarint w/h/fps_num/fps_den + packed byte,
         * then the audio descriptor when flag bit 0 is set. */
        size_t p = 6;
        uint64_t v;
        int i;
        for (i = 0; i < 4; i++)
            if (parse_uvarint(hdr, &p, got, 5, &v) != 0)
                return -1;
        if (p >= got || (hdr[p] & 0x80u) != 0)
            return -1;
        p++;
        if ((hdr[5] & 0x01u) != 0) {
            unsigned apacked;
            if (parse_uvarint(hdr, &p, got, 5, &v) != 0)
                return -1;
            if (p >= got || (hdr[p] & 0x80u) != 0)
                return -1;
            apacked = hdr[p++];
            if ((apacked & 0x3fu) == 63u) {
                if (parse_uvarint(hdr, &p, got, 5, &v) != 0 ||
                    v < 64 || v > 0xffffu)
                    return -1;
            }
        }
        if (header_end != NULL)
            *header_end = p;
        return hdr[4];
    }
}

/* --- writer --- */

static int write_metadata(FILE *f, const zvx_chapter *chapters,
                          size_t nchapters, long *meta_off_out,
                          int legacy_u32)
{
    uint8_t buf[20];
    size_t i;

    *meta_off_out = 0;
    if (nchapters == 0)
        return 0;
    *meta_off_out = ftell(f);
    if (*meta_off_out < 0 ||
        (legacy_u32 && *meta_off_out > 0xffffffffL))
        return -1;
    write_u32le(buf, (uint32_t)nchapters);
    if (fwrite(buf, 1, 4, f) != 4)
        return -1;
    for (i = 0; i < nchapters; i++) {
        size_t tlen = chapters[i].title != NULL
                          ? strlen(chapters[i].title)
                          : 0;
        if (tlen > ZVX_INDEX_MAX_TITLE)
            return -1;
        write_u32le(buf, chapters[i].start_frame);
        if (fwrite(buf, 1, 4, f) != 4)
            return -1;
        write_u16le(buf, (uint16_t)tlen);
        if (fwrite(buf, 1, 2, f) != 2)
            return -1;
        if (tlen > 0 &&
            fwrite(chapters[i].title, 1, tlen, f) != tlen)
            return -1;
    }
    return 0;
}

static int write_footer(FILE *f, const char *magic, long idx_off,
                        size_t count, long meta_off)
{
    uint8_t buf[16];
    memcpy(buf, magic, 4);
    write_u32le(buf + 4, (uint32_t)idx_off);
    write_u32le(buf + 8, (uint32_t)count);
    write_u32le(buf + 12, (uint32_t)meta_off);
    return fwrite(buf, 1, 16, f) == 16 ? 0 : -1;
}

static int write_args_valid(FILE *f, const zvx_index_entry *entries,
                            size_t count, const zvx_chapter *chapters,
                            size_t nchapters)
{
    if (f == NULL)
        return 0;
    if (count > 0 && entries == NULL)
        return 0;
    if (nchapters > 0 && chapters == NULL)
        return 0;
    if (count > ZVX_INDEX_MAX_ENTRIES ||
        nchapters > ZVX_INDEX_MAX_CHAPTERS)
        return 0;
    return 1;
}

int zvx_write_index(FILE *f, const zvx_index_entry *entries, size_t count,
                    const zvx_chapter *chapters, size_t nchapters)
{
    long meta_off, idx_off;
    uint8_t buf[20];
    size_t i;

    if (!write_args_valid(f, entries, count, chapters, nchapters))
        return -1;
    if (write_metadata(f, chapters, nchapters, &meta_off, 1) != 0)
        return -1;

    idx_off = ftell(f);
    if (idx_off < 0 || idx_off > 0xffffffffL)
        return -1;
    write_u32le(buf, (uint32_t)count);
    if (fwrite(buf, 1, 4, f) != 4)
        return -1;
    for (i = 0; i < count; i++) {
        write_u32le(buf + 0, entries[i].frame_no);
        write_u64le(buf + 4, entries[i].offset);
        write_u32le(buf + 12, entries[i].payload_len);
        buf[16] = entries[i].type;
        buf[17] = entries[i].keyframe ? 1 : 0;
        write_u16le(buf + 18, entries[i].coded ? 1 : 0);
        if (fwrite(buf, 1, 20, f) != 20)
            return -1;
    }
    return write_footer(f, "ZVXI", idx_off, count, meta_off);
}

static int check_compact_frame_header(FILE *f, uint64_t offset,
                                      uint64_t frames_end,
                                      uint8_t type,
                                      uint32_t frame_no,
                                      uint32_t implicit_no,
                                      int version, int *coded_io,
                                      uint32_t *payload_len_out,
                                      uint64_t *end_out);

/* Can these entries be written as a compact (v23) or packed
 * (v24) index? v23: in file order, non-overlapping, inside the
 * frame region [header_end, frames_end). v24 additionally
 * requires exact tiling of the frame region (first entry at
 * header_end, each next entry where the previous frame ended,
 * last frame ending at frames_end; no entries only when the
 * frame region is empty), which is what makes the packed
 * footer unambiguous to validate. Each entry's end uses the
 * frame-header length implied by the implicit counter rule.
 * Frame numbers of any shape are fine (the explicit form
 * covers gaps). The entries themselves are the caller's word,
 * as with the legacy writer; the reader cross-checks them
 * against the frame headers before trusting them. */
static int compact_representable(const zvx_index_entry *entries,
                                 size_t count, uint64_t header_end,
                                 uint64_t frames_end, int version)
{
    uint32_t next_no[2] = { 0, 0 }; /* video, audio */
    uint64_t prev_offset = 0, prev_end = 0;
    size_t i;

    if ((version == 24 || version == 25) && count == 0)
        return frames_end == header_end;
    for (i = 0; i < count; i++) {
        const zvx_index_entry *e = &entries[i];
        int is_audio, explicit_no;
        uint64_t hdr_len, end;

        if (e->type != 'V' && e->type != 'A')
            return 0;
        if (e->payload_len > ZVX_INDEX_MAX_PAYLOAD)
            return 0;
        is_audio = e->type == 'A';
        if (e->coded && (version != 25 || !is_audio ||
                         e->frame_no >= 0x80000000u))
            return 0;
        explicit_no = e->coded ||
                      e->frame_no != next_no[is_audio];
        if (version == 24 || version == 25) {
            uint32_t tag = (is_audio ? 1u : 0u) |
                           (explicit_no ? 2u : 0u);
            hdr_len = uvarint_len(((uint64_t)e->payload_len << 2) |
                                  tag) +
                      (explicit_no
                           ? uvarint_len(e->frame_no |
                                         (e->coded
                                              ? 0x80000000u
                                              : 0u))
                           : 0);
        } else {
            hdr_len = 1 +
                      (explicit_no ? uvarint_len(e->frame_no) : 0) +
                      uvarint_len(e->payload_len);
        }
        end = e->offset + hdr_len + e->payload_len;
        if (e->offset < header_end || end > frames_end ||
            end < e->offset)
            return 0;
        if (version == 24 || version == 25) {
            if (i == 0 ? e->offset != header_end
                       : e->offset != prev_end)
                return 0;
        } else if (i > 0 &&
                   (e->offset <= prev_offset ||
                    e->offset < prev_end)) {
            return 0;
        }
        next_no[is_audio] = e->frame_no + 1;
        prev_offset = e->offset;
        prev_end = end;
    }
    if ((version == 24 || version == 25) && prev_end != frames_end)
        return 0;
    return 1;
}

int zvx_write_index_ex(FILE *f, const zvx_index_entry *entries,
                       size_t count, const zvx_chapter *chapters,
                       size_t nchapters, int container_version)
{
    long meta_off, idx_off, frames_end, meta_start;
    uint64_t header_end = 0;
    uint32_t next_no[2] = { 0, 0 };
    uint64_t prev_offset = 0;
    size_t i;

    if (container_version != 23 && container_version != 24 &&
        container_version != 25)
        return zvx_write_index(f, entries, count, chapters, nchapters);
    if (!write_args_valid(f, entries, count, chapters, nchapters))
        return -1;
    frames_end = ftell(f);
    if (frames_end < 0)
        return -1;
    /* The stream may be write-only, so the header can only be
     * checked when it is readable; otherwise container_version
     * is trusted, as with the legacy writer. For v23 the
     * frame-region start is then the minimum (no audio
     * descriptor); for v24 it is unknown, and exact tiling
     * cannot be verified, so the legacy index is written. */
    {
        int peeked = peek_header(f, &header_end);
        if (peeked != -1 && peeked != container_version)
            return -1; /* compact index needs a matching header */
        if (peeked == -1) {
            if (container_version == 24 || container_version == 25)
                return zvx_write_index(f, entries, count, chapters,
                                       nchapters) == 0
                           ? 1
                           : -1;
            header_end = 32;
        }
    }
    if (!compact_representable(entries, count, header_end,
                               (uint64_t)frames_end,
                               container_version)) {
        /* Still a valid file, just with the legacy index. */
        return zvx_write_index(f, entries, count, chapters,
                               nchapters) == 0
                   ? 1
                   : -1;
    }
    meta_start = ftell(f);
    if (meta_start < 0 ||
        write_metadata(f, chapters, nchapters, &meta_off,
                       container_version == 23) != 0)
        return -1;
    idx_off = ftell(f);
    if (idx_off < 0 ||
        (container_version == 23 && idx_off > 0xffffffffL))
        return -1;
    for (i = 0; i < count; i++) {
        const zvx_index_entry *e = &entries[i];
        int is_audio = e->type == 'A';
        int explicit_no = e->coded ||
                          e->frame_no != next_no[is_audio];
        uint8_t flags = (uint8_t)((is_audio ? 0x01u : 0u) |
                                  (e->keyframe ? 0x02u : 0u) |
                                  (explicit_no ? 0x04u : 0u));
        uint64_t delta =
            i == 0 ? (container_version == 23
                          ? e->offset
                          : e->offset - header_end)
                   : e->offset - prev_offset;

        if (container_version == 24 || container_version == 25) {
            if (write_uvarint(f, (delta << 3) | flags) != 0)
                return -1;
        } else {
            if (write_uvarint(f, delta) != 0)
                return -1;
            if (fwrite(&flags, 1, 1, f) != 1)
                return -1;
        }
        if (explicit_no && write_uvarint(f, e->frame_no) != 0)
            return -1;
        next_no[is_audio] = e->frame_no + 1;
        prev_offset = e->offset;
    }
    if (container_version == 23)
        return write_footer(f, "ZVXJ", idx_off, count, meta_off);
    {
        /* Packed footer: metadata_len, index_len, tail_len
         * (the footer's own length). */
        long index_end = ftell(f);
        uint64_t meta_len, index_len;
        uint8_t tail_len;
        if (index_end < 0)
            return -1;
        meta_len = (uint64_t)(idx_off - meta_start);
        index_len = (uint64_t)(index_end - idx_off);
        tail_len = (uint8_t)(uvarint_len(meta_len) +
                             uvarint_len(index_len) + 1);
        if (write_uvarint(f, meta_len) != 0 ||
            write_uvarint(f, index_len) != 0 ||
            fwrite(&tail_len, 1, 1, f) != 1)
            return -1;
        return 0;
    }
}

/* --- reader --- */

typedef struct {
    long file_size;
    int version;       /* peeked container version, -1 unknown */
    uint64_t header_end;
    int form;          /* 0 none, 1 legacy, 2 compact v23,
                          3 packed v24 */
    uint32_t index_offset;   /* legacy / compact v23 */
    uint32_t index_count;    /* legacy / compact v23 */
    uint32_t metadata_offset; /* legacy / compact v23 */
    uint64_t meta_len;       /* packed v24 */
    uint64_t index_len;      /* packed v24 */
    uint64_t frames_end;     /* packed v24 */
} footer_info;

/* Analyse the trailer. Returns 0 = trailer present (ft->form
 * says which), 1 = no index in this file, -1 = I/O error,
 * -2 = a trailer candidate that is structurally corrupt.
 * Discriminator (see index.h): a "ZVXI" footer whose legacy
 * index region ends exactly at EOF-16 is the legacy form
 * (including the v24 fallback); otherwise a v24 file's packed
 * footer is tried (tail_len byte, canonical length uvarints,
 * regions fitting inside the file after the header). A packed
 * footer that passes those structural checks but whose
 * index/metadata then fails validation is corrupt, decided by
 * the caller; a tail that cannot be a packed footer at all
 * means no index. */
static int read_footer(FILE *f, footer_info *ft)
{
    uint8_t buf[16];
    long size;
    int have_magic = 0, magic_compact = 0;

    memset(ft, 0, sizeof(*ft));
    ft->version = -1;
    if (fseek(f, 0, SEEK_END) != 0)
        return -1;
    size = ftell(f);
    if (size < 0)
        return -1;
    ft->file_size = size;
    ft->version = peek_header(f, &ft->header_end);
    if (size >= 16) {
        if (fseek(f, size - 16, SEEK_SET) != 0)
            return -1;
        if (fread(buf, 1, 16, f) != 16)
            return -1;
        if (memcmp(buf, "ZVXI", 4) == 0) {
            have_magic = 1;
        } else if (memcmp(buf, "ZVXJ", 4) == 0) {
            have_magic = 1;
            magic_compact = 1;
        }
        if (have_magic) {
            ft->index_offset = read_u32le(buf + 4);
            ft->index_count = read_u32le(buf + 8);
            ft->metadata_offset = read_u32le(buf + 12);
        }
    }
    if (have_magic && !magic_compact) {
        /* Legacy form; in a v24 file require the exact region
         * bound so a packed trailer that happens to contain
         * "ZVXI" at EOF-16 is not mistaken for it. */
        int exact = ft->index_offset != 0 &&
                    (uint64_t)ft->index_offset + 4 +
                            (uint64_t)ft->index_count * 20 ==
                        (uint64_t)(size - 16);
        if ((ft->version != 24 && ft->version != 25) || exact) {
            ft->form = 1;
            return 0;
        }
        /* v24 with a non-exact ZVXI: try the packed footer;
         * if that fails too, the magic makes it corrupt. */
    } else if (have_magic && magic_compact &&
               ft->version != 24 && ft->version != 25) {
        ft->form = 2;
        return 0;
    }
    if ((ft->version == 24 || ft->version == 25) && size >= 3) {
        uint8_t tail[11];
        unsigned tail_len;
        size_t pos;
        uint64_t meta_len, index_len, frames_end;

        if (fseek(f, size - 1, SEEK_SET) != 0)
            return -1;
        if (fread(tail, 1, 1, f) != 1)
            return -1;
        tail_len = tail[0];
        if (tail_len >= 3 && tail_len <= 11 &&
            (long)tail_len <= size) {
            if (fseek(f, size - (long)tail_len, SEEK_SET) != 0)
                return -1;
            if (fread(tail, 1, tail_len, f) != tail_len)
                return -1;
            pos = 0;
            if (parse_uvarint(tail, &pos, tail_len - 1, 10,
                              &meta_len) == 0 &&
                parse_uvarint(tail, &pos, tail_len - 1, 10,
                              &index_len) == 0 &&
                pos == tail_len - 1 &&
                meta_len <= (uint64_t)size &&
                index_len <= (uint64_t)size &&
                meta_len + index_len + tail_len <=
                    (uint64_t)size) {
                frames_end = (uint64_t)size - tail_len -
                             index_len - meta_len;
                if (frames_end >= ft->header_end) {
                    ft->form = 3;
                    ft->meta_len = meta_len;
                    ft->index_len = index_len;
                    ft->frames_end = frames_end;
                    return 0;
                }
            }
        }
        if (have_magic)
            return -2; /* ZVXI/ZVXJ magic but no valid trailer */
        return 1;
    }
    return have_magic ? -2 : 1;
}

long zvx_index_frames_end(FILE *f)
{
    footer_info ft;

    if (f == NULL)
        return -1;
    if (read_footer(f, &ft) != 0)
        return -1;
    if (ft.form == 3)
        return (long)ft.frames_end;
    if (ft.index_offset == 0 ||
        (long)ft.index_offset > ft.file_size - 16)
        return -1;
    if (ft.metadata_offset != 0) {
        if (ft.metadata_offset >= ft.index_offset)
            return -1;
        return (long)ft.metadata_offset;
    }
    return (long)ft.index_offset;
}

static void free_chapters(zvx_chapter *chapters, size_t n)
{
    size_t i;
    if (chapters == NULL)
        return;
    for (i = 0; i < n; i++)
        free(chapters[i].title);
    free(chapters);
}

/* Cross-check one entry against the compact (v23) or packed
 * (v24) frame header at its offset: type must match, an
 * explicit header frame number must equal the entry's, an
 * implicit header means the entry number must be the implicit
 * one, and the payload must end inside the frame region. On
 * success *payload_len_out and *end_out describe the frame.
 * Returns 0 on success. */
static int check_compact_frame_header(FILE *f, uint64_t offset,
                                      uint64_t frames_end,
                                      uint8_t type,
                                      uint32_t frame_no,
                                      uint32_t implicit_no,
                                      int version, int *coded_io,
                                      uint32_t *payload_len_out,
                                      uint64_t *end_out)
{
    uint32_t len;
    long hdr_end;

    if (offset > 0x7fffffffu && sizeof(long) < 8)
        return -1;
    if (fseek(f, (long)offset, SEEK_SET) != 0)
        return -1;
    if (version == 24 || version == 25) {
        uint32_t packed;
        int explicit_no;
        if (read_uvarint32_file(f, &packed) != 0)
            return -1;
        if (((packed & 1u) != 0) != (type == 'A'))
            return -1;
        explicit_no = (packed & 2u) != 0;
        len = packed >> 2;
        if (explicit_no) {
            uint32_t hdr_no;
            int hdr_coded;
            if (read_uvarint32_file(f, &hdr_no) != 0)
                return -1;
            hdr_coded = version == 25 && type == 'A' &&
                        (hdr_no & 0x80000000u) != 0;
            if (hdr_no != (frame_no |
                           (hdr_coded ? 0x80000000u : 0u)))
                return -1;
            if (*coded_io >= 0 && *coded_io != hdr_coded)
                return -1;
            *coded_io = hdr_coded;
        } else if (frame_no != implicit_no || *coded_io == 1) {
            return -1;
        } else {
            *coded_io = 0;
        }
    } else {
        int c = fgetc(f);
        int explicit_no;
        if (type == 'V') {
            if (c != 'V' && c != 'v')
                return -1;
        } else {
            if (c != 'A' && c != 'a')
                return -1;
        }
        explicit_no = c == 'v' || c == 'a';
        if (explicit_no) {
            uint32_t hdr_no;
            if (read_uvarint32_file(f, &hdr_no) != 0 ||
                hdr_no != frame_no)
                return -1;
        } else if (frame_no != implicit_no) {
            return -1;
        }
        if (read_uvarint32_file(f, &len) != 0)
            return -1;
    }
    if (len > ZVX_INDEX_MAX_PAYLOAD)
        return -1;
    hdr_end = ftell(f);
    if (hdr_end < 0 || (uint64_t)hdr_end > frames_end ||
        (uint64_t)len > frames_end - (uint64_t)hdr_end)
        return -1;
    *payload_len_out = len;
    *end_out = (uint64_t)hdr_end + len;
    return 0;
}

int zvx_read_index(FILE *f, zvx_index_entry **entries_out,
                   size_t *count_out, zvx_chapter **chapters_out,
                   size_t *nchapters_out)
{
    footer_info ft;
    int rc;
    zvx_index_entry *entries = NULL;
    zvx_chapter *chapters = NULL;
    size_t count = 0, nchapters = 0, i;
    uint8_t buf[20];
    uint64_t frames_end, header_end;
    int container_version;

    if (entries_out != NULL)
        *entries_out = NULL;
    if (count_out != NULL)
        *count_out = 0;
    if (chapters_out != NULL)
        *chapters_out = NULL;
    if (nchapters_out != NULL)
        *nchapters_out = 0;
    if (f == NULL || entries_out == NULL || count_out == NULL ||
        chapters_out == NULL || nchapters_out == NULL)
        return -1;

    rc = read_footer(f, &ft);
    if (rc == 1)
        return 1; /* no index in this file */
    if (rc != 0)
        return -1;
    container_version = ft.version;
    header_end = ft.header_end;

    if (ft.form == 3) {
        /* Packed v24 index: entries tile the frame region
         * exactly and occupy the index region exactly; the
         * count is implicit in the region length. */
        size_t region, pos = 0, cap = 0;
        uint8_t *raw = NULL;
        uint32_t next_no[2] = { 0, 0 };
        uint64_t prev_offset = 0, prev_end = 0;

        frames_end = ft.frames_end;
        /* At most 15 bytes per entry and the entry cap bound
         * the region before allocating it. */
        if (ft.index_len >
            (uint64_t)ZVX_INDEX_MAX_ENTRIES * 15u)
            return -1;
        region = (size_t)ft.index_len;
        raw = (uint8_t *)malloc(region > 0 ? region : 1);
        if (raw == NULL)
            return -1;
        if (fseek(f, (long)(frames_end + ft.meta_len),
                  SEEK_SET) != 0 ||
            (region > 0 && fread(raw, 1, region, f) != region)) {
            free(raw);
            return -1;
        }
        while (pos < region) {
            uint64_t packed, delta, offset, value;
            unsigned flags;
            int is_audio, explicit_no, coded_io = -1;
            uint32_t implicit_no, payload_len;
            uint64_t end;
            zvx_index_entry *e;

            if (count >= ZVX_INDEX_MAX_ENTRIES)
                goto fail_raw24;
            if (parse_uvarint(raw, &pos, region, 10, &packed) != 0)
                goto fail_raw24;
            delta = packed >> 3;
            flags = (unsigned)(packed & 0x07u);
            offset = count == 0 ? header_end + delta
                                : prev_offset + delta;
            if (offset < prev_offset)
                goto fail_raw24;
            /* Exact tiling. */
            if (count == 0 ? offset != header_end
                           : offset != prev_end)
                goto fail_raw24;
            if (offset >= frames_end)
                goto fail_raw24;
            is_audio = (flags & 0x01u) != 0;
            explicit_no = (flags & 0x04u) != 0;
            implicit_no = next_no[is_audio];
            if (count == cap) {
                size_t ncap = cap > 0 ? cap * 2 : 64;
                zvx_index_entry *grown = (zvx_index_entry *)
                    realloc(entries, ncap * sizeof(*entries));
                if (grown == NULL)
                    goto fail_raw24;
                entries = grown;
                cap = ncap;
            }
            e = &entries[count];
            e->type = is_audio ? 'A' : 'V';
            e->keyframe = (flags & 0x02u) != 0 ? 1 : 0;
            e->coded = 0; /* set from the frame header below */
            e->offset = offset;
            if (explicit_no) {
                if (parse_uvarint(raw, &pos, region, 5,
                                  &value) != 0)
                    goto fail_raw24;
                e->frame_no = (uint32_t)value;
            } else {
                e->frame_no = implicit_no;
            }
            if (check_compact_frame_header(
                    f, offset, frames_end, e->type, e->frame_no,
                    implicit_no, container_version, &coded_io,
                    &payload_len, &end) != 0)
                goto fail_raw24;
            e->payload_len = payload_len;
            e->coded = (uint8_t)coded_io;
            next_no[is_audio] = e->frame_no + 1;
            prev_offset = offset;
            prev_end = end;
            count++;
            continue;
        fail_raw24:
            free(raw);
            goto fail;
        }
        free(raw);
        if (count == 0 ? frames_end != header_end
                       : prev_end != frames_end)
            goto fail;
        if (entries == NULL) {
            entries = (zvx_index_entry *)malloc(sizeof(*entries));
            if (entries == NULL)
                goto fail;
        }

        /* Chapters: the metadata region must parse exactly. */
        if (ft.meta_len > 0) {
            size_t mregion, mpos = 0;
            uint8_t *mraw;
            uint32_t nch;

            if (ft.meta_len >
                4u + (uint64_t)ZVX_INDEX_MAX_CHAPTERS *
                         (6u + ZVX_INDEX_MAX_TITLE))
                goto fail;
            mregion = (size_t)ft.meta_len;
            mraw = (uint8_t *)malloc(mregion);
            if (mraw == NULL)
                goto fail;
            if (fseek(f, (long)frames_end, SEEK_SET) != 0 ||
                fread(mraw, 1, mregion, f) != mregion) {
                free(mraw);
                goto fail;
            }
            if (mregion < 4) {
                free(mraw);
                goto fail;
            }
            nch = read_u32le(mraw);
            mpos = 4;
            if (nch == 0 || nch > ZVX_INDEX_MAX_CHAPTERS) {
                free(mraw);
                goto fail;
            }
            nchapters = nch;
            chapters = (zvx_chapter *)calloc(nchapters,
                                             sizeof(*chapters));
            if (chapters == NULL) {
                free(mraw);
                goto fail;
            }
            for (i = 0; i < nchapters; i++) {
                uint16_t tlen;
                if (mpos + 6 > mregion) {
                    free(mraw);
                    goto fail;
                }
                chapters[i].start_frame = read_u32le(mraw + mpos);
                tlen = read_u16le(mraw + mpos + 4);
                mpos += 6;
                if (tlen > ZVX_INDEX_MAX_TITLE ||
                    mpos + tlen > mregion) {
                    free(mraw);
                    goto fail;
                }
                chapters[i].title = (char *)malloc((size_t)tlen + 1);
                if (chapters[i].title == NULL) {
                    free(mraw);
                    goto fail;
                }
                memcpy(chapters[i].title, mraw + mpos, tlen);
                chapters[i].title[tlen] = '\0';
                mpos += tlen;
            }
            free(mraw);
            if (mpos != mregion)
                goto fail;
        }
        *entries_out = entries;
        *count_out = count;
        *chapters_out = chapters;
        *nchapters_out = nchapters;
        return 0;
    }

    if (ft.index_count > ZVX_INDEX_MAX_ENTRIES)
        return -1;
    if (ft.index_offset == 0 ||
        (long)ft.index_offset > ft.file_size - 16)
        return -1;
    if (ft.form == 1 &&
        (uint64_t)ft.index_offset + 4 +
                (uint64_t)ft.index_count * 20 >
            (uint64_t)(ft.file_size - 16))
        return -1;
    if (ft.metadata_offset != 0 &&
        ft.metadata_offset >= ft.index_offset)
        return -1;
    frames_end = ft.metadata_offset != 0 ? ft.metadata_offset
                                         : ft.index_offset;
    if (ft.form == 2 && container_version != 23)
        return -1;

    count = ft.index_count;
    entries = (zvx_index_entry *)malloc(
        count > 0 ? count * sizeof(*entries) : sizeof(*entries));
    if (entries == NULL)
        return -1;

    if (ft.form == 2) {
        /* Entries occupy [index_offset, file_size - 16) exactly,
         * 2..11 bytes each. */
        size_t region = (size_t)(ft.file_size - 16) - ft.index_offset;
        size_t pos = 0;
        uint8_t *raw = NULL;
        uint32_t next_no[2] = { 0, 0 };
        uint64_t prev_offset = 0, prev_end = 0;

        if (region < count * 2 || region > count * 11)
            goto fail;
        raw = (uint8_t *)malloc(region > 0 ? region : 1);
        if (raw == NULL)
            goto fail;
        if (fseek(f, (long)ft.index_offset, SEEK_SET) != 0 ||
            (region > 0 && fread(raw, 1, region, f) != region)) {
            free(raw);
            goto fail;
        }
        for (i = 0; i < count; i++) {
            uint64_t delta, offset, value;
            uint8_t flags;
            int is_audio, explicit_no;
            uint32_t implicit_no, payload_len;
            uint64_t end;

            if (parse_uvarint(raw, &pos, region, 10, &delta) != 0)
                goto fail_raw;
            if (i > 0 && delta == 0)
                goto fail_raw;
            offset = i == 0 ? delta : prev_offset + delta;
            if (offset < prev_offset || offset < header_end ||
                offset >= frames_end)
                goto fail_raw;
            if (pos >= region)
                goto fail_raw;
            flags = raw[pos++];
            if ((flags & ~0x07u) != 0)
                goto fail_raw;
            is_audio = (flags & 0x01u) != 0;
            explicit_no = (flags & 0x04u) != 0;
            implicit_no = next_no[is_audio];
            entries[i].type = is_audio ? 'A' : 'V';
            entries[i].keyframe = (flags & 0x02u) != 0 ? 1 : 0;
            entries[i].coded = 0;
            entries[i].offset = offset;
            if (explicit_no) {
                if (parse_uvarint(raw, &pos, region, 5, &value) != 0)
                    goto fail_raw;
                entries[i].frame_no = (uint32_t)value;
            } else {
                entries[i].frame_no = implicit_no;
            }
            if (offset < prev_end)
                goto fail_raw;
            if (check_compact_frame_header(f, offset, frames_end,
                                           entries[i].type,
                                           entries[i].frame_no,
                                           implicit_no, 23,
                                           &(int){ 0 },
                                           &payload_len,
                                           &end) != 0)
                goto fail_raw;
            entries[i].payload_len = payload_len;
            next_no[is_audio] = entries[i].frame_no + 1;
            prev_offset = offset;
            prev_end = end;
            continue;
        fail_raw:
            free(raw);
            goto fail;
        }
        free(raw);
        if (pos != region)
            goto fail;
    } else {
        if (fseek(f, (long)ft.index_offset, SEEK_SET) != 0)
            goto fail;
        if (fread(buf, 1, 4, f) != 4)
            goto fail;
        if (read_u32le(buf) != ft.index_count)
            goto fail;
        for (i = 0; i < count; i++) {
            if (fread(buf, 1, 20, f) != 20)
                goto fail;
            entries[i].frame_no = read_u32le(buf + 0);
            entries[i].offset = read_u64le(buf + 4);
            entries[i].payload_len = read_u32le(buf + 12);
            entries[i].type = buf[16];
            entries[i].keyframe = buf[17];
            entries[i].coded = read_u16le(buf + 18) == 1 ? 1 : 0;
            if (entries[i].type != 'V' && entries[i].type != 'A')
                goto fail;
            if (entries[i].keyframe > 1)
                goto fail;
            if (read_u16le(buf + 18) > 1 ||
                (entries[i].coded &&
                 (container_version != 25 ||
                  entries[i].type != 'A')))
                goto fail;
            if (container_version == 23 ||
                container_version == 24 ||
                container_version == 25) {
                /* Legacy index in a v23/v24 file (fallback
                 * form): the frame header is compact/packed,
                 * so cross-check it instead of assuming
                 * 12 bytes. */
                uint32_t payload_len;
                uint64_t end;
                int coded_io = entries[i].coded;
                if (entries[i].offset < header_end ||
                    entries[i].offset >= frames_end)
                    goto fail;
                /* Legacy entries need not be in file order, so
                 * an implicit header cannot be checked against
                 * a counter here; the index frame_no is trusted
                 * (as it always was for legacy files), while an
                 * explicit header must still agree. Passing the
                 * entry number as the implicit one does that. */
                if (check_compact_frame_header(
                        f, entries[i].offset, frames_end,
                        entries[i].type, entries[i].frame_no,
                        entries[i].frame_no, container_version,
                        &coded_io, &payload_len, &end) != 0)
                    goto fail;
                if (payload_len != entries[i].payload_len)
                    goto fail;
                /* The cross-check moved the position; resume
                 * reading entries where we left off. */
                if (fseek(f, (long)ft.index_offset + 4 +
                                 (long)(i + 1) * 20,
                          SEEK_SET) != 0)
                    goto fail;
            } else {
                /* The entry must point at a real frame inside
                 * the file. */
                if (entries[i].offset > (uint64_t)ft.file_size ||
                    entries[i].offset + 12 + entries[i].payload_len >
                        (uint64_t)ft.file_size)
                    goto fail;
            }
        }
    }

    /* Chapters. */
    if (ft.metadata_offset != 0) {
        uint32_t nch;
        if (fseek(f, (long)ft.metadata_offset, SEEK_SET) != 0)
            goto fail;
        if (fread(buf, 1, 4, f) != 4)
            goto fail;
        nch = read_u32le(buf);
        if (nch > ZVX_INDEX_MAX_CHAPTERS)
            goto fail;
        nchapters = nch;
        chapters = (zvx_chapter *)calloc(
            nchapters > 0 ? nchapters : 1, sizeof(*chapters));
        if (chapters == NULL)
            goto fail;
        for (i = 0; i < nchapters; i++) {
            uint16_t tlen;
            long pos;
            if (fread(buf, 1, 6, f) != 6)
                goto fail;
            chapters[i].start_frame = read_u32le(buf + 0);
            tlen = read_u16le(buf + 4);
            if (tlen > ZVX_INDEX_MAX_TITLE)
                goto fail;
            pos = ftell(f);
            if (pos < 0 ||
                (uint64_t)pos + tlen > (uint64_t)ft.index_offset)
                goto fail;
            chapters[i].title = (char *)malloc((size_t)tlen + 1);
            if (chapters[i].title == NULL)
                goto fail;
            if (tlen > 0 && fread(chapters[i].title, 1, tlen, f) != tlen)
                goto fail;
            chapters[i].title[tlen] = '\0';
        }
    }

    *entries_out = entries;
    *count_out = count;
    *chapters_out = chapters;
    *nchapters_out = nchapters;
    return 0;

fail:
    free(entries);
    free_chapters(chapters, nchapters);
    return -1;
}

int zvx_index_find_keyframe(const zvx_index_entry *entries, size_t count,
                            uint32_t frame_no, size_t *pos_out)
{
    size_t i, best = 0;
    int found = 0;

    if (entries == NULL || pos_out == NULL)
        return -1;
    for (i = 0; i < count; i++) {
        if (entries[i].type == 'V' && entries[i].keyframe != 0 &&
            entries[i].frame_no <= frame_no) {
            best = i;
            found = 1;
        }
    }
    if (!found)
        return -1;
    *pos_out = best;
    return 0;
}
