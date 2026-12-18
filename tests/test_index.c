/* test_index.c - round-trip tests for the v0.4 seek index + chapters.
 *
 * Writes index entries and chapters with zvx_write_index into a
 * tmpfile, reads them back with zvx_read_index and compares
 * everything. Also checks keyframe lookup, files without an index,
 * and corrupted footers.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/index.h"

static int failures = 0;

#define CHECK(cond, name) do { \
    if (cond) { printf("PASS %s\n", name); } \
    else { printf("FAIL %s\n", name); failures++; } \
} while (0)

static void test_roundtrip(void)
{
    static const zvx_index_entry entries[] = {
        { 0, 32, 1200, 'V', 1, 0 },
        { 1, 1244, 300, 'V', 0, 0 },
        { 2, 1556, 280, 'V', 0, 0 },
        { 0, 1848, 512, 'A', 0, 0 },
        { 30, 2372, 1100, 'V', 1, 0 },
        { 31, 3484, 290, 'V', 0, 0 },
    };
    static const zvx_chapter chapters[] = {
        { 0, (char *)"Intro" },
        { 30, (char *)"The chase" },
    };
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0, i;
    int rc;

    if (f == NULL) {
        CHECK(0, "roundtrip tmpfile");
        return;
    }
    /* A fake frame region before the trailer: 32 bytes, so the
     * entry offsets (32, 1244, ...) stay inside the file. */
    {
        uint8_t pad[32];
        memset(pad, 0, sizeof(pad));
        CHECK(fwrite(pad, 1, sizeof(pad), f) == sizeof(pad),
              "roundtrip pad written");
    }
    /* Pad the file so every entry offset + payload fits. */
    {
        long need = 3484 + 12 + 290;
        long pos = ftell(f);
        uint8_t zero = 0;
        while (pos < need) {
            if (fwrite(&zero, 1, 1, f) != 1)
                break;
            pos++;
        }
    }
    rc = zvx_write_index(f, entries, 6, chapters, 2);
    CHECK(rc == 0, "write index with chapters");
    if (rc != 0) {
        fclose(f);
        return;
    }

    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0, "read index back");
    if (rc != 0) {
        fclose(f);
        return;
    }
    CHECK(count == 6, "index entry count matches");
    CHECK(nchapters == 2, "chapter count matches");
    for (i = 0; i < 6 && i < count; i++) {
        char name[64];
        snprintf(name, sizeof(name), "entry %zu matches", i);
        CHECK(back[i].frame_no == entries[i].frame_no &&
                  back[i].offset == entries[i].offset &&
                  back[i].payload_len == entries[i].payload_len &&
                  back[i].type == entries[i].type &&
                  back[i].keyframe == entries[i].keyframe,
              name);
    }
    if (nchapters == 2) {
        CHECK(back_ch[0].start_frame == 0 &&
                  strcmp(back_ch[0].title, "Intro") == 0,
              "chapter 0 matches");
        CHECK(back_ch[1].start_frame == 30 &&
                  strcmp(back_ch[1].title, "The chase") == 0,
              "chapter 1 matches");
    }
    for (i = 0; i < nchapters; i++)
        free(back_ch[i].title);
    free(back_ch);
    free(back);
    fclose(f);
}

static void test_no_chapters(void)
{
    static const zvx_index_entry entries[] = {
        { 0, 32, 100, 'V', 1, 0 },
        { 1, 144, 90, 'V', 0, 0 },
    };
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0;
    int rc;

    if (f == NULL) {
        CHECK(0, "no-chapters tmpfile");
        return;
    }
    {
        uint8_t pad[256];
        memset(pad, 0, sizeof(pad));
        CHECK(fwrite(pad, 1, sizeof(pad), f) == sizeof(pad),
              "no-chapters pad written");
    }
    rc = zvx_write_index(f, entries, 2, NULL, 0);
    CHECK(rc == 0, "write index without chapters");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0, "read index without chapters");
    CHECK(count == 2, "no-chapters entry count matches");
    CHECK(nchapters == 0, "no-chapters chapter count is 0");
    CHECK(back_ch == NULL, "no-chapters chapters pointer is NULL");
    free(back);
    fclose(f);
}

static void test_find_keyframe(void)
{
    static const zvx_index_entry entries[] = {
        { 0, 32, 1200, 'V', 1, 0 },
        { 1, 1244, 300, 'V', 0, 0 },
        { 2, 1556, 280, 'V', 0, 0 },
        { 5, 1848, 512, 'A', 1, 0 }, /* audio: must be ignored */
        { 30, 2372, 1100, 'V', 1, 0 },
        { 31, 3484, 290, 'V', 0, 0 },
        { 60, 3786, 1050, 'V', 1, 0 },
    };
    size_t pos = 0;

    CHECK(zvx_index_find_keyframe(entries, 7, 0, &pos) == 0 && pos == 0,
          "find keyframe at exact keyframe 0");
    CHECK(zvx_index_find_keyframe(entries, 7, 30, &pos) == 0 && pos == 4,
          "find keyframe at exact keyframe 30");
    CHECK(zvx_index_find_keyframe(entries, 7, 15, &pos) == 0 && pos == 0,
          "find keyframe between keyframes -> earlier one");
    CHECK(zvx_index_find_keyframe(entries, 7, 45, &pos) == 0 && pos == 4,
          "find keyframe at 45 -> keyframe 30");
    CHECK(zvx_index_find_keyframe(entries, 7, 1000, &pos) == 0 &&
              pos == 6,
          "find keyframe beyond last -> last keyframe");
    CHECK(zvx_index_find_keyframe(entries, 7, 5, &pos) == 0 && pos == 0,
          "find keyframe skips audio entry");
    /* No keyframe at or before the target. */
    {
        static const zvx_index_entry pred_only[] = {
            { 10, 32, 300, 'V', 0, 0 },
            { 11, 344, 280, 'V', 0, 0 },
        };
        CHECK(zvx_index_find_keyframe(pred_only, 2, 11, &pos) != 0,
              "find keyframe with none -> -1");
        CHECK(zvx_index_find_keyframe(NULL, 0, 0, &pos) != 0,
              "find keyframe with no entries -> -1");
    }
}

static void test_no_index(void)
{
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0;
    int rc;

    if (f == NULL) {
        CHECK(0, "no-index tmpfile");
        return;
    }
    /* Plain data, no footer at all. */
    CHECK(fwrite("hello world, no index here", 1, 26, f) == 26,
          "no-index data written");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 1, "file without footer returns 1");
    CHECK(back == NULL && count == 0 && back_ch == NULL &&
              nchapters == 0,
          "no-index outputs are empty");
    fclose(f);

    /* File shorter than a footer. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "short-file tmpfile");
        return;
    }
    CHECK(fwrite("short", 1, 5, f) == 5, "short file written");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 1, "file shorter than footer returns 1");
    fclose(f);
}

static void test_corrupt_footer(void)
{
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0;
    uint8_t foot[16];
    int rc;

    if (f == NULL) {
        CHECK(0, "corrupt-footer tmpfile");
        return;
    }
    /* Some payload, then a "ZVXI" footer with bogus offsets. */
    CHECK(fwrite("0123456789abcdef", 1, 16, f) == 16,
          "corrupt-footer payload written");
    memcpy(foot, "ZVXI", 4);
    foot[4] = 0xf0;
    foot[5] = 0xff;
    foot[6] = 0xff;
    foot[7] = 0xff; /* index_offset = 0xfffffff0 */
    foot[8] = 10;
    foot[9] = 0;
    foot[10] = 0;
    foot[11] = 0; /* index_count = 10 */
    foot[12] = 0;
    foot[13] = 0;
    foot[14] = 0;
    foot[15] = 0; /* metadata_offset = 0 */
    CHECK(fwrite(foot, 1, 16, f) == 16, "corrupt footer written");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == -1, "footer with bogus offsets returns -1");
    fclose(f);

    /* Footer present but the index count field disagrees with the
     * stored count: write a real index, then patch the footer. */
    {
        static const zvx_index_entry entries[] = {
            { 0, 32, 100, 'V', 1, 0 },
        };
        uint8_t pad[256];
        f = tmpfile();
        if (f == NULL) {
            CHECK(0, "count-mismatch tmpfile");
            return;
        }
        memset(pad, 0, sizeof(pad));
        if (fwrite(pad, 1, sizeof(pad), f) != sizeof(pad)) {
            CHECK(0, "count-mismatch pad written");
            fclose(f);
            return;
        }
        if (zvx_write_index(f, entries, 1, NULL, 0) != 0) {
            CHECK(0, "count-mismatch index written");
            fclose(f);
            return;
        }
        /* Footer count lives at file_size - 8. */
        if (fseek(f, -8, SEEK_END) != 0) {
            CHECK(0, "count-mismatch seek");
            fclose(f);
            return;
        }
        {
            uint8_t bad[4] = { 7, 0, 0, 0 };
            if (fwrite(bad, 1, 4, f) != 4) {
                CHECK(0, "count-mismatch patch written");
                fclose(f);
                return;
            }
        }
        rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
        CHECK(rc == -1, "footer count mismatch returns -1");
        fclose(f);
    }
}

static void test_frames_end(void)
{
    static const zvx_index_entry entries[] = {
        { 0, 32, 100, 'V', 1, 0 },
    };
    static const zvx_chapter chapters[] = {
        { 0, (char *)"Start" },
    };
    FILE *f = tmpfile();
    uint8_t pad[256];
    long end;

    if (f == NULL) {
        CHECK(0, "frames-end tmpfile");
        return;
    }
    memset(pad, 0, sizeof(pad));
    CHECK(fwrite(pad, 1, sizeof(pad), f) == sizeof(pad),
          "frames-end pad written");
    CHECK(zvx_write_index(f, entries, 1, chapters, 1) == 0,
          "frames-end index written");
    /* Frames end where the metadata starts: 256. */
    end = zvx_index_frames_end(f);
    CHECK(end == 256, "frames end is the metadata offset");
    fclose(f);

    /* No chapters: frames end at the index offset. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "frames-end-2 tmpfile");
        return;
    }
    if (fwrite(pad, 1, sizeof(pad), f) != sizeof(pad)) {
        CHECK(0, "frames-end-2 pad written");
        fclose(f);
        return;
    }
    CHECK(zvx_write_index(f, entries, 1, NULL, 0) == 0,
          "frames-end-2 index written");
    end = zvx_index_frames_end(f);
    CHECK(end == 256, "frames end is the index offset");
    fclose(f);

    /* No footer at all. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "frames-end-3 tmpfile");
        return;
    }
    if (fwrite(pad, 1, sizeof(pad), f) != sizeof(pad)) {
        CHECK(0, "frames-end-3 pad written");
        fclose(f);
        return;
    }
    end = zvx_index_frames_end(f);
    CHECK(end == -1, "frames end is -1 without footer");
    fclose(f);
}

/* --- compact (container v23) index --- */

/* Minimal v23 file header: 32 bytes, plus 8 with audio. The
 * index reader only checks magic, version and the audio flag. */
static void write_v23_header(FILE *f, int has_audio)
{
    uint8_t hdr[40];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "ZVX1", 4);
    hdr[4] = 23;
    hdr[5] = has_audio ? 0x01 : 0x00;
    hdr[6] = 8;
    fwrite(hdr, 1, has_audio ? 40 : 32, f);
}

/* One compact frame: tag, [explicit frame_no], payload_len
 * (all < 128 here, so one uvarint byte each), payload bytes. */
static void write_v23_frame(FILE *f, uint8_t tag, int explicit_no,
                            uint32_t payload_len)
{
    uint8_t buf[3];
    uint8_t zero = 0;
    uint32_t i;
    buf[0] = tag;
    buf[1] = (uint8_t)payload_len;
    if (explicit_no) {
        buf[1] = 7; /* explicit frame_no 7 */
        buf[2] = (uint8_t)payload_len;
        fwrite(buf, 1, 3, f);
    } else {
        fwrite(buf, 1, 2, f);
    }
    for (i = 0; i < payload_len; i++)
        fwrite(&zero, 1, 1, f);
}

/* Build the standard compact test file: V0 key, V1, A0, V7
 * explicit, with chapters. Returns the frames-end offset. */
static long build_compact_file(FILE *f)
{
    static const zvx_index_entry entries[] = {
        { 0, 40, 100, 'V', 1, 0 },
        { 1, 142, 90, 'V', 0, 0 },
        { 0, 234, 50, 'A', 0, 0 },
        { 7, 286, 80, 'V', 1, 0 },
    };
    static const zvx_chapter chapters[] = {
        { 0, (char *)"Intro" },
        { 7, (char *)"Finale" },
    };
    write_v23_header(f, 1);          /* frames start at 40 */
    write_v23_frame(f, 'V', 0, 100); /* 40..141 */
    write_v23_frame(f, 'V', 0, 90);  /* 142..233 */
    write_v23_frame(f, 'A', 0, 50);  /* 234..285 */
    write_v23_frame(f, 'v', 1, 80);  /* 286..368 */
    if (zvx_write_index_ex(f, entries, 4, chapters, 2, 23) != 0)
        return -1;
    return 369;
}

static void test_compact_roundtrip(void)
{
    static const zvx_index_entry expect[] = {
        { 0, 40, 100, 'V', 1, 0 },
        { 1, 142, 90, 'V', 0, 0 },
        { 0, 234, 50, 'A', 0, 0 },
        { 7, 286, 80, 'V', 1, 0 },
    };
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0, i, pos = 0;
    int rc;
    long frames_end;

    if (f == NULL) {
        CHECK(0, "compact tmpfile");
        return;
    }
    frames_end = build_compact_file(f);
    CHECK(frames_end == 369, "compact index written");
    /* Footer magic marks the compact form. */
    {
        char magic[5] = { 0 };
        CHECK(fseek(f, -16, SEEK_END) == 0 &&
                  fread(magic, 1, 4, f) == 4 &&
                  strcmp(magic, "ZVXJ") == 0,
              "compact footer magic is ZVXJ");
    }
    CHECK(zvx_index_frames_end(f) == frames_end,
          "compact frames end is metadata offset");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 4 && nchapters == 2,
          "compact index read back");
    for (i = 0; i < 4 && i < count; i++) {
        char name[64];
        snprintf(name, sizeof(name), "compact entry %zu matches", i);
        CHECK(back[i].frame_no == expect[i].frame_no &&
                  back[i].offset == expect[i].offset &&
                  back[i].payload_len == expect[i].payload_len &&
                  back[i].type == expect[i].type &&
                  back[i].keyframe == expect[i].keyframe,
              name);
    }
    if (nchapters == 2) {
        CHECK(back_ch[1].start_frame == 7 &&
                  strcmp(back_ch[1].title, "Finale") == 0,
              "compact chapters match");
    }
    CHECK(zvx_index_find_keyframe(back, count, 7, &pos) == 0 &&
              pos == 3,
          "compact find keyframe at explicit frame 7");
    CHECK(zvx_index_find_keyframe(back, count, 5, &pos) == 0 &&
              pos == 0,
          "compact find keyframe before gap");
    for (i = 0; i < nchapters; i++)
        free(back_ch[i].title);
    free(back_ch);
    free(back);
    fclose(f);
}

static void test_compact_fallback(void)
{
    /* Entries out of file order cannot be delta-coded: the
     * writer falls back to the legacy index in the same v23
     * file, and the reader still reads them back. */
    static const zvx_index_entry entries[] = {
        { 1, 142, 90, 'V', 0, 0 },
        { 0, 40, 100, 'V', 1, 0 },
    };
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0;
    int rc;

    if (f == NULL) {
        CHECK(0, "fallback tmpfile");
        return;
    }
    write_v23_header(f, 1);
    write_v23_frame(f, 'V', 0, 100);
    write_v23_frame(f, 'V', 0, 90);
    rc = zvx_write_index_ex(f, entries, 2, NULL, 0, 23);
    CHECK(rc == 1, "out-of-order entries fall back to legacy index");
    {
        char magic[5] = { 0 };
        CHECK(fseek(f, -16, SEEK_END) == 0 &&
                  fread(magic, 1, 4, f) == 4 &&
                  strcmp(magic, "ZVXI") == 0,
              "fallback footer magic is ZVXI");
    }
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 2 && back[0].frame_no == 1 &&
              back[1].frame_no == 0 &&
              back[0].payload_len == 90 &&
              back[1].payload_len == 100,
          "fallback index read back");
    free(back);
    fclose(f);

    /* Zero entries: compact index is just the footer. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "compact-empty tmpfile");
        return;
    }
    write_v23_header(f, 0);
    rc = zvx_write_index_ex(f, NULL, 0, NULL, 0, 23);
    CHECK(rc == 0, "compact empty index written");
    CHECK(zvx_index_frames_end(f) == 32,
          "compact empty frames end is header end");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 0, "compact empty index read back");
    free(back);
    fclose(f);
}

static void test_compact_corrupt(void)
{
    /* Patch one byte of a valid compact file at a time; every
     * patch must be rejected cleanly. Offsets: the index starts
     * after the metadata; read it from the footer instead of
     * hard-coding. */
    static const struct {
        const char *name;
        int where; /* 0 = header version, 1 = index byte 0 (delta),
                      2 = index byte 1 (flags), 3 = footer count */
        int byte;
    } patch[] = {
        { "compact index in v22 file", 0, 22 },
        { "first delta into header", 1, 8 },
        { "reserved flag bits", 2, 0x08 },
        { "footer count too large", 3, 9 },
    };
    size_t i;

    for (i = 0; i < 4; i++) {
        FILE *f = tmpfile();
        zvx_index_entry *back = NULL;
        zvx_chapter *back_ch = NULL;
        size_t count = 0, nchapters = 0;
        long index_offset = -1;
        char name[80];
        int rc;

        snprintf(name, sizeof(name), "compact corrupt: %s",
                 patch[i].name);
        if (f == NULL || build_compact_file(f) < 0) {
            CHECK(0, name);
            if (f != NULL)
                fclose(f);
            continue;
        }
        if (fseek(f, -12, SEEK_END) == 0) {
            uint8_t b[4];
            if (fread(b, 1, 4, f) == 4)
                index_offset = (long)(b[0] | (b[1] << 8) |
                                      (b[2] << 16) |
                                      ((uint32_t)b[3] << 24));
        }
        switch (patch[i].where) {
        case 0:
            fseek(f, 4, SEEK_SET);
            break;
        case 1:
            fseek(f, index_offset, SEEK_SET);
            break;
        case 2:
            fseek(f, index_offset + 1, SEEK_SET);
            break;
        default:
            fseek(f, -8, SEEK_END);
            break;
        }
        fputc(patch[i].byte, f);
        rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
        CHECK(rc == -1 && back == NULL, name);
        free(back);
        fclose(f);
    }
}


/* --- packed (container v24) index --- */

/* Minimal v24 header with audio: 64x64, 30/1 fps, packed
 * video byte 0, 48000 Hz 2-channel 16-bit audio. 15 bytes. */
static void write_v24_header(FILE *f)
{
    static const uint8_t hdr[] = {
        'Z', 'V', 'X', '1', 24, 0x01, /* magic, version, audio */
        64, 64, 30, 1, 0x00,         /* w h fps packed */
        0x80, 0xf7, 0x02,            /* 48000 uvarint */
        0x01                          /* 2 channels, 16-bit */
    };
    fwrite(hdr, 1, sizeof(hdr), f);
}

static void write_uvarint_test(FILE *f, uint32_t v)
{
    do {
        uint8_t b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v != 0)
            b = (uint8_t)(b | 0x80u);
        fputc(b, f);
    } while (v != 0);
}

/* One packed v24 frame: (payload_len << 2) | tag, [frame_no],
 * payload bytes. */
static void write_v24_frame(FILE *f, int is_audio, int explicit_no,
                            uint32_t frame_no, uint32_t payload_len)
{
    uint32_t i;
    write_uvarint_test(f, (payload_len << 2) |
                              (is_audio ? 1u : 0u) |
                              (explicit_no ? 2u : 0u));
    if (explicit_no)
        write_uvarint_test(f, frame_no);
    for (i = 0; i < payload_len; i++)
        fputc(0, f);
}

/* V0 key, V1, A0, V7 explicit, with chapters; frames tile
 * [15, 344). Returns frames-end offset. */
static long build_packed_file(FILE *f)
{
    static const zvx_index_entry entries[] = {
        { 0, 15, 100, 'V', 1, 0 },
        { 1, 117, 90, 'V', 0, 0 },
        { 0, 209, 50, 'A', 0, 0 },
        { 7, 261, 80, 'V', 1, 0 },
    };
    static const zvx_chapter chapters[] = {
        { 0, (char *)"Intro" },
        { 7, (char *)"Finale" },
    };
    write_v24_header(f);
    write_v24_frame(f, 0, 0, 0, 100);
    write_v24_frame(f, 0, 0, 0, 90);
    write_v24_frame(f, 1, 0, 0, 50);
    write_v24_frame(f, 0, 1, 7, 80);
    if (ftell(f) != 344)
        return -1;
    if (zvx_write_index_ex(f, entries, 4, chapters, 2, 24) != 0)
        return -1;
    return 344;
}

static void free_index_result(zvx_index_entry *entries,
                              zvx_chapter *chapters, size_t nch)
{
    size_t i;
    for (i = 0; i < nch; i++)
        free(chapters[i].title);
    free(chapters);
    free(entries);
}

static void test_packed_roundtrip(void)
{
    static const zvx_index_entry expect[] = {
        { 0, 15, 100, 'V', 1, 0 },
        { 1, 117, 90, 'V', 0, 0 },
        { 0, 209, 50, 'A', 0, 0 },
        { 7, 261, 80, 'V', 1, 0 },
    };
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0, i, pos = 0;
    int rc;

    if (f == NULL) {
        CHECK(0, "packed tmpfile");
        return;
    }
    CHECK(build_packed_file(f) == 344, "packed index written");
    CHECK(zvx_index_frames_end(f) == 344,
          "packed frames end is metadata start");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 4 && nchapters == 2,
          "packed index read back");
    for (i = 0; i < 4 && i < count; i++) {
        char name[64];
        snprintf(name, sizeof(name), "packed entry %zu matches", i);
        CHECK(back[i].frame_no == expect[i].frame_no &&
                  back[i].offset == expect[i].offset &&
                  back[i].payload_len == expect[i].payload_len &&
                  back[i].type == expect[i].type &&
                  back[i].keyframe == expect[i].keyframe,
              name);
    }
    if (nchapters == 2)
        CHECK(back_ch[1].start_frame == 7 &&
                  strcmp(back_ch[1].title, "Finale") == 0,
              "packed chapters match");
    CHECK(zvx_index_find_keyframe(back, count, 5, &pos) == 0 &&
              pos == 0,
          "packed find keyframe before gap");
    free_index_result(back, back_ch, nchapters);
    fclose(f);
}

static void test_packed_fallback_empty(void)
{
    /* A subset index cannot tile: legacy fallback in v24. */
    static const zvx_index_entry subset[] = {
        { 1, 117, 90, 'V', 0, 0 },
    };
    static const zvx_chapter chapters[] = {
        { 0, (char *)"Only" },
    };
    FILE *f = tmpfile();
    zvx_index_entry *back = NULL;
    zvx_chapter *back_ch = NULL;
    size_t count = 0, nchapters = 0;
    int rc;

    if (f == NULL) {
        CHECK(0, "packed fallback tmpfile");
        return;
    }
    write_v24_header(f);
    write_v24_frame(f, 0, 0, 0, 100);
    write_v24_frame(f, 0, 0, 0, 90);
    rc = zvx_write_index_ex(f, subset, 1, NULL, 0, 24);
    CHECK(rc == 1, "subset entries fall back to legacy index");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 1 && back[0].frame_no == 1 &&
              back[0].payload_len == 90,
          "packed fallback index read back");
    free_index_result(back, back_ch, nchapters);
    back = NULL;
    back_ch = NULL;
    fclose(f);

    /* Empty index, no frames: packed form. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "packed empty tmpfile");
        return;
    }
    write_v24_header(f);
    rc = zvx_write_index_ex(f, NULL, 0, NULL, 0, 24);
    CHECK(rc == 0, "packed empty index written");
    CHECK(zvx_index_frames_end(f) == 15,
          "packed empty frames end is header end");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 0 && nchapters == 0,
          "packed empty index read back");
    free_index_result(back, back_ch, nchapters);
    back = NULL;
    back_ch = NULL;
    fclose(f);

    /* Chapters only, no frames. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "packed chapters-only tmpfile");
        return;
    }
    write_v24_header(f);
    rc = zvx_write_index_ex(f, NULL, 0, chapters, 1, 24);
    CHECK(rc == 0, "packed chapters-only index written");
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 0 && count == 0 && nchapters == 1 &&
              strcmp(back_ch[0].title, "Only") == 0,
          "packed chapters-only index read back");
    free_index_result(back, back_ch, nchapters);
    fclose(f);

    /* No trailer at all: last payload byte 0 is not a
     * plausible tail_len, so this is "no index", not corrupt. */
    f = tmpfile();
    if (f == NULL) {
        CHECK(0, "packed no-index tmpfile");
        return;
    }
    write_v24_header(f);
    write_v24_frame(f, 0, 0, 0, 100);
    rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
    CHECK(rc == 1, "v24 file without trailer returns 1");
    CHECK(zvx_index_frames_end(f) == -1,
          "v24 frames end is -1 without trailer");
    fclose(f);
}

static void test_packed_corrupt(void)
{
    /* Patch one byte of a valid packed file at a time. The
     * metadata region is 27 bytes and the index 8 bytes
     * (entries 1+2+2+3), footer 3 bytes: file size 382. */
    static const struct {
        const char *name;
        long offset; /* absolute, or negative from EOF */
        int byte;
        int expect;  /* read_index return */
    } patch[] = {
        { "tail_len out of range", -1, 12, 1 },
        { "first delta nonzero", 344 + 27, 10, -1 },
        { "metadata_len non-canonical", -3, 0x9b, -2 },
        { "index_len too large", -2, 0x7f, -2 },
    };
    size_t i;

    for (i = 0; i < 4; i++) {
        FILE *f = tmpfile();
        zvx_index_entry *back = NULL;
        zvx_chapter *back_ch = NULL;
        size_t count = 0, nchapters = 0;
        char name[80];
        int rc;

        snprintf(name, sizeof(name), "packed corrupt: %s",
                 patch[i].name);
        if (f == NULL || build_packed_file(f) < 0) {
            CHECK(0, name);
            if (f != NULL)
                fclose(f);
            continue;
        }
        if (patch[i].offset < 0)
            fseek(f, patch[i].offset, SEEK_END);
        else
            fseek(f, patch[i].offset, SEEK_SET);
        fputc(patch[i].byte, f);
        rc = zvx_read_index(f, &back, &count, &back_ch, &nchapters);
        if (patch[i].expect == -2)
            CHECK(rc != 0 && back == NULL, name);
        else
            CHECK(rc == patch[i].expect && back == NULL, name);
        free_index_result(back, back_ch, nchapters);
        fclose(f);
    }
}

int main(void)
{
    test_roundtrip();
    test_no_chapters();
    test_find_keyframe();
    test_no_index();
    test_corrupt_footer();
    test_frames_end();
    test_compact_roundtrip();
    test_compact_fallback();
    test_compact_corrupt();
    test_packed_roundtrip();
    test_packed_fallback_empty();
    test_packed_corrupt();

    if (failures == 0) {
        printf("all tests passed\n");
        return 0;
    }
    printf("%d test(s) failed\n", failures);
    return 1;
}
