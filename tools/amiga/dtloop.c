/* DTLoop FILE [N]: decode a picture N times (default 30) the way Walkabout
   does (from memory, or if the datatypes refuse that, from a file in T:
   which is then deleted: a failed delete means a lock was left on it), and report free memory and the number of tasks
   before and after, to tell leaks in the datatypes from Walkabout's. */
#include <stdio.h>
#include <stdlib.h>
#include <exec/types.h>
#include <exec/execbase.h>
#include <intuition/intuition.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/datatypes.h>
#include <clib/alib_protos.h>

struct Library *DataTypesBase;
extern struct ExecBase *SysBase;

static int tasks(void)
{
    struct Node *n;
    int c = 1;
    Forbid();
    for (n = SysBase->TaskReady.lh_Head; n->ln_Succ; n = n->ln_Succ) c++;
    for (n = SysBase->TaskWait.lh_Head; n->ln_Succ; n = n->ln_Succ) c++;
    Permit();
    return c;
}

static int undeleted;                      /* temp files still locked */

static int decode(UBYTE *buf, LONG len, struct Screen *scr)
{
    Object *o = NewDTObject(NULL, DTA_SourceType, DTST_MEMORY, DTA_SourceAddress, (ULONG)buf,
                            DTA_SourceSize, (ULONG)len, DTA_GroupID, GID_PICTURE,
                            PDTA_Remap, TRUE, PDTA_Screen, (ULONG)scr, PDTA_DestMode, PMODE_V43,
                            PDTA_UseFriendBitMap, TRUE, PDTA_FreeSourceBitMap, TRUE,
                            OBP_Precision, PRECISION_IMAGE, TAG_END);
    static const char *name = "T:DTLoop.tmp";
    BPTR fh;
    if (o) {
        DoMethod(o, DTM_PROCLAYOUT, 0UL, 1UL);
        DisposeDTObject(o);
        return 1;
    }
    if (!(fh = Open((CONST_STRPTR)name, MODE_NEWFILE)))
        return 0;
    Write(fh, buf, len);
    Close(fh);
    o = NewDTObject((APTR)name, DTA_SourceType, DTST_FILE, DTA_GroupID, GID_PICTURE,
                    PDTA_Remap, TRUE, PDTA_Screen, (ULONG)scr, PDTA_DestMode, PMODE_V43,
                    PDTA_UseFriendBitMap, TRUE, PDTA_FreeSourceBitMap, TRUE,
                    OBP_Precision, PRECISION_IMAGE, TAG_END);
    if (o) {
        DoMethod(o, DTM_PROCLAYOUT, 0UL, 1UL);
        DisposeDTObject(o);
    }
    if (!DeleteFile((CONST_STRPTR)name))
        undeleted++;
    return o != NULL;
}

int main(int argc, char **argv)
{
    struct Screen *scr;
    BPTR fh;
    LONG len;
    UBYTE *buf;
    int n = argc > 2 ? atoi(argv[2]) : 30, i, ok = 0;
    ULONG m0, m1;
    int t0, t1;

    if (argc < 2) { printf("Usage: DTLoop FILE [N]\n"); return 10; }
    if (!(DataTypesBase = OpenLibrary((CONST_STRPTR)"datatypes.library", 39))) return 20;
    scr = LockPubScreen(NULL);
    if (!(fh = Open((CONST_STRPTR)argv[1], MODE_OLDFILE))) { printf("can't open\n"); return 20; }
    Seek(fh, 0, OFFSET_END);
    len = Seek(fh, 0, OFFSET_BEGINNING);
    buf = malloc(len);
    Read(fh, buf, len);
    Close(fh);

    decode(buf, len, scr);                 /* warm-up: loads the datatypes */
    Delay(50);
    t0 = tasks();
    m0 = AvailMem(MEMF_ANY);
    for (i = 0; i < n; i++)
        ok += decode(buf, len, scr);
    Delay(100);                            /* let any helper tasks finish */
    t1 = tasks();
    m1 = AvailMem(MEMF_ANY);
    printf("%s: %d/%d decoded; free memory %ld -> %ld (%+ld bytes, %+ld per picture); tasks %d -> %d; "
           "temp file still locked after %d\n",
           argv[1], ok, n, (long)m0, (long)m1, (long)m1 - (long)m0,
           n ? ((long)m1 - (long)m0) / n : 0L, t0, t1, undeleted);
    free(buf);
    UnlockPubScreen(NULL, scr);
    CloseLibrary(DataTypesBase);
    return 0;
}
