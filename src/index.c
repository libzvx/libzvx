/* index.c - seek index + chapters for ZVX files (v0.4).
 *
 * The writer appends metadata (only when chapters exist), the index
 * and a 16-byte footer after the last frame. The reader seeks to
 * EOF-16: a missing "ZVXI" magic means the file simply has no index
 * (older file, not an error). Offsets and counts are validated
 * before anything is trusted: index_count <= 10,000,000,
 * chapter_count <= 10000, title_len <= 1024, and every offset must
 * stay inside the file.
 */
#include "index.h"

#include <stdlib.h>
#include <string.h>

#define ZVX_INDEX_MAX_ENTRIES 10000000u
#define ZVX_INDEX_MAX_CHAPTERS 10000u
#define ZVX_INDEX_MAX_TITLE 1024u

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

/* --- writer --- */

int zvx_write_index(FILE *f, const zvx_index_entry *entries, size_t count,
                    const zvx_chapter *chapters, size_t nchapters)
{
    long meta_off = 0, idx_off;
    uint8_t buf[20];
    size_t i;

    if (f == NULL)
        return -1;
    if (count > 0 && entries == NULL)
        return -1;
    if (nchapters > 0 && chapters == NULL)
        return -1;
    if (count > ZVX_INDEX_MAX_ENTRIES ||
        nchapters > ZVX_INDEX_MAX_CHAPTERS)
        return -1;

    if (nchapters > 0) {
        meta_off = ftell(f);
        if (meta_off < 0 || meta_off > 0xffffffffL)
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
    }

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
        write_u16le(buf + 18, 0);
        if (fwrite(buf, 1, 20, f) != 20)
            return -1;
    }

    memcpy(buf, "ZVXI", 4);
    write_u32le(buf + 4, (uint32_t)idx_off);
    write_u32le(buf + 8, (uint32_t)count);
    write_u32le(buf + 12, (uint32_t)meta_off);
    if (fwrite(buf, 1, 16, f) != 16)
        return -1;
    return 0;
}

/* --- reader --- */

typedef struct {
    uint32_t index_offset;
    uint32_t index_count;
    uint32_t metadata_offset;
    long file_size;
} footer_info;

/* Returns 0 = footer present, 1 = no footer, -1 = I/O error. */
static int read_footer(FILE *f, footer_info *ft)
{
    uint8_t buf[16];
    long size;

    if (fseek(f, 0, SEEK_END) != 0)
        return -1;
    size = ftell(f);
    if (size < 0)
        return -1;
    ft->file_size = size;
    if (size < 16)
        return 1;
    if (fseek(f, size - 16, SEEK_SET) != 0)
        return -1;
    if (fread(buf, 1, 16, f) != 16)
        return -1;
    if (memcmp(buf, "ZVXI", 4) != 0)
        return 1;
    ft->index_offset = read_u32le(buf + 4);
    ft->index_count = read_u32le(buf + 8);
    ft->metadata_offset = read_u32le(buf + 12);
    return 0;
}

long zvx_index_frames_end(FILE *f)
{
    footer_info ft;

    if (f == NULL)
        return -1;
    if (read_footer(f, &ft) != 0)
        return -1;
    if (ft.index_offset == 0 ||
        (long)ft.index_offset >= ft.file_size)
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

    if (ft.index_count > ZVX_INDEX_MAX_ENTRIES)
        return -1;
    if (ft.index_offset == 0 ||
        (long)ft.index_offset >= ft.file_size)
        return -1;
    if ((uint64_t)ft.index_offset + 4 +
            (uint64_t)ft.index_count * 20 >
        (uint64_t)(ft.file_size - 16))
        return -1;
    if (ft.metadata_offset != 0 &&
        ft.metadata_offset >= ft.index_offset)
        return -1;

    /* Index entries. */
    count = ft.index_count;
    entries = (zvx_index_entry *)malloc(
        count > 0 ? count * sizeof(*entries) : sizeof(*entries));
    if (entries == NULL)
        return -1;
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
        if (entries[i].type != 'V' && entries[i].type != 'A')
            goto fail;
        if (entries[i].keyframe > 1)
            goto fail;
        if (read_u16le(buf + 18) != 0)
            goto fail;
        /* The entry must point at a real frame inside the file. */
        if (entries[i].offset > (uint64_t)ft.file_size ||
            entries[i].offset + 12 + entries[i].payload_len >
                (uint64_t)ft.file_size)
            goto fail;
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
