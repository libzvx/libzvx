/* zvxdec - decode a .zvx file back to raw video (skeleton v0.1). */
#include <stdio.h>
#include <string.h>

#include "zvx/zvx.h"

int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "--version") == 0) {
        printf("zvxdec %s (libzvx %s)\n",
               zvx_version_string(), zvx_version_string());
        return 0;
    }
    fprintf(stderr, "zvxdec: decoder not implemented yet (v0.2)\n");
    return 1;
}
