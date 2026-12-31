#include <string.h>

#include <exec/types.h>
#include <graphics/gfxmacros.h>
#include <graphics/regions.h>
#include <graphics/view.h>
#include <libraries/diskfont.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <proto/diskfont.h>

#include "page.h"

extern struct Library *DiskfontBase;    /* opened in main.c (may be NULL) */

/* Netscape 3's defaults were a Times-like proportional font and a Courier-like
   fixed one; both come with AmigaOS. Index: [fixed][size class]. */
static const struct { const char *name; UWORD size; } font_spec[2][SZ_COUNT] = {
    { { "times.font", 13 }, { "times.font", 24 }, { "times.font", 18 },
      { "times.font", 15 }, { "times.font", 11 } },
    { { "courier.font", 13 }, { "courier.font", 24 }, { "courier.font", 18 },
      { "courier.font", 15 }, { "courier.font", 11 } },
};

#define DEFAULT_BG    0xFFFFFFUL
#define DEFAULT_TEXT  0x000000UL
#define DEFAULT_LINK  0x0000EEUL

/* ------------------------------------------------------------------ */
/* Measuring (used by the layout engine)                               */

static UBYTE soft_style(int style)
{
    UBYTE s = FS_NORMAL;
    if (style & ST_BOLD)      s |= FSF_BOLD;
    if (style & ST_ITALIC)    s |= FSF_ITALIC;
    if (style & ST_UNDERLINE) s |= FSF_UNDERLINED;
    return s;
}

static void set_font(struct RastPort *rp, Page *pg, int slot, int style)
{
    SetFont(rp, pg->fonts[slot]);
    SetSoftStyle(rp, soft_style(style), FSF_BOLD | FSF_ITALIC | FSF_UNDERLINED);
}

static int measure_width(void *ctx, int slot, int style, const char *s, int len)
{
    Page *pg = ctx;
    struct TextExtent te;
    if (len <= 0)
        return 0;
    if (pg->mslot != slot || pg->mstyle != style) {
        set_font(&pg->mrp, pg, slot, style);
        pg->mslot = slot;
        pg->mstyle = style;
    }
    TextExtent(&pg->mrp, (STRPTR)s, (UWORD)(len > 32767 ? 32767 : len), &te);
    return te.te_Width;
}

static void measure_metrics(void *ctx, int slot, int *ascent, int *descent)
{
    Page *pg = ctx;
    struct TextFont *f = pg->fonts[slot];
    *ascent = f->tf_Baseline;
    *descent = f->tf_YSize - f->tf_Baseline;
}

/* ------------------------------------------------------------------ */
/* Pens                                                                */

static LONG pen_for(Page *pg, ULONG rgb)
{
    int i;
    LONG pen;
    for (i = 0; i < pg->npens; i++)
        if (pg->pens[i].rgb == rgb)
            return pg->pens[i].pen;
    pen = ObtainBestPen(pg->screen->ViewPort.ColorMap,
                        ((rgb >> 16) & 0xFF) * 0x01010101UL,
                        ((rgb >> 8) & 0xFF) * 0x01010101UL,
                        (rgb & 0xFF) * 0x01010101UL,
                        OBP_Precision, PRECISION_IMAGE,
                        TAG_END);
    if (pen < 0)
        pen = rgb == DEFAULT_BG ? pg->dri->dri_Pens[SHINEPEN] : pg->dri->dri_Pens[TEXTPEN];
    else if (pg->npens < PAGE_MAX_PENS) {
        pg->pens[pg->npens].rgb = rgb;
        pg->pens[pg->npens].pen = pen;
        pg->npens++;
    } else {
        /* Table full: give it back and use the closest one we already hold. */
        ReleasePen(pg->screen->ViewPort.ColorMap, (ULONG)pen);
        pen = pg->pens[0].pen;
    }
    return pen;
}

static void release_pens(Page *pg)
{
    int i;
    for (i = 0; i < pg->npens; i++)
        ReleasePen(pg->screen->ViewPort.ColorMap, (ULONG)pg->pens[i].pen);
    pg->npens = 0;
}

/* ------------------------------------------------------------------ */

int page_init(Page *pg, struct Screen *scr, struct DrawInfo *dri)
{
    int fixed, size;

    memset(pg, 0, sizeof(*pg));
    pg->screen = scr;
    pg->dri = dri;
    InitRastPort(&pg->mrp);
    pg->mslot = -1;

    for (fixed = 0; fixed < 2; fixed++) {
        for (size = 0; size < SZ_COUNT; size++) {
            int slot = fixed * SZ_COUNT + size;
            struct TextAttr ta;
            struct TextFont *f = NULL;

            ta.ta_Name = (STRPTR)font_spec[fixed][size].name;
            ta.ta_YSize = font_spec[fixed][size].size;
            ta.ta_Style = FS_NORMAL;
            ta.ta_Flags = 0;
            if (DiskfontBase)
                f = OpenDiskFont(&ta);
            if (f) {
                pg->fonts[slot] = f;
                pg->opened[slot] = TRUE;
            } else {
                /* Fall back to the screen's font. */
                pg->fonts[slot] = dri->dri_Font;
                pg->opened[slot] = FALSE;
            }
        }
    }
    pg->measurer.text_width = measure_width;
    pg->measurer.metrics = measure_metrics;
    pg->measurer.ctx = pg;
    return 0;
}

void page_free(Page *pg)
{
    int i;
    release_pens(pg);
    doc_free(pg->doc);
    pg->doc = NULL;
    layout_free(&pg->layout);
    for (i = 0; i < FONT_SLOTS; i++)
        if (pg->opened[i] && pg->fonts[i])
            CloseFont(pg->fonts[i]);
    memset(pg->fonts, 0, sizeof(pg->fonts));
}

void page_set_doc(Page *pg, Doc *doc)
{
    release_pens(pg);
    doc_free(pg->doc);
    pg->doc = doc;
    pg->top = 0;
    pg->stale = TRUE;
}

void page_layout(Page *pg, int width)
{
    if (!pg->doc)
        return;
    if (!pg->stale && pg->layout.width == width)
        return;
    layout_run(&pg->layout, pg->doc, &pg->measurer, width);
    pg->stale = FALSE;
}

long page_height(const Page *pg)
{
    return pg->doc ? pg->layout.height : 0;
}

BOOL page_scroll_to(Page *pg, long top, int view_height)
{
    long max = page_height(pg) - view_height;
    if (max < 0)
        max = 0;
    if (top > max)
        top = max;
    if (top < 0)
        top = 0;
    if (top == pg->top)
        return FALSE;
    pg->top = top;
    return TRUE;
}

int page_link_at(const Page *pg, const struct IBox *box, int mx, int my)
{
    long f;
    if (!pg->doc || mx < box->Left || my < box->Top ||
        mx >= box->Left + box->Width || my >= box->Top + box->Height)
        return -1;
    f = layout_hit(&pg->layout, mx - box->Left, my - box->Top + pg->top);
    if (f < 0)
        return -1;
    return pg->doc->items[pg->layout.frags[f].item].link;
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */

static void draw_bullet(struct RastPort *rp, int x, int baseline, int w, int asc, int depth, LONG pen)
{
    int d = w - 2, cx = x + 1, cy = baseline - asc / 2 - d / 2;
    if (d < 3)
        d = 3;
    SetAPen(rp, pen);
    switch (depth % 3) {
    case 0:                                   /* filled disc */
        RectFill(rp, cx + 1, cy, cx + d - 2, cy + d - 1);
        RectFill(rp, cx, cy + 1, cx + d - 1, cy + d - 2);
        break;
    case 1:                                   /* circle */
        Move(rp, cx + 1, cy);          Draw(rp, cx + d - 2, cy);
        Move(rp, cx + 1, cy + d - 1);  Draw(rp, cx + d - 2, cy + d - 1);
        Move(rp, cx, cy + 1);          Draw(rp, cx, cy + d - 2);
        Move(rp, cx + d - 1, cy + 1);  Draw(rp, cx + d - 1, cy + d - 2);
        break;
    default:                                  /* square */
        RectFill(rp, cx, cy, cx + d - 1, cy + d - 1);
        break;
    }
}

void page_draw(Page *pg, struct Window *win, const struct IBox *box)
{
    struct RastPort *rp = win->RPort;
    struct TextFont *saved_font = rp->Font;
    struct Region *region, *old;
    struct Rectangle r;
    Doc *doc = pg->doc;
    LONG bg, text_pen, link_pen, shine, shadow;
    long i, bottom = pg->top + box->Height;
    int cur_slot = -1, cur_style = -1;

    if (box->Width <= 0 || box->Height <= 0)
        return;

    region = NewRegion();
    if (!region)
        return;
    r.MinX = box->Left;
    r.MinY = box->Top;
    r.MaxX = box->Left + box->Width - 1;
    r.MaxY = box->Top + box->Height - 1;
    OrRectRegion(region, &r);
    old = InstallClipRegion(win->WLayer, region);

    bg = pen_for(pg, doc && doc->bgcolor != COLOR_DEFAULT ? doc->bgcolor : DEFAULT_BG);
    text_pen = pen_for(pg, doc && doc->text_color != COLOR_DEFAULT ? doc->text_color : DEFAULT_TEXT);
    link_pen = pen_for(pg, doc && doc->link_color != COLOR_DEFAULT ? doc->link_color : DEFAULT_LINK);
    shine = pg->dri->dri_Pens[SHINEPEN];
    shadow = pg->dri->dri_Pens[SHADOWPEN];

    SetAPen(rp, bg);
    RectFill(rp, r.MinX, r.MinY, r.MaxX, r.MaxY);

    if (doc) {
        SetDrMd(rp, JAM1);
        for (i = layout_first_visible(&pg->layout, pg->top);
             i < pg->layout.nfrags && pg->layout.frags[i].top < bottom; i++) {
            const Frag *f = &pg->layout.frags[i];
            const DocItem *it = &doc->items[f->item];
            int x = box->Left + f->x;
            int top = box->Top + (int)(f->top - pg->top);
            int baseline = top + f->baseline;
            int slot = layout_font_slot(it);
            int style = it->style & ~ST_UNDERLINE;     /* underlines drawn by hand */
            BOOL underline = (it->style & ST_UNDERLINE) || it->link >= 0;
            LONG pen = it->color != COLOR_DEFAULT ? pen_for(pg, it->color)
                     : it->link >= 0 ? link_pen : text_pen;

            switch (it->type) {
            case IT_TEXT:
            case IT_BOX:
                if (slot != cur_slot || style != cur_style) {
                    set_font(rp, pg, slot, style);
                    cur_slot = slot;
                    cur_style = style;
                }
                SetAPen(rp, pen);
                if (it->type == IT_BOX) {
                    struct TextFont *tf = pg->fonts[slot];
                    int y0 = baseline - tf->tf_Baseline - 1;
                    int y1 = baseline + (tf->tf_YSize - tf->tf_Baseline) + 1;
                    int x1 = x + f->w - 1;
                    SetAPen(rp, shine);
                    Move(rp, x, y1); Draw(rp, x, y0); Draw(rp, x1, y0);
                    SetAPen(rp, shadow);
                    Draw(rp, x1, y1); Draw(rp, x + 1, y1);
                    SetAPen(rp, pen);
                    Move(rp, x + BOX_PAD + 1, baseline);
                } else {
                    Move(rp, x, baseline);
                }
                if (it->len)
                    Text(rp, (STRPTR)doc_text(doc, it), (UWORD)(it->len > 32767 ? 32767 : it->len));
                if (underline && it->type == IT_TEXT) {
                    /* Run on to the next word if it continues the same link
                       or underline on this line, so the space is covered. */
                    int x1 = x + f->w - 1;
                    if (i + 1 < pg->layout.nfrags) {
                        const Frag *n = &pg->layout.frags[i + 1];
                        const DocItem *nit = &doc->items[n->item];
                        if (n->top == f->top && nit->type == IT_TEXT &&
                            ((it->link >= 0 && nit->link == it->link) ||
                             (it->link < 0 && (nit->style & ST_UNDERLINE) && nit->link < 0)))
                            x1 = box->Left + n->x - 1;
                    }
                    Move(rp, x, baseline + 1);
                    Draw(rp, x1, baseline + 1);
                }
                break;

            case IT_HR: {
                int y = top + f->height / 2;
                SetAPen(rp, shadow);
                Move(rp, x, y);
                Draw(rp, x + f->w - 1, y);
                SetAPen(rp, shine);
                Move(rp, x, y + 1);
                Draw(rp, x + f->w - 1, y + 1);
                break;
            }

            case IT_BULLET:
                if (it->len) {
                    if (slot != cur_slot || it->style != cur_style) {
                        set_font(rp, pg, slot, it->style);
                        cur_slot = slot;
                        cur_style = it->style;
                    }
                    SetAPen(rp, text_pen);
                    Move(rp, x, baseline);
                    Text(rp, (STRPTR)doc_text(doc, it), (UWORD)it->len);
                } else {
                    draw_bullet(rp, x, baseline, f->w, pg->fonts[slot]->tf_Baseline, it->space, text_pen);
                }
                break;
            }
        }
        SetSoftStyle(rp, FS_NORMAL, FSF_BOLD | FSF_ITALIC | FSF_UNDERLINED);
        SetFont(rp, saved_font);
    }

    InstallClipRegion(win->WLayer, old);
    DisposeRegion(region);
}
