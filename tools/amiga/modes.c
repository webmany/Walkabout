/* Modes: list the screen modes (ID, size, depth, name), for scripted tests.
   "Modes WB <id>" also writes ENV: and ENVARC:Sys/screenmode.prefs for
   that mode, so Workbench uses it from the next boot. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#include <graphics/displayinfo.h>
#include <prefs/prefhdr.h>
#include <prefs/screenmode.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/dos.h>

static void put32(unsigned char *p, ULONG v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put16(unsigned char *p, UWORD v) { p[0] = v >> 8; p[1] = v; }

static int write_prefs(const char *file, ULONG id, UWORD w, UWORD h, UWORD depth)
{
    /* FORM PREF { PRHD (6) , SCRM (28) } */
    unsigned char b[12 + 8 + 6 + 8 + 28];
    BPTR fh;
    memset(b, 0, sizeof(b));
    memcpy(b, "FORM", 4); put32(b + 4, sizeof(b) - 8); memcpy(b + 8, "PREF", 4);
    memcpy(b + 12, "PRHD", 4); put32(b + 16, 6);
    memcpy(b + 26, "SCRM", 4); put32(b + 30, 28);
    /* sm_Reserved[4] (16 bytes), DisplayID, Width, Height, Depth, Control */
    put32(b + 34 + 16, id); put16(b + 34 + 20, w); put16(b + 34 + 22, h);
    put16(b + 34 + 24, depth); put16(b + 34 + 26, 1);   /* AUTOSCROLL */
    if (!(fh = Open((CONST_STRPTR)file, MODE_NEWFILE)))
        return 1;
    Write(fh, b, sizeof(b));
    Close(fh);
    return 0;
}

int main(int argc, char **argv)
{
    ULONG id = INVALID_ID;
    if (argc == 4 && !strcmp(argv[1], "WB")) {
        ULONG want = strtoul(argv[2], NULL, 16);
        int depth = atoi(argv[3]);
        struct DimensionInfo dim;
        if (!GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof(dim), DTAG_DIMS, want)) {
            printf("No mode %08lx\n", (unsigned long)want);
            return 10;
        }
        {
            UWORD w = dim.Nominal.MaxX - dim.Nominal.MinX + 1, h = dim.Nominal.MaxY - dim.Nominal.MinY + 1;
            if (write_prefs("ENV:Sys/screenmode.prefs", want, w, h, (UWORD)depth) ||
                write_prefs("ENVARC:Sys/screenmode.prefs", want, w, h, (UWORD)depth))
                return 10;
            printf("Workbench: %08lx %dx%d, depth %d (from the next boot)\n", (unsigned long)want, w, h, depth);
        }
        return 0;
    }
    while ((id = NextDisplayInfo(id)) != INVALID_ID) {
        struct NameInfo name;
        struct DimensionInfo dim;
        if (!GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof(dim), DTAG_DIMS, id))
            continue;
        if (!GetDisplayInfoData(NULL, (UBYTE *)&name, sizeof(name), DTAG_NAME, id))
            strcpy((char *)name.Name, "?");
        printf("%08lx %4dx%-4d depth %2d  %s\n", (unsigned long)id,
               dim.Nominal.MaxX - dim.Nominal.MinX + 1, dim.Nominal.MaxY - dim.Nominal.MinY + 1,
               dim.MaxDepth, name.Name);
    }
    return 0;
}
