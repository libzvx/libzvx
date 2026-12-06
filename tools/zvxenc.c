/* zvxenc - encode raw video into a .zvx file (skeleton v0.1). */
#include <stdio.h>
#include <string.h>

#include "zvx/zvx.h"

static void usage(const char *prog)
{
    fprintf(stderr,
        "zvxenc %s - ZVX lossless video encoder (skeleton)\n"
        "usage: %s -w <width> -h <height> -o <out.zvx> <in.raw>\n"
        "\n"
        "The encoder itself lands in v0.2; this build only checks\n"
        "arguments and reports the library version.\n",
        zvx_version_string(), prog);
}

int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxenc %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0) {
        usage(argv[0]);
        return 0;
    }
    fprintf(stderr, "zvxenc: encoder not implemented yet (v0.2)\n");
    usage(argv[0]);
    return 1;
}
