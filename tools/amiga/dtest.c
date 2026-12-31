/* DTest FILE - try BoingBrowse's datatypes picture decoding on a file and
   report each step. For diagnosing image problems on a test machine. */

#include <stdio.h>
#include <stdlib.h>

#include <exec/types.h>
#include <intuition/intuition.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/datatypes.h>
#include <clib/alib_protos.h>

struct Library *DataTypesBase;

int main(int argc, char **argv)
{
    struct Screen *scr;
    Object *o;
    struct BitMapHeader *bmh = NULL;
    struct BitMap *bm = NULL;
    ULONG ncolors = 0, *cregs = NULL, r;
    BPTR fh;
    LONG len;
    UBYTE *buf;
    int mem = argc > 2;

    if (argc < 2) { printf("Usage: DTest FILE [MEM]\n"); return 10; }
    DataTypesBase = OpenLibrary((CONST_STRPTR)"datatypes.library", 39);
    printf("datatypes.library %ld.%ld\n", DataTypesBase ? (long)DataTypesBase->lib_Version : -1L,
           DataTypesBase ? (long)DataTypesBase->lib_Revision : 0L);
    if (!DataTypesBase) return 20;
    scr = LockPubScreen(NULL);

    fh = Open((CONST_STRPTR)argv[1], MODE_OLDFILE);
    if (!fh) { printf("can't open\n"); return 20; }
    Seek(fh, 0, OFFSET_END);
    len = Seek(fh, 0, OFFSET_BEGINNING);
    buf = malloc(len);
    Read(fh, buf, len);
    Close(fh);
    printf("%ld bytes, mode %s\n", (long)len, mem ? "memory" : "file");

    if (mem)
        o = NewDTObject(NULL, DTA_SourceType, DTST_MEMORY, DTA_SourceAddress, (ULONG)buf,
                        DTA_SourceSize, (ULONG)len, DTA_GroupID, GID_PICTURE,
                        PDTA_Remap, TRUE, PDTA_Screen, (ULONG)scr, PDTA_DestMode, PMODE_V43,
                        PDTA_UseFriendBitMap, TRUE, TAG_END);
    else
        o = NewDTObject((APTR)argv[1], DTA_GroupID, GID_PICTURE,
                        PDTA_Remap, TRUE, PDTA_Screen, (ULONG)scr, PDTA_DestMode, PMODE_V43,
                        PDTA_UseFriendBitMap, TRUE, TAG_END);
    printf("NewDTObject: %p (IoErr %ld)\n", (void *)o, (long)IoErr());
    if (o) {
        GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, PDTA_CRegs, (ULONG)&cregs,
                   PDTA_NumColors, (ULONG)&ncolors, TAG_END);
        if (bmh)
            printf("bmh %ux%u depth %u masking %u transparent %u, %lu colours\n",
                   bmh->bmh_Width, bmh->bmh_Height, bmh->bmh_Depth, bmh->bmh_Masking,
                   bmh->bmh_Transparent, (unsigned long)ncolors);
        r = DoMethod(o, DTM_PROCLAYOUT, 0UL, 1UL);
        printf("DTM_PROCLAYOUT: %lu\n", (unsigned long)r);
        GetDTAttrs(o, PDTA_DestBitMap, (ULONG)&bm, TAG_END);
        printf("DestBitMap %p", (void *)bm);
        if (!bm) {
            GetDTAttrs(o, PDTA_BitMap, (ULONG)&bm, TAG_END);
            printf(", BitMap %p", (void *)bm);
        }
        if (bm)
            printf(" %lux%lu depth %lu", (unsigned long)GetBitMapAttr(bm, BMA_WIDTH),
                   (unsigned long)GetBitMapAttr(bm, BMA_HEIGHT), (unsigned long)GetBitMapAttr(bm, BMA_DEPTH));
        printf("\n");
        DisposeDTObject(o);
    }
    UnlockPubScreen(NULL, scr);
    CloseLibrary(DataTypesBase);
    return 0;
}
