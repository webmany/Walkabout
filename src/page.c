#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <graphics/gfxmacros.h>
#include <graphics/regions.h>
#include <graphics/view.h>
#include <libraries/diskfont.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <proto/diskfont.h>
#include <proto/datatypes.h>
#include <proto/dos.h>
#include <clib/alib_protos.h>
#include <proto/intuition.h>

#include "page.h"
#include "gifanim.h"

extern struct GfxBase *GfxBase;

#define MAX_ANIM_PIXELS  600000L    /* all the frames of one animation, in pixels */

extern struct Library *DiskfontBase;    /* opened in main.c (may be NULL) */
extern struct Library *DataTypesBase;   /* likewise */

/* Biggest picture we are willing to keep, in pixels (about 3 MB at 8 bits). */
#define MAX_IMAGE_PIXELS (1600L * 1200L)

#define DEFAULT_BG    0xFFFFFFUL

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
    if ((style & ST_BOLD) && slot >= 0 && slot < SZ_COUNT && pg->bold[slot]) {
        SetFont(rp, pg->bold[slot]);      /* a real bold font: no made-up bold */
        SetSoftStyle(rp, soft_style(style & ~ST_BOLD), FSF_BOLD | FSF_ITALIC | FSF_UNDERLINED);
        return;
    }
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

static PageImage *shown_image(const Page *pg, int image)
{
    PageImage *pi;
    if (image < 0 || image >= pg->nimages)
        return NULL;
    pi = &pg->images[image];
    if (pi->share >= 0)
        pi = &pg->images[pi->share];
    return pi->state == IMG_LOADED && pi->bm ? pi : NULL;
}

static int measure_image(void *ctx, int image, int *w, int *h)
{
    const Page *pg = (const Page *)ctx;
    PageImage *pi = shown_image(pg, image);
    if (!pi) {
        /* not here yet: its size from its first bytes, if we have it */
        if (image >= 0 && image < pg->nimages && pg->images[image].kw > 0) {
            *w = pg->images[image].kw;
            *h = pg->images[image].kh;
            return 1;
        }
        return 0;
    }
    *w = pi->w;
    *h = pi->h;
    return 1;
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

/* "helvetica" -> "helvetica.font" */
static void font_file(char *out, int outlen, const char *name)
{
    int n = (int)strlen(name);
    if (n > 5 && strcmp(name + n - 5, ".font") == 0)
        snprintf(out, (size_t)outlen, "%s", name);
    else
        snprintf(out, (size_t)outlen, "%s.font", name);
}

/* Size class -> steps from the chosen size (headings bigger, small smaller). */
static const int size_steps[SZ_COUNT] = { 0, 3, 2, 1, -1 };

static void close_fonts(Page *pg)
{
    int i;
    for (i = 0; i < FONT_SLOTS; i++)
        if (pg->opened[i] && pg->fonts[i])
            CloseFont(pg->fonts[i]);
    for (i = 0; i < SZ_COUNT; i++)
        if (pg->bold[i])
            CloseFont(pg->bold[i]);
    memset(pg->bold, 0, sizeof(pg->bold));
    memset(pg->fonts, 0, sizeof(pg->fonts));
    memset(pg->opened, 0, sizeof(pg->opened));
    pg->mslot = -1;
    SetFont(&pg->mrp, pg->dri->dri_Font);
}

static void open_fonts(Page *pg)
{
    char names[2][PREFS_NAME_MAX + 8];
    int base[2], fixed, size;
    const Prefs *pr = pg->prefs;

    font_file(names[0], sizeof(names[0]), pr->font[0] ? pr->font : "helvetica");
    font_file(names[1], sizeof(names[1]), pr->fixed_font[0] ? pr->fixed_font : "courier");
    base[0] = pr->font_size;
    base[1] = pr->fixed_size;
    snprintf(pg->font_key, sizeof(pg->font_key), "%s/%d/%s/%d/%s", pr->font, pr->font_size,
             pr->fixed_font, pr->fixed_size, pr->bold_font);

    for (fixed = 0; fixed < 2; fixed++) {
        for (size = 0; size < SZ_COUNT; size++) {
            int slot = fixed * SZ_COUNT + size;
            struct TextAttr ta;
            struct TextFont *f = NULL;

            ta.ta_Name = (STRPTR)names[fixed];
            ta.ta_YSize = (UWORD)prefs_size_step(base[fixed], size_steps[size]);
            ta.ta_Style = FS_NORMAL;
            ta.ta_Flags = 0;
            if (DiskfontBase)
                f = OpenDiskFont(&ta);
            if (f) {
                pg->fonts[slot] = f;
                pg->opened[slot] = TRUE;
            } else {
                /* Fall back to the screen's font. */
                pg->fonts[slot] = pg->dri->dri_Font;
                pg->opened[slot] = FALSE;
            }
            /* the bold font at the same size as the proportional one */
            if (!fixed && pr->bold_font[0] && DiskfontBase && f) {
                char bname[PREFS_NAME_MAX + 8];
                struct TextAttr bta;
                font_file(bname, sizeof(bname), pr->bold_font);
                bta.ta_Name = (STRPTR)bname;
                bta.ta_YSize = f->tf_YSize;
                bta.ta_Style = FS_NORMAL;
                bta.ta_Flags = 0;
                pg->bold[size] = OpenDiskFont(&bta);
                /* a size far off would upset the line heights: made-up bold then */
                if (pg->bold[size] && (pg->bold[size]->tf_YSize > f->tf_YSize + 2 ||
                                       pg->bold[size]->tf_YSize + 2 < f->tf_YSize)) {
                    CloseFont(pg->bold[size]);
                    pg->bold[size] = NULL;
                }
            }
        }
    }
}

int page_init(Page *pg, struct Screen *scr, struct DrawInfo *dri, const Prefs *prefs)
{
    memset(pg, 0, sizeof(*pg));
    pg->hl_first = pg->hl_last = -1;
    pg->forms.focus = -1;
    pg->screen = scr;
    pg->dri = dri;
    pg->prefs = prefs;
    InitRastPort(&pg->mrp);
    pg->mslot = -1;
    open_fonts(pg);
    pg->measurer.text_width = measure_width;
    pg->measurer.metrics = measure_metrics;
    pg->measurer.image_size = measure_image;
    pg->measurer.ctx = pg;
    return 0;
}

/* Most 3.x picture datatypes can't read from memory, so pictures go
   through files in T: (normally RAM:T). The datatype may keep its file
   open, so each file lives as long as its picture. */
static ULONG tmp_counter;
static BOOL  memory_ok = TRUE;     /* until a datatype refuses DTST_MEMORY */

static void tmp_name(char *buf, int len, ULONG n)
{
    snprintf(buf, (size_t)len, "T:Walkabout.%lu.%lu", (unsigned long)(ULONG)FindTask(NULL) & 0xFFFFFF,
             (unsigned long)n);
}

static void delete_tmp(ULONG n)
{
    char name[48];
    if (!n)
        return;
    tmp_name(name, sizeof(name), n);
    DeleteFile((CONST_STRPTR)name);
}

/* An animation's frames and pens. */
static void free_anim(Page *pg, PageImage *pi)
{
    int i;
    struct ColorMap *cm = pg->screen->ViewPort.ColorMap;
    if (pi->frames) {
        for (i = 0; i < pi->nframes; i++)
            if (pi->frames[i])
                FreeBitMap(pi->frames[i]);
        free(pi->frames);
    }
    if (pi->pens) {
        for (i = 0; i < pi->npens; i++)
            ReleasePen(cm, (ULONG)pi->pens[i]);
        if (pi->pens[255] >= 0)
            ReleasePen(cm, (ULONG)pi->pens[255]);
        free(pi->pens);
    }
    free(pi->delays);
    pi->frames = NULL;
    pi->pens = NULL;
    pi->delays = NULL;
    pi->nframes = pi->npens = 0;
}

/* An animated GIF (already shown still by the datatype): decode every
   frame and make a bitmap of each, drawn with pens for its colours. Any
   problem leaves it still. */
static void make_anim(Page *pg, PageImage *pi, const void *data, long len, ULONG bg)
{
    GifAnim g;
    struct ColorMap *cm = pg->screen->ViewPort.ColorMap;
    struct BitMap *friend = pg->screen->RastPort.BitMap;
    struct RastPort rp;
    UBYTE *buf;
    ULONG depth;
    long npix, k;
    int i;

    if (GfxBase->LibNode.lib_Version < 40 || len < 6 || memcmp(data, "GIF8", 4) != 0)
        return;
    if (gifanim_decode(data, len, MAX_ANIM_PIXELS, &g) != 0)
        return;
    npix = (long)g.w * g.h;
    if (g.w != pi->w || g.h != pi->h || !(buf = malloc((size_t)npix))) {
        gifanim_free(&g);
        return;
    }
    pi->pens = malloc(256 * sizeof(LONG));
    pi->frames = calloc((size_t)g.nframes, sizeof(struct BitMap *));
    if (pi->pens)
        pi->pens[255] = -1;                /* nothing obtained yet */
    if (!pi->pens || !pi->frames)
        goto fail;
    pi->pens[255] = ObtainBestPen(cm, ((bg >> 16) & 0xFF) * 0x01010101UL, ((bg >> 8) & 0xFF) * 0x01010101UL,
                                  (bg & 0xFF) * 0x01010101UL, OBP_Precision, PRECISION_IMAGE, TAG_END);
    for (i = 0; i < g.ncolors; i++) {
        pi->pens[i] = ObtainBestPen(cm, g.pal[3 * i] * 0x01010101UL, g.pal[3 * i + 1] * 0x01010101UL,
                                    g.pal[3 * i + 2] * 0x01010101UL, OBP_Precision, PRECISION_IMAGE, TAG_END);
        pi->npens++;
    }
    for (; i < 255; i++)
        pi->pens[i] = pi->pens[255];
    depth = GetBitMapAttr(friend, BMA_DEPTH);
    pi->nframes = g.nframes;
    for (k = 0; k < g.nframes; k++) {
        const unsigned char *f = g.frames[k];
        long p;
        if (!(pi->frames[k] = AllocBitMap((ULONG)g.w, (ULONG)g.h, depth, BMF_MINPLANES, friend)))
            goto fail;
        for (p = 0; p < npix; p++)
            buf[p] = (UBYTE)pi->pens[f[p]];
        InitRastPort(&rp);
        rp.BitMap = pi->frames[k];
        WriteChunkyPixels(&rp, 0, 0, (ULONG)g.w - 1, (ULONG)g.h - 1, buf, (LONG)g.w);
    }
    pi->delays = g.delays;                 /* ours now */
    g.delays = NULL;
    pi->cur = 0;
    pi->left = (long)pi->delays[0] * 10;
    pi->bm = pi->frames[0];
    free(buf);
    gifanim_free(&g);
    return;
fail:
    free(buf);
    gifanim_free(&g);
    free_anim(pg, pi);
}

long page_animate(Page *pg, long elapsed, int *changed, int max, int *nchanged)
{
    long next = -1;
    int i, j;
    if (nchanged)
        *nchanged = 0;
    for (i = 0; i < pg->nimages; i++) {
        PageImage *pi = &pg->images[i];
        if (pi->share >= 0 || pi->nframes < 2 || pi->state != IMG_LOADED)
            continue;
        if (changed) {
            pi->left -= elapsed;
            if (pi->left <= 0) {
                pi->cur = (pi->cur + 1) % pi->nframes;
                pi->bm = pi->frames[pi->cur];
                pi->left += (long)pi->delays[pi->cur] * 10;
                if (pi->left <= 0)
                    pi->left = (long)pi->delays[pi->cur] * 10;
                /* this picture and its copies elsewhere on the page */
                for (j = 0; j < pg->nimages; j++)
                    if (j == i || pg->images[j].share == i) {
                        if (pg->images[j].scaled) {
                            FreeBitMap(pg->images[j].scaled);
                            pg->images[j].scaled = NULL;
                        }
                        if (*nchanged < max)
                            changed[(*nchanged)++] = j;
                    }
            }
        }
        if (next < 0 || pi->left < next)
            next = pi->left;
    }
    return next;
}

static void free_images(Page *pg)
{
    int i;
    for (i = 0; i < pg->nimages; i++)
        if (pg->images[i].scaled)
            FreeBitMap(pg->images[i].scaled);
    for (i = 0; i < pg->nimages; i++)
        if (pg->images[i].share < 0)
            free_anim(pg, &pg->images[i]);
    for (i = 0; i < pg->nimages; i++)
        if (pg->images[i].share < 0) {
            if (pg->images[i].dto)
                DisposeDTObject(pg->images[i].dto);
            delete_tmp(pg->images[i].tmpfile);
        }
    free(pg->images);
    pg->images = NULL;
    pg->nimages = 0;
}

static void alloc_images(Page *pg)
{
    int i, n = pg->doc ? (int)pg->doc->nimages : 0;
    if (n <= 0)
        return;
    pg->images = calloc((size_t)n, sizeof(PageImage));
    if (!pg->images)
        return;
    pg->nimages = n;
    for (i = 0; i < n; i++)
        pg->images[i].share = -1;
}

void page_free(Page *pg)
{
    forms_free(&pg->forms);
    free_images(pg);
    release_pens(pg);
    doc_free(pg->doc);
    pg->doc = NULL;
    free(pg->visited);
    pg->visited = NULL;
    layout_free(&pg->layout);
    close_fonts(pg);
}

void page_prefs_changed(Page *pg)
{
    char key[sizeof(pg->font_key)];
    const Prefs *pr = pg->prefs;
    snprintf(key, sizeof(key), "%s/%d/%s/%d/%s", pr->font, pr->font_size, pr->fixed_font, pr->fixed_size,
             pr->bold_font);
    if (strcmp(key, pg->font_key) != 0) {
        close_fonts(pg);
        open_fonts(pg);
    }
    release_pens(pg);
    pg->stale = TRUE;
}

void page_mark_visited(Page *pg, int link)
{
    if (pg->visited && pg->doc && link >= 0 && link < pg->doc->nlinks)
        pg->visited[link] = 1;
}

void page_set_doc(Page *pg, Doc *doc)
{
    free_images(pg);
    release_pens(pg);
    forms_free(&pg->forms);
    doc_free(pg->doc);
    pg->doc = doc;
    if (doc)
        forms_init(&pg->forms, doc);     /* without it the controls just show empty */
    free(pg->visited);
    pg->visited = doc && doc->nlinks ? calloc((size_t)doc->nlinks, 1) : NULL;
    alloc_images(pg);
    pg->top = 0;
    pg->hl_first = pg->hl_last = -1;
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

/* Over a picture with an image map: the link of the area there (or -1)
   in *link, and TRUE. */
static BOOL map_link_at(const Page *pg, const struct IBox *box, long f, int mx, int my, int *link)
{
    const DocItem *it = &pg->doc->items[pg->layout.frags[f].item];
    int x, y;
    if (it->type != IT_IMAGE || pg->doc->images[it->image].usemap < 0)
        return FALSE;
    page_picture_point((Page *)pg, box, f, mx, my, &x, &y);
    *link = doc_map_link(pg->doc, it->image, x, y);
    return TRUE;
}

long page_item_at(const Page *pg, const struct IBox *box, int mx, int my)
{
    long f;
    if (!pg->doc || mx < box->Left || my < box->Top ||
        mx >= box->Left + box->Width || my >= box->Top + box->Height)
        return -1;
    f = layout_hit(&pg->layout, mx - box->Left, my - box->Top + pg->top);
    return f < 0 ? -1 : pg->layout.frags[f].item;
}

BOOL page_ismap_point(const Page *pg, const struct IBox *box, int mx, int my, int *x, int *y)
{
    long f;
    const DocItem *it;
    if (!pg->doc || mx < box->Left || my < box->Top ||
        mx >= box->Left + box->Width || my >= box->Top + box->Height)
        return FALSE;
    f = layout_hit(&pg->layout, mx - box->Left, my - box->Top + pg->top);
    if (f < 0)
        return FALSE;
    it = &pg->doc->items[pg->layout.frags[f].item];
    if (it->type != IT_IMAGE || !pg->doc->images[it->image].ismap || it->link < 0 ||
        pg->doc->images[it->image].usemap >= 0)
        return FALSE;
    page_picture_point((Page *)pg, box, f, mx, my, x, y);
    return TRUE;
}

int page_link_at(const Page *pg, const struct IBox *box, int mx, int my)
{
    long f;
    int ml;
    if (!pg->doc || mx < box->Left || my < box->Top ||
        mx >= box->Left + box->Width || my >= box->Top + box->Height)
        return -1;
    f = layout_hit(&pg->layout, mx - box->Left, my - box->Top + pg->top);
    if (f < 0) {
        /* the space between two words of the same link is the link too */
        const Layout *lo = &pg->layout;
        int x = mx - box->Left;
        long y = my - box->Top + pg->top, i;
        for (i = layout_first_visible(lo, y); i + 1 < lo->nfrags && lo->frags[i].low <= y; i++) {
            const Frag *a = &lo->frags[i], *b = &lo->frags[i + 1];
            int la = pg->doc->items[a->item].link;
            if (la >= 0 && la == pg->doc->items[b->item].link && a->top == b->top &&
                y >= a->top && y < a->top + a->height && x >= a->x + a->w && x < b->x)
                return la;
        }
        return -1;
    }
    if (map_link_at(pg, box, f, mx, my, &ml))
        return ml;
    return pg->doc->items[pg->layout.frags[f].item].link;
}

int page_control_at(const Page *pg, const struct IBox *box, int mx, int my, long *frag)
{
    long f;
    const DocItem *it;
    if (!pg->doc || mx < box->Left || my < box->Top ||
        mx >= box->Left + box->Width || my >= box->Top + box->Height)
        return -1;
    f = layout_hit(&pg->layout, mx - box->Left, my - box->Top + pg->top);
    if (f < 0)
        return -1;
    it = &pg->doc->items[pg->layout.frags[f].item];
    *frag = f;
    if (it->type == IT_IMAGE && pg->doc->images[it->image].control >= 0)
        return pg->doc->images[it->image].control;      /* an image submit button */
    if (it->type != IT_CONTROL)
        return -1;
    return it->image;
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

/* Frame of b pixels around a w x h area at (x, y). */
static void draw_border(struct RastPort *rp, int x, int y, int w, int h, int b, LONG pen)
{
    if (b <= 0)
        return;
    SetAPen(rp, pen);
    RectFill(rp, x - b, y - b, x + w + b - 1, y - 1);
    RectFill(rp, x - b, y + h, x + w + b - 1, y + h + b - 1);
    RectFill(rp, x - b, y, x - 1, y + h - 1);
    RectFill(rp, x + w, y, x + w + b - 1, y + h - 1);
}

/* The picture for this place at w x h: the decoded one, or a scaled copy
   (the 3.x picture datatypes can't scale, so graphics.library does it). */
static struct BitMap *picture_at(Page *pg, int image, PageImage *pic, int w, int h)
{
    PageImage *here = &pg->images[image];
    struct BitScaleArgs bsa;
    struct BitMap *bm;

    if (pic->w == w && pic->h == h)
        return pic->bm;
    if (here->scaled && here->sw == w && here->sh == h)
        return here->scaled;
    if (here->scaled) {
        FreeBitMap(here->scaled);
        here->scaled = NULL;
    }
    if ((long)w * h > MAX_IMAGE_PIXELS || w > 4096 || h > 4096)
        return NULL;
    bm = AllocBitMap((ULONG)w, (ULONG)h, GetBitMapAttr(pic->bm, BMA_DEPTH), BMF_CLEAR, pic->bm);
    if (!bm)
        return NULL;
    memset(&bsa, 0, sizeof(bsa));
    bsa.bsa_SrcWidth = (UWORD)pic->w;
    bsa.bsa_SrcHeight = (UWORD)pic->h;
    bsa.bsa_XSrcFactor = (UWORD)pic->w;
    bsa.bsa_YSrcFactor = (UWORD)pic->h;
    bsa.bsa_XDestFactor = (UWORD)w;
    bsa.bsa_YDestFactor = (UWORD)h;
    bsa.bsa_SrcBitMap = pic->bm;
    bsa.bsa_DestBitMap = bm;
    BitMapScale(&bsa);
    here->scaled = bm;
    here->sw = w;
    here->sh = h;
    return bm;
}

/* The page's background picture, tiled over r with a tile corner at
   (ox, oy). It is copied side by side into a tile at least 128 pixels
   each way first (kept in the image's 'scaled'), so small patterns take
   few blits. */
static void draw_bg_picture(Page *pg, struct RastPort *rp, const struct Rectangle *r, int ox, long oy)
{
    int bi = pg->doc->bg_image;
    PageImage *pi = shown_image(pg, bi), *here;
    struct BitMap *t;
    int tw, th, x;
    long y, sy, sx;

    if (!pi || pi->w <= 0 || pi->h <= 0)
        return;
    here = &pg->images[bi];
    tw = pi->w * ((127 + pi->w) / pi->w);
    th = pi->h * ((127 + pi->h) / pi->h);
    if (tw > 1024) tw = pi->w;
    if (th > 1024) th = pi->h;
    if (tw == pi->w && th == pi->h) {
        t = pi->bm;
    } else if (here->scaled && here->sw == tw && here->sh == th) {
        t = here->scaled;
    } else {
        if (here->scaled)
            FreeBitMap(here->scaled);
        here->scaled = t = AllocBitMap((ULONG)tw, (ULONG)th, GetBitMapAttr(pi->bm, BMA_DEPTH), 0, pi->bm);
        if (t) {
            int tx, ty;
            for (ty = 0; ty < th; ty += pi->h)
                for (tx = 0; tx < tw; tx += pi->w)
                    BltBitMap(pi->bm, 0, 0, t, tx, ty, pi->w, pi->h, 0xC0, 0xFF, NULL);
            here->sw = tw;
            here->sh = th;
        } else {
            t = pi->bm;
            tw = pi->w;
            th = pi->h;
        }
    }
    sy = r->MinY - (((r->MinY - oy) % th) + th) % th;
    sx = r->MinX - (((r->MinX - ox) % tw) + tw) % tw;
    for (y = sy; y <= r->MaxY; y += th) {
        int srcy = y < r->MinY ? (int)(r->MinY - y) : 0;
        int h = th - srcy;
        if (y + srcy + h - 1 > r->MaxY)
            h = (int)(r->MaxY - (y + srcy)) + 1;
        for (x = (int)sx; x <= r->MaxX; x += tw) {
            int srcx = x < r->MinX ? r->MinX - x : 0;
            int w = tw - srcx;
            if (x + srcx + w - 1 > r->MaxX)
                w = r->MaxX - (x + srcx) + 1;
            if (w > 0 && h > 0)
                BltBitMapRastPort(t, srcx, srcy, rp, x + srcx, (int)(y + srcy), w, h, 0xC0);
        }
    }
}

/* A sized image: the picture if loaded, else a sunken frame with the alt text. */
static void draw_picture(Page *pg, struct RastPort *rp, const DocItem *it, int x, int baseline,
                         int w, int h, int b, LONG border_pen, LONG text_pen, LONG bg)
{
    PageImage *pi = shown_image(pg, it->image);
    int px = x + b, py = baseline - h - b;

    draw_border(rp, px, py, w, h, b, border_pen);
    if (pi) {
        struct BitMap *bm = picture_at(pg, it->image, pi, w, h);
        int dw, dh;
        if (!bm)
            bm = pi->bm;                 /* couldn't scale: show it as it is */
        dw = bm == pi->bm ? (pi->w < w ? pi->w : w) : w;
        dh = bm == pi->bm ? (pi->h < h ? pi->h : h) : h;
        BltBitMapRastPort(bm, 0, 0, rp, px, py, dw, dh, 0xC0);
        if (dw < w || dh < h) {          /* picture smaller than its box */
            SetAPen(rp, bg);
            if (dw < w) RectFill(rp, px + dw, py, px + w - 1, py + h - 1);
            if (dh < h) RectFill(rp, px, py + dh, px + dw - 1, py + h - 1);
        }
        return;
    }
    SetAPen(rp, bg);
    RectFill(rp, px, py, px + w - 1, py + h - 1);
    if (w >= 4 && h >= 4) {
        SetAPen(rp, pg->dri->dri_Pens[SHADOWPEN]);
        Move(rp, px, py + h - 1); Draw(rp, px, py); Draw(rp, px + w - 1, py);
        SetAPen(rp, pg->dri->dri_Pens[SHINEPEN]);
        Draw(rp, px + w - 1, py + h - 1); Draw(rp, px + 1, py + h - 1);
    }
    if (it->len && w > 8) {
        struct TextExtent te;
        struct TextFont *tf = rp->Font;
        ULONG fit = TextFit(rp, (STRPTR)doc_text(pg->doc, it), (UWORD)(it->len > 255 ? 255 : it->len),
                            &te, NULL, 1, (UWORD)(w - 6), (UWORD)(h - 2));
        if (fit && tf->tf_YSize + 4 <= h) {
            SetAPen(rp, text_pen);
            Move(rp, px + 3, py + 2 + tf->tf_Baseline);
            Text(rp, (STRPTR)doc_text(pg->doc, it), (UWORD)fit);
        }
    }
}

/* Scale a colour towards black (f < 256) or white (f > 256), in 256ths. */
static ULONG shade(ULONG rgb, int f)
{
    ULONG out = 0;
    int sh;
    for (sh = 16; sh >= 0; sh -= 8) {
        int c = (int)((rgb >> sh) & 0xFF);
        c = f <= 256 ? c * f / 256 : c + (255 - c) * (f - 256) / 256;
        out |= (ULONG)(c > 255 ? 255 : c) << sh;
    }
    return out;
}

/* A frame 'n' pixels thick: 'tl' on the top and left edges, 'br' on the
   bottom and right ones. */
static void frame(struct RastPort *rp, int x0, int y0, int x1, int y1, int n, LONG tl, LONG br)
{
    int k;
    for (k = 0; k < n && x0 + k < x1 - k && y0 + k < y1 - k; k++) {
        SetAPen(rp, tl);
        Move(rp, x0 + k, y1 - k);
        Draw(rp, x0 + k, y0 + k);
        Draw(rp, x1 - k, y0 + k);
        SetAPen(rp, br);
        Move(rp, x1 - k, y0 + k + 1);
        Draw(rp, x1 - k, y1 - k);
        Draw(rp, x0 + k + 1, y1 - k);
    }
}

/* Frame colours that show on the page's background: for tables, and
   the sunken edges of text fields. */
static void frame_pens(Page *pg, ULONG page_rgb, BOOL print, LONG *light, LONG *dark)
{
    if (print) {
        *light = pen_for(pg, 0x909090);
        *dark = pen_for(pg, 0x000000);
    } else {
        int avg = (int)(((page_rgb >> 16) & 0xFF) + ((page_rgb >> 8) & 0xFF) + (page_rgb & 0xFF)) / 3;
        *light = pen_for(pg, avg > 0xE0 ? 0xC8C8C8 : shade(page_rgb, 400));
        *dark = pen_for(pg, shade(page_rgb, 110));
    }
}

/* Table frames and cell colours that show between top0 and bottom. */
static void draw_boxes(Page *pg, struct RastPort *rp, const struct IBox *box, long top0, long bottom,
                       ULONG page_rgb, BOOL mine, BOOL print)
{
    const Layout *lo = &pg->layout;
    long i;
    LONG light, dark;
    frame_pens(pg, page_rgb, print, &light, &dark);
    for (i = 0; i < lo->nboxes; i++) {
        const LBox *b = &lo->boxes[i];
        int x0, y0, x1, y1;
        if (b->top >= bottom || b->top + b->h <= top0 || b->w <= 0 || b->h <= 0)
            continue;
        x0 = box->Left + b->x;
        x1 = x0 + b->w - 1;
        y0 = box->Top + (int)(b->top - top0);
        y1 = y0 + b->h - 1;
        if (b->bg != COLOR_DEFAULT && !mine) {
            SetAPen(rp, pen_for(pg, b->bg));
            RectFill(rp, x0, y0 < box->Top - 1 ? box->Top - 1 : y0,
                     x1, y1 > box->Top + box->Height ? box->Top + box->Height : y1);
        }
        if (b->border)
            frame(rp, x0, y0, x1, y1, b->border,
                  b->kind == LB_TABLE ? light : dark, b->kind == LB_TABLE ? dark : light);
    }
}

/* Draw the document from y = top into box of rp. For printing, the page's
   own colours and background are left out: dark text on white paper. */
/* ------------------------------------------------------------------ */
/* Form controls                                                       */

/* How many characters of s fit in w pixels. */
static int fit(struct RastPort *rp, const char *s, int len, int w)
{
    struct TextExtent te;
    if (len <= 0 || w <= 0)
        return 0;
    return (int)TextFit(rp, (STRPTR)s, (UWORD)len, &te, NULL, 1, (UWORD)w, 32767);
}

static void sunken(struct RastPort *rp, int x0, int y0, int x1, int y1, LONG shine, LONG shadow)
{
    SetAPen(rp, shadow);
    Move(rp, x0, y1);
    Draw(rp, x0, y0);
    Draw(rp, x1, y0);
    SetAPen(rp, shine);
    Draw(rp, x1, y1);
    Draw(rp, x0 + 1, y1);
}

static void raised(struct RastPort *rp, int x0, int y0, int x1, int y1, LONG shine, LONG shadow)
{
    sunken(rp, x0, y0, x1, y1, shadow, shine);
}

/* One line of a text field from character 'from', with the cursor if
   'cursor' >= 0 (an index into s). */
static void field_line(struct RastPort *rp, const char *s, int len, int from, int cursor,
                       int x, int baseline, int w, int top, int bottom, LONG pen)
{
    int n = fit(rp, s + from, len - from, w);
    SetAPen(rp, pen);
    if (n > 0) {
        Move(rp, x, baseline);
        Text(rp, (STRPTR)(s + from), (UWORD)n);
    }
    if (cursor >= from && cursor <= from + n) {
        int cx = x + (cursor > from ? TextLength(rp, (STRPTR)(s + from), (UWORD)(cursor - from)) : 0);
        RectFill(rp, cx, top, cx + 1, bottom);
    }
}

static void draw_control(Page *pg, struct RastPort *rp, const DocItem *it, int x, int baseline,
                         BOOL print, LONG shine, LONG shadow, LONG light, LONG dark)
{
    const Doc *doc = pg->doc;
    int ci = it->image;
    const DocControl *c = &doc->controls[ci];
    FieldState *fs = ci < pg->forms.n ? &pg->forms.f[ci] : NULL;
    BOOL focus = !print && pg->forms.focus == ci;
    int w, above, below, x0, y0, x1, y1, slot = layout_font_slot(it);
    LONG white = pen_for(pg, 0xFFFFFF), black = pen_for(pg, 0x000000);
    LONG face = print ? white : pg->dri->dri_Pens[BACKGROUNDPEN];
    LONG label = print ? black : pg->dri->dri_Pens[TEXTPEN];

    layout_control_size(doc, &pg->measurer, it, &w, &above, &below);
    x0 = x;
    x1 = x + w - 1;
    y0 = baseline - above;
    y1 = baseline + below - 1;

    switch (c->type) {
    case FC_TEXT:
    case FC_PASSWORD:
    case FC_TEXTAREA: {
        char stars[256];
        const char *v = fs && fs->value ? fs->value : "";
        int len = fs ? fs->len : 0, iw = w - 2 - 2 * BOX_PAD, ix = x0 + 1 + BOX_PAD;
        SetAPen(rp, white);
        RectFill(rp, x0 + 1, y0 + 1, x1 - 1, y1 - 1);
        sunken(rp, x0, y0, x1, y1, light, dark);
        set_font(rp, pg, FIELD_SLOT, 0);
        if (c->type == FC_PASSWORD) {
            if (len > (int)sizeof(stars) - 1)
                len = (int)sizeof(stars) - 1;
            memset(stars, '*', (size_t)len);
            stars[len] = '\0';
            v = stars;
        }
        if (c->type != FC_TEXTAREA) {
            int from = fs ? fs->scroll : 0, cur = focus && fs ? fs->cursor : -1;
            if (fs && focus) {
                /* keep the cursor in view */
                if (fs->cursor < from)
                    from = fs->cursor;
                while (from < fs->cursor &&
                       TextLength(rp, (STRPTR)(v + from), (UWORD)(fs->cursor - from)) > iw - 2)
                    from++;
                fs->scroll = from;
            }
            if (from > len)
                from = len;
            field_line(rp, v, len, from, cur, ix, baseline, iw, y0 + 2, y1 - 2, black);
        } else {
            /* wrapped lines; the cursor's line kept in view */
            static int starts[2000];
            struct TextFont *tf = pg->fonts[FIELD_SLOT];
            int lh = tf->tf_YSize + 1, n, r, cur_row = 0, first;
            n = forms_wrap(v, len, c->cols, starts, 2000);
            if (fs)
                cur_row = forms_wrap_row(starts, n, fs->cursor);
            first = fs ? fs->scroll : 0;
            if (focus) {
                if (cur_row < first)
                    first = cur_row;
                if (cur_row >= first + c->rows)
                    first = cur_row - c->rows + 1;
                fs->scroll = first;
            }
            if (first > n - 1)
                first = n > 0 ? n - 1 : 0;
            for (r = first; r < n && r < first + c->rows; r++) {
                int a = starts[r], e = r + 1 < n ? starts[r + 1] : len;
                int by = y0 + 2 + (r - first) * lh + tf->tf_Baseline;
                int cur = focus && r == cur_row ? fs->cursor - a : -1;
                if (e > a && v[e - 1] == '\n')
                    e--;
                field_line(rp, v + a, e - a, 0, cur, ix, by, iw,
                           by - tf->tf_Baseline, by - tf->tf_Baseline + tf->tf_YSize - 1, black);
            }
        }
        break;
    }

    case FC_CHECKBOX:
    case FC_RADIO: {
        int bx0 = x0 + 1, bx1 = x1 - 1, by0 = y0, by1 = y1;
        BOOL on = fs && fs->checked;
        if (c->type == FC_CHECKBOX) {
            SetAPen(rp, white);
            RectFill(rp, bx0 + 1, by0 + 1, bx1 - 1, by1 - 1);
            sunken(rp, bx0, by0, bx1, by1, light, dark);
            if (on) {
                int mx = (bx0 + bx1) / 2, k;
                SetAPen(rp, black);
                for (k = 0; k < 2; k++) {      /* a tick, two pixels thick */
                    Move(rp, bx0 + 2, (by0 + by1) / 2 + k);
                    Draw(rp, mx - 1, by1 - 3 + k);
                    Draw(rp, bx1 - 2, by0 + 2 + k);
                }
            }
        } else {
            /* a diamond: white inside, dark upper edges, light lower ones */
            int mx = (bx0 + bx1) / 2, my = (by0 + by1) / 2, r = (bx1 - bx0) / 2, k;
            for (k = -r; k <= r; k++) {
                int span = r - (k < 0 ? -k : k);
                SetAPen(rp, on && span > 1 && (k < 0 ? -k : k) < r - 1 ? black : white);
                Move(rp, mx - span, my + k);
                Draw(rp, mx + span, my + k);
            }
            if (on) {                               /* a white ring inside the edge */
                SetAPen(rp, white);
                Move(rp, mx - r + 1, my);
                Draw(rp, mx, my - r + 1);
                Draw(rp, mx + r - 1, my);
                Draw(rp, mx, my + r - 1);
                Draw(rp, mx - r + 1, my);
            }
            SetAPen(rp, dark);
            Move(rp, mx - r, my);
            Draw(rp, mx, my - r);
            Draw(rp, mx + r, my);
            SetAPen(rp, light);
            Move(rp, mx + r - 1, my + 1);
            Draw(rp, mx, my + r);
            Draw(rp, mx - r + 1, my + 1);
        }
        break;
    }

    case FC_SUBMIT:
    case FC_RESET:
    case FC_BUTTON:
    case FC_FILE:
    case FC_SELECT: {
        const char *t = doc_text(doc, it);
        int tl = (int)it->len, tx;
        if (c->type == FC_FILE && fs && fs->value && fs->value[0]) {
            /* the chosen file's name, as much as fits */
            const char *nm = fs->value + strlen(fs->value);
            while (nm > fs->value && nm[-1] != '/' && nm[-1] != ':')
                nm--;
            t = nm;
            tl = (int)strlen(nm);
            if (tl > (int)it->len)
                tl = (int)it->len;
        }
        SetAPen(rp, face);
        RectFill(rp, x0 + 1, y0 + 1, x1 - 1, y1 - 1);
        raised(rp, x0, y0, x1, y1, shine, shadow);
        set_font(rp, pg, slot, it->style);
        if (c->type == FC_SELECT) {
            int gx = x1 - 14, gy = (y0 + y1) / 2, k;
            static char many[80];
            if (c->multiple && fs) {
                /* the first option chosen, and how many more */
                int first, n = forms_options_on(&pg->forms, doc, ci, &first);
                if (n == 0)
                    snprintf(many, sizeof(many), "(none)");
                else if (n == 1)
                    snprintf(many, sizeof(many), "%s", doc_str(doc, doc->options[c->opt_first + first].text));
                else
                    snprintf(many, sizeof(many), "%.60s +%d", doc_str(doc, doc->options[c->opt_first + first].text),
                             n - 1);
                t = many;
                tl = (int)strlen(t);
            } else if (c->nopts > 0 && fs && fs->selected >= 0 && fs->selected < c->nopts) {
                t = doc_str(doc, doc->options[c->opt_first + fs->selected].text);
                tl = (int)strlen(t);
            } else {
                t = "";
                tl = 0;
            }
            tl = fit(rp, t, tl, gx - (x0 + 1 + BOX_PAD) - 2);
            tx = x0 + 1 + BOX_PAD;
            /* the popup mark: a divider and a small down arrow */
            SetAPen(rp, shadow);
            Move(rp, gx, y0 + 2);
            Draw(rp, gx, y1 - 2);
            SetAPen(rp, shine);
            Move(rp, gx + 1, y0 + 2);
            Draw(rp, gx + 1, y1 - 2);
            SetAPen(rp, label);
            for (k = 0; k < 4; k++) {
                Move(rp, gx + 4 + k, gy - 2 + k);
                Draw(rp, gx + 10 - k, gy - 2 + k);
            }
        } else {
            tx = x0 + (w - TextLength(rp, (STRPTR)t, (UWORD)tl)) / 2;
        }
        SetAPen(rp, label);
        if (tl > 0) {
            Move(rp, tx, baseline);
            Text(rp, (STRPTR)t, (UWORD)tl);
        }
        break;
    }
    }
}

static void draw_page(Page *pg, struct RastPort *rp, struct Layer *layer, const struct IBox *box,
                      long top0, int only_image, BOOL print, long stop, const struct Rectangle *clip)
{
    struct TextFont *saved_font = rp->Font;
    struct Region *region, *old;
    struct Rectangle r;
    Doc *doc = pg->doc;
    LONG bg, text_pen, link_pen, vlink_pen, shine, shadow;
    const Prefs *pr = pg->prefs;
    BOOL mine = pr->always_my_colors || !doc || print;
    long i, bottom = top0 + box->Height;
    if (stop > 0 && stop < bottom)
        bottom = stop;                  /* printing: the rest of the sheet stays blank */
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
    if (clip) {
        if (clip->MinX > r.MinX) r.MinX = clip->MinX;
        if (clip->MinY > r.MinY) r.MinY = clip->MinY;
        if (clip->MaxX < r.MaxX) r.MaxX = clip->MaxX;
        if (clip->MaxY < r.MaxY) r.MaxY = clip->MaxY;
        if (r.MinX > r.MaxX || r.MinY > r.MaxY) {
            DisposeRegion(region);
            return;
        }
    }
    OrRectRegion(region, &r);
    old = InstallClipRegion(layer, region);

    bg = pen_for(pg, print ? 0xFFFFFF : !mine && doc->bgcolor != COLOR_DEFAULT ? doc->bgcolor : pr->bg_color);
    text_pen = pen_for(pg, print ? 0x000000 : !mine && doc->text_color != COLOR_DEFAULT ? doc->text_color : pr->text_color);
    link_pen = pen_for(pg, !mine && doc->link_color != COLOR_DEFAULT ? doc->link_color : pr->link_color);
    vlink_pen = pen_for(pg, !mine && doc->vlink_color != COLOR_DEFAULT ? doc->vlink_color : pr->followed_color);
    shine = pg->dri->dri_Pens[SHINEPEN];
    shadow = pg->dri->dri_Pens[SHADOWPEN];

    if (only_image < 0) {
        SetAPen(rp, bg);
        RectFill(rp, r.MinX, r.MinY, r.MaxX, r.MaxY);
        if (doc && doc->bg_image >= 0 && !print && !mine)
            draw_bg_picture(pg, rp, &r, box->Left, (long)box->Top - top0);
        if (doc && pg->layout.nboxes)
            draw_boxes(pg, rp, box, top0, bottom,
                       print ? 0xFFFFFF : !mine && doc->bgcolor != COLOR_DEFAULT ? doc->bgcolor : pr->bg_color,
                       mine, print);
    }

    if (doc) {
        SetDrMd(rp, JAM1);
        for (i = layout_first_visible(&pg->layout, top0);
             i < pg->layout.nfrags && pg->layout.frags[i].low < bottom; i++) {
            const Frag *f = &pg->layout.frags[i];
            const DocItem *it = &doc->items[f->item];
            int x = box->Left + f->x;
            int top = box->Top + (int)(f->top - top0);
            int baseline = top + f->baseline;
            int slot = layout_font_slot(it);
            int style = it->style & ~ST_UNDERLINE;     /* underlines drawn by hand */
            BOOL underline = (it->style & ST_UNDERLINE) || (it->link >= 0 && pr->underline_links);
            LONG lpen = it->link >= 0 && pg->visited && pg->visited[it->link] ? vlink_pen : link_pen;
            LONG pen;
            int iw, ih, ib;

            if (f->top >= bottom || f->top + f->height <= top0)
                continue;               /* a table cell beside the view's rows */
            if (only_image >= 0) {
                PageImage *pi;
                if (it->type != IT_IMAGE)
                    continue;
                pi = &pg->images[it->image];
                if (it->image != only_image && pi->share != only_image)
                    continue;
            }
            pen = it->color != COLOR_DEFAULT && !mine ? pen_for(pg, it->color)
                : it->link >= 0 ? lpen : text_pen;

            if (!print && f->item >= pg->hl_first && f->item <= pg->hl_last && pg->hl_first >= 0 &&
                only_image < 0) {
                /* Find: the match drawn selected, spaces between its words too */
                int x1 = x + f->w - 1;
                if (i + 1 < pg->layout.nfrags) {
                    const Frag *n = &pg->layout.frags[i + 1];
                    if (n->top == f->top && n->item <= pg->hl_last)
                        x1 = box->Left + n->x - 1;
                }
                SetAPen(rp, pg->dri->dri_Pens[FILLPEN]);
                RectFill(rp, x, top, x1, top + f->height - 1);
                pen = pg->dri->dri_Pens[FILLTEXTPEN];
            }

            switch (it->type) {
            case IT_IMAGE:
                if (slot != cur_slot || style != cur_style) {
                    set_font(rp, pg, slot, style);
                    cur_slot = slot;
                    cur_style = style;
                }
                if (layout_image_box(doc, &pg->measurer, it, &iw, &ih, &ib)) {
                    draw_picture(pg, rp, it, x, baseline, iw, ih, ib, pen, text_pen, bg);
                    break;
                }
                /* size unknown: a framed alt-text box, like a form control */
                /* fall through */
            case IT_TEXT:
            case IT_BOX:
                if (slot != cur_slot || style != cur_style) {
                    set_font(rp, pg, slot, style);
                    cur_slot = slot;
                    cur_style = style;
                }
                SetAPen(rp, pen);
                if (it->type != IT_TEXT) {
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
                            ((it->link >= 0 && nit->link == it->link && pr->underline_links) ||
                             (it->link < 0 && (nit->style & ST_UNDERLINE) && nit->link < 0)))
                            x1 = box->Left + n->x - 1;
                    }
                    Move(rp, x, baseline + 1);
                    Draw(rp, x1, baseline + 1);
                }
                break;

            case IT_CONTROL:
                {
                    LONG cl, cd;
                    frame_pens(pg, print ? 0xFFFFFF : !mine && doc->bgcolor != COLOR_DEFAULT ? doc->bgcolor
                                                                                   : pr->bg_color,
                               print, &cl, &cd);
                    draw_control(pg, rp, it, x, baseline, print, print ? pen_for(pg, 0xA0A0A0) : shine,
                                 print ? pen_for(pg, 0x404040) : shadow, cl, cd);
                }
                cur_slot = cur_style = -1;      /* the font may have changed */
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

    InstallClipRegion(layer, old);
    DisposeRegion(region);
}

void page_draw(Page *pg, struct Window *win, const struct IBox *box)
{
    draw_page(pg, win->RPort, win->WLayer, box, pg->top, -1, FALSE, 0, NULL);
}

void page_draw_frag(Page *pg, struct Window *win, const struct IBox *box, long frag)
{
    struct Rectangle r;
    const Frag *f;
    if (!pg->doc || frag < 0 || frag >= pg->layout.nfrags)
        return;
    f = &pg->layout.frags[frag];
    r.MinX = (WORD)(box->Left + f->x);
    r.MaxX = (WORD)(box->Left + f->x + f->w - 1);
    r.MinY = (WORD)(box->Top + (f->top - pg->top) < -1000 ? -1000 : box->Top + (f->top - pg->top));
    r.MaxY = (WORD)(box->Top + (f->top + f->height - pg->top) > 30000 ? 30000
                    : box->Top + (f->top + f->height - pg->top) - 1);
    draw_page(pg, win->RPort, win->WLayer, box, pg->top, -1, FALSE, 0, &r);
}

int page_field_point(Page *pg, const struct IBox *box, long frag, int mx, int my)
{
    static int starts[2000];
    const Frag *f = &pg->layout.frags[frag];
    const DocItem *it = &pg->doc->items[f->item];
    const DocControl *c = &pg->doc->controls[it->image];
    FieldState *fs = &pg->forms.f[it->image];
    struct TextFont *tf = pg->fonts[FIELD_SLOT];
    struct RastPort rp;
    struct TextExtent te;
    int w, above, below, x, y0, a, e, n, row, dx;
    const char *v = fs->value ? fs->value : "";
    char stars[256];

    layout_control_size(pg->doc, &pg->measurer, it, &w, &above, &below);
    x = box->Left + f->x + 1 + BOX_PAD;
    y0 = box->Top + (int)(f->top - pg->top) + f->baseline - above;
    InitRastPort(&rp);
    SetFont(&rp, tf);

    if (c->type == FC_TEXTAREA) {
        n = forms_wrap(v, fs->len, c->cols, starts, 2000);
        row = fs->scroll + (my - y0 - 2) / (tf->tf_YSize + 1);
        if (row < 0) row = 0;
        if (row > n - 1) row = n - 1;
        a = starts[row];
        e = row + 1 < n ? starts[row + 1] : fs->len;
        if (e > a && row + 1 < n)
            e--;                        /* not past the newline or the wrap point */
    } else {
        a = fs->scroll < fs->len ? fs->scroll : 0;
        e = fs->len;
        if (c->type == FC_PASSWORD) {
            int k;
            for (k = 0; k < (int)sizeof(stars) - 1 && k < fs->len; k++)
                stars[k] = '*';
            stars[k] = '\0';
            v = stars;
            if (e > k) e = k;
        }
    }
    dx = mx - x + tf->tf_XSize / 2;     /* nearer the next character past its middle */
    if (dx <= 0 || e <= a)
        return a;
    return a + (int)TextFit(&rp, (STRPTR)(v + a), (UWORD)(e - a), &te, NULL, 1, (UWORD)dx, 32767);
}

void page_picture_point(Page *pg, const struct IBox *box, long frag, int mx, int my, int *x, int *y)
{
    const Frag *f = &pg->layout.frags[frag];
    const DocItem *it = &pg->doc->items[f->item];
    int iw = 0, ih = 0, b = 0;
    long top;
    if (it->type != IT_IMAGE || !layout_image_box(pg->doc, &pg->measurer, it, &iw, &ih, &b))
        ih = f->baseline;
    top = f->top + f->baseline - (ih + 2 * b);     /* pictures sit on the baseline */
    *x = mx - box->Left - f->x - b;
    *y = my - box->Top - (int)(top - pg->top) - b;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

long page_control_frag(const Page *pg, int control)
{
    long i;
    if (!pg->doc)
        return -1;
    for (i = 0; i < pg->layout.nfrags; i++) {
        const DocItem *it = &pg->doc->items[pg->layout.frags[i].item];
        if (it->type == IT_CONTROL && it->image == control)
            return i;
    }
    return -1;
}

void page_draw_image(Page *pg, struct Window *win, const struct IBox *box, int image)
{
    if (!pg->doc || image < 0 || image >= pg->nimages)
        return;
    if (image == pg->doc->bg_image || (pg->doc->bg_image >= 0 && pg->images[pg->doc->bg_image].share == image))
        image = -1;                      /* the background: everything over it again */
    draw_page(pg, win->RPort, win->WLayer, box, pg->top, image, FALSE, 0, NULL);
}

void page_set_highlight(Page *pg, long first, long last)
{
    pg->hl_first = first;
    pg->hl_last = last;
}

long page_item_top(const Page *pg, long item)
{
    long i;
    for (i = 0; i < pg->layout.nfrags; i++)
        if (pg->layout.frags[i].item >= item)
            return pg->layout.frags[i].top;
    return -1;
}

void page_render(Page *pg, struct RastPort *rp, struct Layer *layer, int width, long top, int height, long stop)
{
    struct IBox box;
    box.Left = 0;
    box.Top = 0;
    box.Width = (WORD)width;
    box.Height = (WORD)height;
    draw_page(pg, rp, layer, &box, top, -1, TRUE, stop, NULL);
}

long page_break_before(const Page *pg, long y)
{
    long i, best = y;
    for (i = 0; i < pg->layout.nfrags; i++) {
        const Frag *f = &pg->layout.frags[i];
        if (f->top < y && f->top + f->height > y && f->top < best)
            best = f->top;
    }
    return best;
}

/* ------------------------------------------------------------------ */
/* Images                                                              */

int page_image_count(const Page *pg)
{
    return pg->nimages;
}

int page_image_state(const Page *pg, int image)
{
    if (image < 0 || image >= pg->nimages)
        return IMG_FAILED;
    return pg->images[image].state;
}

int page_images_pending(const Page *pg)
{
    int i, n = 0;
    for (i = 0; i < pg->nimages; i++)
        if (pg->images[i].state == IMG_PENDING)
            n++;
    return n;
}

void page_images_reset_failed(Page *pg)
{
    int i;
    for (i = 0; i < pg->nimages; i++)
        if (pg->images[i].state == IMG_FAILED)
            pg->images[i].state = IMG_PENDING;
}

/* Does the HTML leave the image's size to the picture itself? */
static BOOL size_from_picture(const Page *pg, int image)
{
    const DocImage *im = &pg->doc->images[image];
    return im->width <= 0 || im->height <= 0;
}

void page_image_set_size(Page *pg, int image, int w, int h)
{
    if (image < 0 || image >= pg->nimages || w <= 0 || h <= 0)
        return;
    pg->images[image].kw = w;
    pg->images[image].kh = h;
    pg->stale = TRUE;
}

int page_image_needs_size(const Page *pg, int image)
{
    const DocImage *di;
    if (!pg->doc || image < 0 || image >= pg->nimages || image >= pg->doc->nimages)
        return 0;
    di = &pg->doc->images[image];
    return pg->images[image].state == IMG_PENDING && pg->images[image].kw <= 0 &&
           (di->width <= 0 || di->height <= 0);
}

void page_image_failed(Page *pg, int image)
{
    if (image >= 0 && image < pg->nimages)
        pg->images[image].state = IMG_FAILED;
}

void page_image_share(Page *pg, int image, int from)
{
    if (image < 0 || image >= pg->nimages || from < 0 || from >= pg->nimages || image == from)
        return;
    if (pg->images[from].share >= 0)
        from = pg->images[from].share;
    if (pg->images[from].state != IMG_LOADED)
        return;
    pg->images[image].share = (short)from;
    pg->images[image].state = IMG_LOADED;
    if (size_from_picture(pg, image))
        pg->stale = TRUE;
}

/* Blend a picture's alpha channel with colour bg, a row at a time,
   leaving it opaque. */
static void blend_alpha(Object *o, int w, int h, ULONG bg)
{
    UBYTE *row = malloc((size_t)w * 4);
    int y, x;
    unsigned br = (bg >> 16) & 0xFF, bgr = (bg >> 8) & 0xFF, bb = bg & 0xFF;
    if (!row)
        return;
    for (y = 0; y < h; y++) {
        if (!DoMethod(o, PDTM_READPIXELARRAY, (ULONG)row, PBPAFMT_ARGB, (ULONG)w * 4, 0UL, (ULONG)y, (ULONG)w, 1UL))
            break;
        for (x = 0; x < w; x++) {
            UBYTE *p = row + 4 * x;
            unsigned a = p[0];
            if (a != 255) {
                p[1] = (UBYTE)((p[1] * a + br * (255 - a) + 127) / 255);
                p[2] = (UBYTE)((p[2] * a + bgr * (255 - a) + 127) / 255);
                p[3] = (UBYTE)((p[3] * a + bb * (255 - a) + 127) / 255);
                p[0] = 255;
            }
        }
        DoMethod(o, PDTM_WRITEPIXELARRAY, (ULONG)row, PBPAFMT_ARGB, (ULONG)w * 4, 0UL, (ULONG)y, (ULONG)w, 1UL);
    }
    free(row);
}

int page_image_decode(Page *pg, int image, const void *data, long len)
{
    PageImage *pi;
    Object *o;
    struct BitMapHeader *bmh = NULL;
    ULONG *cregs = NULL, ncolors = 0;
    struct BitMap *bm = NULL;
    int tw, th;
    ULONG bg;

    if (image < 0 || image >= pg->nimages || !DataTypesBase || len <= 0)
        goto fail;
    pi = &pg->images[image];
    if (pi->dto) {
        /* decoded before: let the old one go (its lock and temp file too) */
        if (pi->scaled) {
            FreeBitMap(pi->scaled);
            pi->scaled = NULL;
        }
        free_anim(pg, pi);
        DisposeDTObject(pi->dto);
        pi->dto = NULL;
        pi->bm = NULL;
        delete_tmp(pi->tmpfile);
        pi->tmpfile = 0;
    }

    o = NULL;
    if (memory_ok) {
        o = NewDTObject(NULL,
                        DTA_SourceType, DTST_MEMORY,
                        DTA_SourceAddress, (ULONG)data,
                        DTA_SourceSize, (ULONG)len,
                        DTA_GroupID, GID_PICTURE,
                        PDTA_Remap, TRUE,
                        PDTA_Screen, (ULONG)pg->screen,
                        PDTA_DestMode, PMODE_V43,
                        PDTA_UseFriendBitMap, TRUE,
                        PDTA_FreeSourceBitMap, TRUE,
                        OBP_Precision, PRECISION_IMAGE,
                        TAG_END);
        if (!o)
            memory_ok = FALSE;
    }
    if (!o) {
        char name[48];
        BPTR fh;
        LONG wrote;

        pi->tmpfile = ++tmp_counter;
        tmp_name(name, sizeof(name), pi->tmpfile);
        fh = Open((CONST_STRPTR)name, MODE_NEWFILE);
        if (!fh)
            goto fail;
        wrote = Write(fh, (APTR)data, len);
        Close(fh);
        if (wrote == len)
            o = NewDTObject((APTR)name,
                            DTA_SourceType, DTST_FILE,
                            DTA_GroupID, GID_PICTURE,
                            PDTA_Remap, TRUE,
                            PDTA_Screen, (ULONG)pg->screen,
                            PDTA_DestMode, PMODE_V43,
                            PDTA_UseFriendBitMap, TRUE,
                            PDTA_FreeSourceBitMap, TRUE,
                            OBP_Precision, PRECISION_IMAGE,
                            TAG_END);
        if (!o)
            goto fail;
    }

    GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh,
                  PDTA_CRegs, (ULONG)&cregs,
                  PDTA_NumColors, (ULONG)&ncolors,
                  TAG_END);
    if (!bmh || bmh->bmh_Width == 0 || bmh->bmh_Height == 0) {
        DisposeDTObject(o);
        goto fail;
    }

    tw = bmh->bmh_Width;
    th = bmh->bmh_Height;
    if ((long)tw * th > MAX_IMAGE_PIXELS) {
        DisposeDTObject(o);
        goto fail;
    }

    /* A transparent colour becomes the page background: we have no
       background pictures yet, so this looks the same as a real mask. */
    bg = pg->doc->bgcolor != COLOR_DEFAULT && !pg->prefs->always_my_colors ? pg->doc->bgcolor
                                                                            : pg->prefs->bg_color;
    if (bmh->bmh_Masking == mskHasTransparentColor && cregs && bmh->bmh_Transparent < ncolors) {
        ULONG *c = cregs + 3 * bmh->bmh_Transparent;
        c[0] = ((bg >> 16) & 0xFF) * 0x01010101UL;
        c[1] = ((bg >> 8) & 0xFF) * 0x01010101UL;
        c[2] = (bg & 0xFF) * 0x01010101UL;
    } else {
        /* An alpha channel (PNG): blend each pixel with the page colour,
           as a real browser would over a plain background. */
        ULONG has_alpha = 0;
        GetDTAttrs(o, PDTA_AlphaChannel, (ULONG)&has_alpha, TAG_END);
        if (has_alpha || bmh->bmh_Masking == mskHasAlpha)
            blend_alpha(o, tw, th, bg);
    }

    if (!DoMethod(o, DTM_PROCLAYOUT, 0UL, 1UL)) {
        DisposeDTObject(o);
        goto fail;
    }
    GetDTAttrs(o, PDTA_DestBitMap, (ULONG)&bm, TAG_END);
    if (!bm)
        GetDTAttrs(o, PDTA_BitMap, (ULONG)&bm, TAG_END);
    if (!bm) {
        DisposeDTObject(o);
        goto fail;
    }

    pi->dto = o;
    pi->bm = bm;
    pi->w = (int)GetBitMapAttr(bm, BMA_WIDTH);
    pi->h = (int)GetBitMapAttr(bm, BMA_HEIGHT);
    /* The bitmap may be wider than the picture (row alignment). */
    if (pi->w > tw)
        pi->w = tw;
    if (pi->h > th)
        pi->h = th;
    pi->state = IMG_LOADED;
    if (pg->prefs->animate)
        make_anim(pg, pi, data, len, bg);
    if (size_from_picture(pg, image))
        pg->stale = TRUE;
    return 0;

fail:
    if (image >= 0 && image < pg->nimages) {
        delete_tmp(pg->images[image].tmpfile);
        pg->images[image].tmpfile = 0;
    }
    page_image_failed(pg, image);
    return -1;
}
