/* Where a title's compiled shaders are kept: <save dir>/shadercache/<title id>, made when it is not there. */
#ifndef XBOXRECOMP_NV2A_SHADER_DIR_H
#define XBOXRECOMP_NV2A_SHADER_DIR_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

extern ptrdiff_t xbox_GetMemoryOffset(void);
extern const char *xbox_path_save_dir_utf8(void);

/* 0: there is no save directory. Once the title is in memory: its ID is in the XBE's certificate (header mapped at
 * 0x10000, the certificate's address at +0x118, the ID at +8 in it). */
static inline int nv2a_shader_dir(char *out, size_t n)
{
    const char *save = xbox_path_save_dir_utf8();
    const uint8_t *mem = (const uint8_t *)xbox_GetMemoryOffset();
    uint32_t cert = 0, id = 0;
    char *q;

    if (!save || !save[0])
        return 0;
    memcpy(&cert, mem + 0x00010118u, 4);
    if (cert >= 0x00010000u && cert < 0x04000000u)
        memcpy(&id, mem + cert + 8, 4);
    snprintf(out, n, "%s/shadercache/%08X", save, id);
    for (q = out + 1; *q; q++)
        if (*q == '/') {
            *q = 0;
            mkdir(out, 0755);
            *q = '/';
        }
    mkdir(out, 0755);
    return 1;
}

#endif
