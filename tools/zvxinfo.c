/* zvxinfo - print the header of a .zvx file (skeleton v0.1). */
#include <stdio.h>
#include <string.h>

#include "zvx/zvx.h"

int main(int argc, char **argv)
{
    FILE *f;
    uint8_t magic[ZVX_MAGIC_LEN];
    int rc;

    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxinfo %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    f = fopen(argv[1], "rb");
    if (f == NULL) {
        fprintf(stderr, "zvxinfo: cannot open %s\n", argv[1]);
        return 1;
    }
    if (fread(magic, 1, sizeof(magic), f) != sizeof(magic)) {
        fprintf(stderr, "zvxinfo: %s is too short for a ZVX file\n", argv[1]);
        fclose(f);
        return 1;
    }
    fclose(f);
    rc = zvx_check_magic(magic, sizeof(magic));
    if (rc == ZVX_OK)
        printf("%s: ZVX file (magic OK, v0.1 reader: header parsing lands in v0.2)\n", argv[1]);
    else
        printf("%s: not a ZVX file (bad magic)\n", argv[1]);
    return rc == ZVX_OK ? 0 : 1;
}
