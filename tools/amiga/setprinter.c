/* Test helper: choose the PostScript printer driver on the parallel port,
   in colour, by writing ENV: and ENVARC: Sys/printer.prefs and
   printergfx.prefs (what Prefs/Printer and Prefs/PrinterGfx would save).
   Usage: SetPrinter [driver] */
#include <string.h>
#include <exec/types.h>
#include <prefs/prefhdr.h>
#include <prefs/printertxt.h>
#include <prefs/printergfx.h>
#include <proto/exec.h>
#include <proto/dos.h>

static BPTR fh;
static void put(const void *p, LONG n) { Write(fh, (APTR)p, n); }
static void chunk(ULONG id, const void *p, LONG n)
{
    put(&id, 4); put(&n, 4); put(p, n);
    if (n & 1) put("", 1);
}

static void write_prefs(const char *name, ULONG id1, const void *d1, LONG n1, ULONG id2, const void *d2, LONG n2)
{
    struct PrefHeader ph = { 0, 0, 0 };
    ULONG form = ID_FORM, pref = ID_PREF, prhd = ID_PRHD;
    LONG size = 4 + 8 + 6 + 8 + ((n1 + 1) & ~1) + (d2 ? 8 + ((n2 + 1) & ~1) : 0);
    LONG phs = 6;
    if (!(fh = Open((CONST_STRPTR)name, MODE_NEWFILE))) {
        Printf("Can't write %s\n", (ULONG)name);
        return;
    }
    put(&form, 4); put(&size, 4); put(&pref, 4);
    put(&prhd, 4); put(&phs, 4); put(&ph.ph_Version, 1); put(&ph.ph_Type, 1); put(&ph.ph_Flags, 4);
    chunk(id1, d1, n1);
    if (d2)
        chunk(id2, d2, n2);
    Close(fh);
}

int main(int argc, char **argv)
{
    static struct PrinterTxtPrefs pt;
    static struct PrinterUnitPrefs pu;
    static struct PrinterGfxPrefs pg;
    const char *drv = argc > 1 ? argv[1] : "PostScript";
    int i;

    strncpy((char *)pt.pt_Driver, drv, DRIVERNAMESIZE - 1);
    pt.pt_Port = PP_PARALLEL;
    pt.pt_PaperType = PT_SINGLE;
    pt.pt_PaperSize = PS_US_LETTER;
    pt.pt_PaperLength = 66;
    pt.pt_LeftMargin = 5;
    pt.pt_RightMargin = 75;
    strcpy((char *)pu.pu_DeviceName, "parallel");   /* printer.device adds ".device" */

    pg.pg_Aspect = PA_HORIZONTAL;
    pg.pg_Shade = PS_COLOR;
    pg.pg_Image = PI_POSITIVE;
    pg.pg_Threshold = 7;
    pg.pg_Dimensions = PD_IGNORE;
    pg.pg_Dithering = PD_ORDERED;
    pg.pg_PrintDensity = 1;

    for (i = 0; i < 2; i++) {
        const char *dir = i ? "ENVARC:Sys/" : "ENV:Sys/";
        char name[64];
        strcpy(name, dir); strcat(name, "printer.prefs");
        write_prefs(name, ID_PTXT, &pt, sizeof(pt), ID_PUNT, &pu, sizeof(pu));
        strcpy(name, dir); strcat(name, "printergfx.prefs");
        write_prefs(name, ID_PGFX, &pg, sizeof(pg), 0, NULL, 0);
    }
    Printf("Printer: %s on parallel.device, colour\n", (ULONG)drv);
    return 0;
}
