#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <exec/io.h>
#include <devices/printer.h>
#include <devices/prtbase.h>
#include <graphics/gfx.h>
#include <graphics/layers.h>
#include <graphics/clip.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <proto/dos.h>

#include "print.h"

#define STRIP 128                     /* for measuring the printed size */
#define MAX_SHEET 1600                /* most page lines on one sheet */

static const char *printer_error(int e)
{
    switch (e) {
    case PDERR_CANCEL:          return "Printing was cancelled.";
    case PDERR_NOTGRAPHICS:     return "The printer chosen in Prefs/Printer can't print graphics.";
    case PDERR_BADDIMENSION:    return "The page is the wrong size for the printer.";
    case PDERR_INTERNALMEMORY:
    case PDERR_BUFFERMEMORY:    return "Not enough memory to print.";
    case PDERR_BADPREFERENCES:  return "The printer settings are damaged; check Prefs/Printer.";
    default:                    return NULL;
    }
}

/* SetEnv Walkabout/PrintDebug 1: also save each sheet as it was rendered
   (pens and their colours) to T:print<n>.ppm, for checking on a PC. */
static void debug_save(struct RastPort *rp, struct Screen *scr, int w, int h, int n)
{
    char name[40], v[4];
    BPTR fh;
    int x, y;
    if (GetVar((CONST_STRPTR)"Walkabout/PrintDebug", (STRPTR)v, sizeof(v), 0) <= 0)
        return;
    snprintf(name, sizeof(name), "T:print%d.ppm", n);
    if (!(fh = Open((CONST_STRPTR)name, MODE_NEWFILE)))
        return;
    FPrintf(fh, (CONST_STRPTR)"P6 %ld %ld 255\n", (LONG)w, (LONG)h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            ULONG rgb[3];
            UBYTE c[3];
            GetRGB32(scr->ViewPort.ColorMap, (ULONG)ReadPixel(rp, x, y), 1, rgb);
            c[0] = rgb[0] >> 24; c[1] = rgb[1] >> 24; c[2] = rgb[2] >> 24;
            Write(fh, c, 3);
        }
    Close(fh);
}

static int dump(struct IODRPReq *req, struct RastPort *rp, struct Screen *scr,
                int width, int height, UWORD special)
{
    req->io_Command = PRD_DUMPRPORT;
    req->io_RastPort = rp;
    req->io_ColorMap = scr->ViewPort.ColorMap;
    req->io_Modes = GetVPModeID(&scr->ViewPort);
    req->io_SrcX = 0;
    req->io_SrcY = 0;
    req->io_SrcWidth = (UWORD)width;
    req->io_SrcHeight = (UWORD)height;
    req->io_DestCols = 0;
    req->io_DestRows = 0;
    req->io_Special = special | SPECIAL_FULLCOLS | SPECIAL_ASPECT;
    return DoIO((struct IORequest *)req);
}

int print_page(Page *pg, struct Screen *scr, int width,
               PrintProgressFn progress, void *userdata, char *err, int errlen)
{
    struct MsgPort *port = NULL;
    struct IODRPReq *req = NULL;
    struct BitMap *bm = NULL;
    struct Layer_Info *li = NULL;
    struct Layer *layer = NULL;
    BOOL dev_open = FALSE, first = TRUE;
    long height = page_height(pg), y, sheet_lines, sheet_h;
    int depth, rc = -1, sheet = 1;

    err[0] = '\0';
    if (!pg->doc || width <= 0 || height <= 0) {
        snprintf(err, (size_t)errlen, "There is nothing to print.");
        return -1;
    }

    if (!(port = CreateMsgPort()) ||
        !(req = (struct IODRPReq *)CreateIORequest(port, sizeof(struct IODRPReq)))) {
        snprintf(err, (size_t)errlen, "Not enough memory to print.");
        goto done;
    }
    if (OpenDevice((CONST_STRPTR)"printer.device", 0, (struct IORequest *)req, 0) != 0) {
        snprintf(err, (size_t)errlen, "Can't open printer.device. Check Prefs/Printer.");
        goto done;
    }
    dev_open = TRUE;

    depth = (int)GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
    if (depth > 8)
        depth = 8;
    if (!(bm = AllocBitMap((ULONG)width, STRIP, (ULONG)depth, BMF_CLEAR, NULL)) ||
        !(li = NewLayerInfo()) ||
        !(layer = CreateUpfrontLayer(li, bm, 0, 0, width - 1, STRIP - 1, LAYERSIMPLE, NULL))) {
        snprintf(err, (size_t)errlen, "Not enough memory to print.");
        goto done;
    }


    /* How many page lines fit on a sheet: ask the driver how tall a strip
       comes out at full width, without printing it. */
    sheet_lines = height;
    if (dump(req, layer->rp, scr, width, STRIP, SPECIAL_NOPRINT) == 0 && req->io_DestRows > 0) {
        struct PrinterData *pd = (struct PrinterData *)req->io_Device;
        struct PrinterExtendedData *ped = &pd->pd_SegmentData->ps_PED;
        long dots = ped->ped_MaxYDots;
        if (dots <= 0 || dots > ped->ped_YDotsInch * 14L)
            dots = ped->ped_YDotsInch * 10L;            /* about a sheet, less margins */
        if (dots > 0)
            sheet_lines = dots * STRIP / req->io_DestRows;
        if (sheet_lines < STRIP)
            sheet_lines = STRIP;
    }
    if (sheet_lines > MAX_SHEET)
        sheet_lines = MAX_SHEET;

    /* Each sheet is rendered whole and sent as one dump: drivers such as
       PostScript place every dump on its own, so strips can't be stacked. */
    DeleteLayer(0, layer);
    layer = NULL;
    FreeBitMap(bm);
    bm = NULL;
    sheet_h = sheet_lines < height ? sheet_lines : height;
    {
        long lines = sheet_h;
        if (!(bm = AllocBitMap((ULONG)width, (ULONG)lines, (ULONG)depth, BMF_CLEAR, NULL)) ||
            !(layer = CreateUpfrontLayer(li, bm, 0, 0, width - 1, lines - 1, LAYERSIMPLE, NULL))) {
            snprintf(err, (size_t)errlen, "Not enough memory to print a sheet %ld lines tall.", lines);
            goto done;
        }
    }

    y = 0;
    while (y < height) {
        long end = y + sheet_lines;
        if (end >= height) {
            end = height;
        } else {
            long b = page_break_before(pg, end);
            if (b > y + sheet_lines / 2)
                end = b;
        }
        {
            /* Every sheet is sent at the same height, the last one padded
               with white, so drivers that fit the picture to the paper
               print all sheets at the same size. */
            int h = (int)sheet_h;
            int e;

            page_render(pg, layer->rp, layer, width, y, h, end);
            debug_save(layer->rp, scr, width, h, sheet);
            e = dump(req, layer->rp, scr, width, h, first ? 0 : SPECIAL_TRUSTME);
            first = FALSE;
            if (e != 0) {
                const char *m = printer_error(e);
                if (m)
                    snprintf(err, (size_t)errlen, "%s", m);
                else
                    snprintf(err, (size_t)errlen, "The printer reported error %d.", e);
                rc = e == PDERR_CANCEL ? 1 : -1;
                goto done;
            }
            y = end;
            if (progress && progress(userdata, y, height, sheet)) {
                rc = 1;
                goto done;
            }
        }
        sheet++;
    }
    rc = 0;

done:
    if (layer)
        DeleteLayer(0, layer);
    if (li)
        DisposeLayerInfo(li);
    if (bm)
        FreeBitMap(bm);
    if (dev_open)
        CloseDevice((struct IORequest *)req);
    if (req)
        DeleteIORequest((struct IORequest *)req);
    if (port)
        DeleteMsgPort(port);
    return rc;
}
