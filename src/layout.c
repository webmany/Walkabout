#include <stdlib.h>
#include <string.h>

#include "layout.h"

int layout_font_slot(const DocItem *it)
{
    return ((it->style & ST_FIXED) ? SZ_COUNT : 0) + it->size;
}

int layout_image_box(const Doc *doc, const Measurer *m, const DocItem *it,
                     int *w, int *h, int *border)
{
    const DocImage *im = &doc->images[it->image];
    int W = im->width, H = im->height, nw = 0, nh = 0;

    *border = im->border >= 0 ? im->border : (it->link >= 0 ? 2 : 0);
    if (*border > 20)
        *border = 20;
    if (m->image_size && m->image_size(m->ctx, it->image, &nw, &nh) && nw > 0 && nh > 0) {
        if (!W && !H) {
            W = nw;
            H = nh;
        } else if (!W) {
            W = (int)((long)nw * H / nh);
        } else if (!H) {
            H = (int)((long)nh * W / nw);
        }
    }
    if (W <= 0 || H <= 0)
        return 0;
    /* as for width= and height=: no box bigger than 4096 (line heights are 16-bit) */
    *w = W > 4096 ? 4096 : W;
    *h = H > 4096 ? 4096 : H;
    return 1;
}

void layout_control_size(const Doc *doc, const Measurer *m, const DocItem *it,
                         int *w, int *above, int *below)
{
    const DocControl *c = &doc->controls[it->image];
    int slot = layout_font_slot(it), a, d, fa, fd, zero, side, k, lh, total;

    m->metrics(m->ctx, slot, &a, &d);
    m->metrics(m->ctx, FIELD_SLOT, &fa, &fd);
    zero = m->text_width(m->ctx, FIELD_SLOT, 0, "0", 1);
    *w = 0;
    *above = a + 2;
    *below = d + 2;
    switch (c->type) {
    case FC_TEXT:
    case FC_PASSWORD:
        *w = c->size * zero + 2 * BOX_PAD + 2;
        *above = fa + 2;
        *below = fd + 2;
        break;
    case FC_CHECKBOX:
    case FC_RADIO:
        side = a > 6 ? a : 6;
        *w = side + 2;
        *above = side;
        *below = 0;
        break;
    case FC_SUBMIT:
    case FC_RESET:
    case FC_BUTTON:
    case FC_FILE:
        *w = m->text_width(m->ctx, slot, it->style, doc_text(doc, it), (int)it->len) + 2 * BOX_PAD + 10;
        break;
    case FC_SELECT:
        side = 0;
        for (k = 0; k < c->nopts; k++) {
            const char *t = doc_str(doc, doc->options[c->opt_first + k].text);
            int tw = m->text_width(m->ctx, slot, it->style, t, (int)strlen(t));
            if (tw > side)
                side = tw;
        }
        if (c->multiple)                    /* "+3" after the first choice */
            side += m->text_width(m->ctx, slot, it->style, " +99", 4);
        *w = side + 2 * BOX_PAD + 2 + 16;     /* room for the popup mark */
        break;
    case FC_TEXTAREA:
        lh = fa + fd + 1;
        total = c->rows * lh + 4;
        *w = c->cols * zero + 2 * BOX_PAD + 2;
        *below = fd + 2;
        *above = total - *below;
        break;
    }
}

/* A float: a picture or block at the left or right of its column, with
   lines beside it shortened until its bottom. */
#define MAX_FLOATS     16
#define FLOAT_GAP      8      /* between a float and the text beside it */
#define FLOAT_MIN_LINE 60     /* narrower than this beside floats: go below them */
typedef struct {
    long top, bottom;
    int  x0, x1;
    unsigned char side;       /* AL_LEFT or AL_RIGHT */
} Float;

typedef struct {
    Layout *lo;
    const Doc *doc;
    const Measurer *m;
    int width;

    long y;              /* top of the current line */
    long line_first;     /* first frag of the current line */
    int  line_open;      /* a line has been started */
    int  line_words;     /* words/boxes on it (a hanging bullet is not one) */
    int  left, right;    /* margins of the current line */
    int  x;              /* next position on the line */
    int  align;
    int  asc, desc;      /* tallest font on the line */
    int  pending_gap;    /* half lines to add before the next line, -1 none */
    int  placed_any;     /* something is on the page already */
    int  normal_height;  /* line height of the normal font */
    int  failed;
    int  box_left, box_right;   /* the column being filled (page or cell) */
    int  base_indent;           /* indent level of that column's own text */
    long bg_slot[16], bg_top[16];   /* open CSS backgrounds: box, and where it starts */
    int  bg_left[16], bg_right[16];  /* the column before it (margins and padding) */
    short bg_pad[16], bg_margin[16]; /* what goes below its contents, and below it */
    int  nbg;
    int  bg_extra;              /* open ones past the 16 followed */
    Float fl[MAX_FLOATS];       /* this column's floats */
    int  nfl;
    long fq[8];                 /* floats met mid-line: placed when it ends */
    int  nfq;
} State;

static void run_range(State *s, long i, long end);
static int  item_width(State *s, const DocItem *it);
static void measure_range(State *s, long i, long end, int base, int *pmin, int *pmax);
static long place_float(State *s, long i);
static long layout_table(State *s, long ti);

/* The room left between the floats at height y. */
static void float_edges(const State *s, long y, int *l, int *r)
{
    int i;
    *l = s->box_left;
    *r = s->box_right;
    for (i = 0; i < s->nfl; i++) {
        const Float *f = &s->fl[i];
        if (f->top > y || f->bottom <= y)
            continue;
        if (f->side == AL_LEFT) {
            if (f->x1 + FLOAT_GAP > *l)
                *l = f->x1 + FLOAT_GAP;
        } else if (f->x0 - FLOAT_GAP < *r) {
            *r = f->x0 - FLOAT_GAP;
        }
    }
}

/* The nearest bottom of a float beside height y, or -1 if none. */
static long float_next(const State *s, long y)
{
    long b = -1;
    int i;
    for (i = 0; i < s->nfl; i++)
        if (s->fl[i].top <= y && s->fl[i].bottom > y && (b < 0 || s->fl[i].bottom < b))
            b = s->fl[i].bottom;
    return b;
}

/* Below the floats on these sides (1 left, 2 right) and the text so far. */
static long floats_bottom(const State *s, int sides)
{
    long b = s->y;
    int i;
    for (i = 0; i < s->nfl; i++)
        if ((sides & (s->fl[i].side == AL_LEFT ? 1 : 2)) && s->fl[i].bottom > b)
            b = s->fl[i].bottom;
    return b;
}

/* Forget floats wholly above the current line. */
static void floats_forget(State *s)
{
    int i, n = 0;
    for (i = 0; i < s->nfl; i++)
        if (s->fl[i].bottom > s->y)
            s->fl[n++] = s->fl[i];
    s->nfl = n;
}

static int is_float_image(const Doc *doc, const DocItem *it)
{
    return it->type == IT_IMAGE && it->image >= 0 && it->image < doc->nimages &&
           doc->images[it->image].floated;
}

static int is_float_table(const Doc *doc, const DocItem *it)
{
    return it->type == IT_TABLE && it->image >= 0 && it->image < doc->nboxes &&
           doc->boxes[it->image].floated;
}

static int add_frag(State *s, long item, int x, int w)
{
    Layout *lo = s->lo;
    Frag *f;
    if (lo->nfrags == lo->cap) {
        long ncap = lo->cap ? lo->cap * 2 : 1024;
        Frag *nf = realloc(lo->frags, (size_t)ncap * sizeof(Frag));
        if (!nf) {
            s->failed = 1;
            return -1;
        }
        lo->frags = nf;
        lo->cap = ncap;
    }
    f = &lo->frags[lo->nfrags++];
    f->reach = f->low = 0;
    f->item = item;
    f->x = x;
    f->w = w;
    f->top = s->y;
    f->height = 0;
    f->baseline = 0;
    return 0;
}

static void use_font(State *s, int slot)
{
    int a, d;
    s->m->metrics(s->m->ctx, slot, &a, &d);
    if (a > s->asc) s->asc = a;
    if (d > s->desc) s->desc = d;
}

static void start_line(State *s, const DocItem *it)
{
    if (s->line_open)
        return;
    if (s->placed_any && s->pending_gap > 0)
        s->y += (long)s->pending_gap * s->normal_height / 2;
    s->pending_gap = -1;
    s->left = s->box_left + (it->indent > s->base_indent ? it->indent - s->base_indent : 0) * LAYOUT_INDENT;
    s->right = s->box_right;
    if (s->nfl) {
        /* shortened beside floats, or below them if too little is left */
        int fl, fr, ind = s->left - s->box_left;
        long nb;
        for (;;) {
            float_edges(s, s->y, &fl, &fr);
            if (fr - fl >= FLOAT_MIN_LINE || (nb = float_next(s, s->y)) < 0)
                break;
            s->y = nb;
        }
        if (fl > s->box_left)
            s->left = fl + ind;
        s->right = fr;
    }
    if (s->left > s->right - 40)
        s->left = s->right - 40 > s->box_left ? s->right - 40 : s->box_left;
    s->x = s->left;
    s->align = it->align;
    s->asc = s->desc = 0;
    s->line_first = s->lo->nfrags;
    s->line_open = 1;
    s->line_words = 0;
}

static void finish_line(State *s)
{
    Layout *lo = s->lo;
    long i;
    int h, shift = 0;

    if (!s->line_open)
        return;
    if (s->asc + s->desc == 0)
        use_font(s, 0);
    h = s->asc + s->desc + 1;
    if (s->align == AL_CENTER)
        shift = (s->right - s->x) / 2;
    else if (s->align == AL_RIGHT)
        shift = s->right - s->x;
    if (shift < 0)
        shift = 0;
    for (i = s->line_first; i < lo->nfrags; i++) {
        lo->frags[i].top = s->y;
        lo->frags[i].height = h;
        lo->frags[i].baseline = s->asc;
        lo->frags[i].x += shift;
    }
    s->y += h;
    s->line_open = 0;
    s->placed_any = 1;
    if (s->nfq) {
        /* floats met on that line go below it */
        long q[8];
        int k, n = s->nfq;
        memcpy(q, s->fq, sizeof(q));
        s->nfq = 0;
        for (k = 0; k < n; k++)
            place_float(s, q[k]);
    }
}

static int item_width(State *s, const DocItem *it)
{
    int w;
    if (it->type == IT_CONTROL) {
        int ab, be;
        layout_control_size(s->doc, s->m, it, &w, &ab, &be);
        return w;
    }
    if (it->type == IT_IMAGE) {
        int iw, ih, b;
        if (layout_image_box(s->doc, s->m, it, &iw, &ih, &b))
            return iw + 2 * b;
        w = s->m->text_width(s->m->ctx, layout_font_slot(it), it->style,
                             doc_text(s->doc, it), (int)it->len);
        if (w < IMAGE_PLACEHOLDER_W)
            w = IMAGE_PLACEHOLDER_W;
        return w + 2 * BOX_PAD + 2;
    }
    w = s->m->text_width(s->m->ctx, layout_font_slot(it), it->style,
                             doc_text(s->doc, it), (int)it->len);
    if (it->type == IT_BOX)
        w += 2 * BOX_PAD + 2;
    return w;
}

/* Place a run of TEXT/BOX items that must stay together (no space between
   them). Returns the index after the run. */
static long place_group(State *s, long i, long end)
{
    const Doc *doc = s->doc;
    const DocItem *first = &doc->items[i];
    long j = i, k;
    int gw = 0, sw = 0;

    do {
        gw += item_width(s, &doc->items[j]);
        j++;
    } while (j < end &&
             (doc->items[j].type == IT_TEXT || doc->items[j].type == IT_BOX ||
              doc->items[j].type == IT_IMAGE || doc->items[j].type == IT_CONTROL) &&
             doc->items[j].space == 0 && !is_float_image(doc, &doc->items[j]));

    if (s->line_open && s->line_words && first->space)
        sw = s->m->text_width(s->m->ctx, layout_font_slot(first), first->style, " ", 1);

    if (s->line_open && s->line_words && s->x + sw + gw > s->right) {
        finish_line(s);
        sw = 0;
    }
    start_line(s, first);
    if (!s->line_words && s->nfl && s->lo->nfrags == s->line_first) {
        /* too wide for the room beside the floats: below them */
        long nb;
        while (s->x + gw > s->right && (nb = float_next(s, s->y)) >= 0) {
            s->line_open = 0;
            s->y = nb;
            start_line(s, first);
        }
    }
    s->x += sw;

    for (k = i; k < j; k++) {
        const DocItem *it = &doc->items[k];
        int w = item_width(s, it);
        if (add_frag(s, k, s->x, w) != 0)
            return doc->nitems;
        if (it->type == IT_CONTROL) {
            int cw, ab, be;
            layout_control_size(doc, s->m, it, &cw, &ab, &be);
            if (ab > s->asc) s->asc = ab;
            if (be > s->desc) s->desc = be;
        } else if (it->type == IT_IMAGE) {
            int iw, ih, b;
            if (layout_image_box(doc, s->m, it, &iw, &ih, &b)) {
                /* Sits on the baseline; no font needed for a line of images. */
                if (ih + 2 * b > s->asc)
                    s->asc = ih + 2 * b;
            } else {
                use_font(s, layout_font_slot(it));
                if (s->desc < BOX_PAD)
                    s->desc = BOX_PAD;
            }
        } else {
            use_font(s, layout_font_slot(it));
            if (it->type == IT_BOX && s->desc < BOX_PAD)
                s->desc = BOX_PAD;      /* room for the frame */
        }
        s->x += w;
        s->line_words++;
    }
    return j;
}

static long layout_table(State *s, long ti);

/* Lay out items i..end-1 into the current column. */
static long add_box(State *s, int kind);

#define BG_PAD 2

static void end_background(State *s)
{
    LBox *b;
    int n = --s->nbg;
    s->y += s->bg_pad[n];
    s->box_left = s->bg_left[n];
    s->box_right = s->bg_right[n];
    if (s->bg_slot[n] >= 0) {
        b = &s->lo->boxes[s->bg_slot[n]];
        b->top = s->bg_top[n];
        b->h = (int)(s->y - b->top);
        if (b->h <= 2 * s->bg_pad[n])
            b->w = 0;                 /* nothing in it */
    }
    s->y += s->bg_margin[n];
    s->placed_any = 1;
}

/* Put the float starting at item i (a picture, a floated block, or a
   floated table) at the left or right of the column, at the current
   height or lower down where it fits. Returns the item after it. */
static long place_float(State *s, long i)
{
    const Doc *doc = s->doc;
    const DocItem *it = &doc->items[i];
    int side, W, need, cw, fl = 0, fr = 0, x, minx, maxx, colw = s->box_right - s->box_left;
    long y, nb, start, end, next, bottom, f0 = s->lo->nfrags, b0 = s->lo->nboxes, k;
    int is_table = it->type == IT_TABLE;
    int positioned = it->type == IT_FLOAT_START && it->align == AL_CENTER;
    Float *f;
    State sub;

    if (positioned)
        goto block;                       /* out of the flow: no gap, no float */
    if (s->placed_any && s->pending_gap > 0)
        s->y += (long)s->pending_gap * s->normal_height / 2;
    s->pending_gap = -1;
    if (s->nfl == MAX_FLOATS)
        floats_forget(s);
    if (s->nfl == MAX_FLOATS) {
        s->y = floats_bottom(s, 3);
        s->nfl = 0;
    }

    if (it->type == IT_IMAGE) {
        int iw, ih, b, a, d;
        long h;
        side = doc->images[it->image].floated - 1;
        if (layout_image_box(doc, s->m, it, &iw, &ih, &b)) {
            W = iw + 2 * b;
            h = ih + 2 * b;
        } else {
            W = item_width(s, it);
            s->m->metrics(s->m->ctx, layout_font_slot(it), &a, &d);
            h = a + d + 1 + 2 * BOX_PAD;
        }
        for (y = s->y;; y = nb) {
            float_edges(s, y, &fl, &fr);
            if (fr - fl >= W || (nb = float_next(s, y)) < 0)
                break;
        }
        x = side == AL_LEFT ? fl : fr - W;
        if (x < s->box_left)
            x = s->box_left;
        if (add_frag(s, i, x, W) != 0)
            return i + 1;
        f0 = s->lo->nfrags - 1;
        s->lo->frags[f0].top = y;
        s->lo->frags[f0].height = (int)h;
        s->lo->frags[f0].baseline = layout_image_box(doc, s->m, it, &iw, &ih, &b) ? (int)h : (int)h - BOX_PAD - 2;
        f = &s->fl[s->nfl++];
        f->top = y;
        f->bottom = y + h + FLOAT_GAP / 2;
        f->x0 = x;
        f->x1 = x + W;
        f->side = (unsigned char)side;
        s->placed_any = 1;
        return i + 1;
    }

block:
    /* a block or table: where its contents start and end */
    if (is_table) {
        int depth = 0;
        side = doc->boxes[it->image].align == AL_LEFT ? AL_LEFT : AL_RIGHT;
        start = i;
        for (end = i; end < doc->nitems; end++) {
            if (doc->items[end].type == IT_TABLE)
                depth++;
            else if (doc->items[end].type == IT_TABLE_END && --depth == 0)
                break;
        }
        if (end < doc->nitems)
            end++;
        next = end;
    } else {
        int depth = 0;
        side = it->align == AL_LEFT ? AL_LEFT : AL_RIGHT;
        start = i + 1;
        for (end = i; end < doc->nitems; end++) {
            if (doc->items[end].type == IT_FLOAT_START)
                depth++;
            else if (doc->items[end].type == IT_FLOAT_END && --depth == 0)
                break;
        }
        next = end < doc->nitems ? end + 1 : end;
    }

    /* how wide: as given, else as wide as its contents want, up to half
       the column (more if a word or picture in it needs it) */
    W = colw;
    need = 40;
    if (!is_table) {
        const DocBox *bx = it->image >= 0 && it->image < doc->nboxes ? &doc->boxes[it->image] : NULL;
        int minw = 0, maxw = 0;
        measure_range(s, start, end, start < end ? doc->items[start].indent : 0, &minw, &maxw);
        if (bx && bx->width)
            W = bx->width_pct ? (int)((long)colw * bx->width / 100) : bx->width;
        else if (positioned)
            W = maxw;                     /* as wide as it wants */
        else
            W = maxw < colw / 2 ? maxw : colw / 2;
        if (W < minw)
            W = minw;
        if (W > colw)
            W = colw;
        if (W < 1)
            W = 1;
        need = W;
    }
    if (positioned) {
        /* where its top, left or right say (from the page), else where it would have been */
        const DocBox *bx = it->image >= 0 && it->image < doc->nboxes ? &doc->boxes[it->image] : NULL;
        int pw = s->width;
        cw = W;
        if (cw > pw - 2 * LAYOUT_MARGIN)
            cw = pw - 2 * LAYOUT_MARGIN;
        if (cw < 1)
            cw = 1;
        y = s->y;                         /* the gap above it, without using it up */
        if (s->placed_any && s->pending_gap > 0)
            y += (long)s->pending_gap * s->normal_height / 2;
        x = s->box_left;
        if (bx && bx->box[0] != POS_UNSET)
            y = bx->box[0] > 0 ? bx->box[0] : 0;
        if (bx && bx->box[3] != POS_UNSET)
            x = bx->box[3];
        else if (bx && bx->box[1] != POS_UNSET)
            x = pw - bx->box[1] - cw;
        if (x + cw > pw)
            x = pw - cw;
        if (x < 0)
            x = 0;
    } else {
    for (y = s->y;; y = nb) {
        float_edges(s, y, &fl, &fr);
        if (fr - fl >= need || (nb = float_next(s, y)) < 0)
            break;
    }
    cw = is_table ? fr - fl : (W < fr - fl ? W : fr - fl);
    if (cw < 1)
        cw = 1;
    x = side == AL_LEFT ? fl : fr - cw;
    }

    sub = *s;
    sub.nfl = sub.nfq = 0;
    sub.box_left = x;
    sub.box_right = x + cw;
    sub.base_indent = start < end ? doc->items[start].indent : 0;
    sub.y = y;
    sub.line_open = 0;
    sub.placed_any = 0;
    sub.pending_gap = -1;
    if (is_table)
        layout_table(&sub, start);        /* not run_range: it would float it again */
    else
        run_range(&sub, start, end);
    finish_line(&sub);
    bottom = floats_bottom(&sub, 3);
    if (sub.failed)
        s->failed = 1;

    /* where its contents really are; then over to its side */
    minx = x + cw;
    maxx = x;
    for (k = f0; k < s->lo->nfrags; k++) {
        if (s->lo->frags[k].x < minx)
            minx = s->lo->frags[k].x;
        if (s->lo->frags[k].x + s->lo->frags[k].w > maxx)
            maxx = s->lo->frags[k].x + s->lo->frags[k].w;
    }
    for (k = b0; k < s->lo->nboxes; k++) {
        if (s->lo->boxes[k].x < minx)
            minx = s->lo->boxes[k].x;
        if (s->lo->boxes[k].x + s->lo->boxes[k].w > maxx)
            maxx = s->lo->boxes[k].x + s->lo->boxes[k].w;
    }
    if (maxx <= minx || bottom <= y || positioned)
        return next;                      /* nothing in it, or out of the flow */
    {
        int dx = side == AL_RIGHT ? x + cw - maxx : x - minx;
        if (dx) {
            for (k = f0; k < s->lo->nfrags; k++)
                s->lo->frags[k].x += dx;
            for (k = b0; k < s->lo->nboxes; k++)
                s->lo->boxes[k].x += dx;
            minx += dx;
            maxx += dx;
        }
    }
    x = minx;
    f = &s->fl[s->nfl++];
    f->top = y;
    f->bottom = bottom + FLOAT_GAP / 2;
    f->x0 = x;
    f->x1 = maxx;
    f->side = (unsigned char)side;
    s->placed_any = 1;
    return next;
}

static void run_range(State *s, long i, long end)
{
    const Doc *doc = s->doc;
    const Measurer *m = s->m;
    int nbg0 = s->nbg;

    while (i < end && !s->failed) {
        const DocItem *it = &doc->items[i];

        if (is_float_image(doc, it) || it->type == IT_FLOAT_START || is_float_table(doc, it)) {
            long next;
            if (it->type == IT_IMAGE) {
                next = i + 1;
            } else {
                int depth = 0;
                int open = it->type, close = open == IT_TABLE ? IT_TABLE_END : IT_FLOAT_END;
                for (next = i; next < end; next++) {
                    if (doc->items[next].type == open)
                        depth++;
                    else if (doc->items[next].type == close && --depth == 0)
                        break;
                }
                if (next < end)
                    next++;
            }
            if (it->type == IT_TABLE)
                finish_line(s);
            if (s->line_open && s->nfq < 8)
                s->fq[s->nfq++] = i;      /* after this line */
            else
                place_float(s, i);
            i = next;
            continue;
        }

        switch (it->type) {
        case IT_TEXT:
        case IT_BOX:
        case IT_IMAGE:
        case IT_CONTROL:
            i = place_group(s, i, end);
            continue;

        case IT_CLEAR:
            finish_line(s);
            s->y = floats_bottom(s, it->space);
            floats_forget(s);
            break;

        case IT_FLOAT_END:
            break;                        /* a stray end */

        case IT_BREAK:
            if (s->line_open) {
                finish_line(s);
            } else {
                int fa, fd;
                start_line(s, it);        /* applies any pending gap */
                s->line_open = 0;
                m->metrics(m->ctx, layout_font_slot(it), &fa, &fd);
                s->y += fa + fd + 1;
                s->placed_any = 1;
            }
            break;

        case IT_BLOCK:
            finish_line(s);
            if (it->space > s->pending_gap)
                s->pending_gap = it->space;
            break;

        case IT_HR:
            finish_line(s);
            start_line(s, it);
            add_frag(s, i, s->left, s->right - s->left);
            s->asc = 4;
            s->desc = 3;
            finish_line(s);
            break;

        case IT_BULLET: {
            int w, bx;
            finish_line(s);
            start_line(s, it);
            if (it->len) {
                w = item_width(s, it);
                use_font(s, layout_font_slot(it));
            } else {
                int fa, fd;
                m->metrics(m->ctx, layout_font_slot(it), &fa, &fd);
                w = fa / 2 + 2;            /* a small disc */
                use_font(s, layout_font_slot(it));
            }
            bx = s->left - w - 6;
            if (bx < s->box_left - LAYOUT_MARGIN + 2)
                bx = s->box_left - LAYOUT_MARGIN + 2;
            if (bx < 2)
                bx = 2;
            add_frag(s, i, bx, w);      /* hangs in the margin left of the text */
            break;
        }

        case IT_TABLE:
            finish_line(s);
            if (s->placed_any && s->pending_gap > 0)
                s->y += (long)s->pending_gap * s->normal_height / 2;
            s->pending_gap = -1;
            if (s->nfl) {
                /* beside floats: in the room between them, or below them */
                int fl, fr, bl = s->box_left, br = s->box_right;
                float_edges(s, s->y, &fl, &fr);
                if (fl > bl || fr < br) {
                    if (fr - fl < 200) {
                        s->y = floats_bottom(s, 3);
                        floats_forget(s);
                    } else {
                        s->box_left = fl;
                        s->box_right = fr;
                        i = layout_table(s, i);
                        s->box_left = bl;
                        s->box_right = br;
                        s->placed_any = 1;
                        continue;
                    }
                }
            }
            i = layout_table(s, i);
            s->placed_any = 1;
            continue;

        case IT_BG_START: {
            const DocBox *db = it->image >= 0 && it->image < doc->nboxes ? &doc->boxes[it->image] : NULL;
            long gap = 0;
            finish_line(s);
            if (s->placed_any && s->pending_gap > 0)
                gap = (long)s->pending_gap * s->normal_height / 2;
            if (db && db->box[0] > gap)
                gap = db->box[0];         /* margins collapse with the gap above */
            s->y += gap;
            s->pending_gap = -1;
            if (s->nbg < 16) {
                long slot = add_box(s, LB_BLOCK);
                int n = s->nbg, x, r;
                s->bg_left[n] = s->box_left;
                s->bg_right[n] = s->box_right;
                if (db) {
                    int colw = s->box_right - s->box_left, w = 0, lauto = db->box[3] == BOX_AUTO,
                        rauto = db->box[1] == BOX_AUTO, pl = db->box[7], pr = db->box[5];
                    x = s->box_left + (lauto ? 0 : db->box[3]);
                    r = s->box_right - (rauto ? 0 : db->box[1]);
                    if (db->width > 0)
                        w = (db->width_pct ? colw * db->width / 100 : db->width) + pl + pr;
                    if (db->max_width > 0) {
                        int mw = (db->max_width_pct ? colw * db->max_width / 100 : db->max_width) + pl + pr;
                        if (!w || w > mw)
                            w = mw;
                    }
                    if (w > 0 && w < r - x) {
                        if (lauto && rauto)
                            x += (r - x - w) / 2;
                        else if (lauto)
                            x = r - w;
                        r = x + w;
                    }
                    if (r - x < 16) {             /* no room for the margins: drop them */
                        x = s->box_left;
                        r = s->box_right;
                    }
                    if (r - x - pl - pr < 16)
                        pl = pr = 0;
                    s->box_left = x + pl;
                    s->box_right = r - pr;
                    s->bg_pad[n] = db->box[6];
                    s->bg_margin[n] = db->box[2] > 0 ? db->box[2] : 0;
                    s->y += db->box[4];
                } else {                          /* a plain background: a little around the text */
                    x = s->box_left > 4 ? s->box_left - 4 : 0;
                    r = s->box_right + 4;
                    s->bg_pad[n] = BG_PAD;
                    s->bg_margin[n] = 0;
                }
                if (slot >= 0) {
                    LBox *b = &s->lo->boxes[slot];
                    b->bg = it->color;
                    b->x = x;
                    b->w = r - x;
                }
                s->bg_slot[n] = slot;
                s->bg_top[n] = s->y - (db ? db->box[4] : 0);
                s->nbg++;
                if (!db)
                    s->y += BG_PAD;
            } else {
                s->bg_extra++;              /* too deep: counted, not drawn */
            }
            break;
        }

        case IT_BG_END:
            finish_line(s);
            if (s->bg_extra > 0)
                s->bg_extra--;
            else if (s->nbg > nbg0)
                end_background(s);
            break;

        default:                        /* stray table items: nothing to place */
            break;
        }
        i++;
    }
    if (s->nbg > nbg0) {                /* a background left open: end it here */
        finish_line(s);
        while (s->nbg > nbg0)
            end_background(s);
    }
}

/* ------------------------------------------------------------------ */
/* Tables                                                              */

#define MAX_COLS 64

typedef struct {
    long item;              /* the IT_CELL */
    long start, end;        /* its contents */
    int  row, col, cs, rs;
    int  min, max;          /* widths it needs, padding included */
    int  fixed;             /* width= in pixels */
    long frag_first, frag_end, box_first, box_end, box_slot;
    long need;              /* height it needs, padding included */
} TCell;

typedef struct {
    const DocBox *bx;
    long end;               /* index after the IT_TABLE_END */
    TCell *cells;
    int  ncells, cap;
    int  nrows, ncols;
    int  cmin[MAX_COLS], cmax[MAX_COLS], cw[MAX_COLS], cpct[MAX_COLS];
    unsigned char cfixed[MAX_COLS];
    int  border, pad, spacing, cb;   /* cb: cell frame width */
    int  min, max;          /* whole table */
} Table;

static const DocBox *docbox(const Doc *doc, const DocItem *it)
{
    static const DocBox none = { 0, 0, AL_LEFT, VA_MIDDLE, 0, 0, 0, 0, 1, 2, 1, 1, COLOR_DEFAULT, {0}, 0, 0 };
    return it->image >= 0 && it->image < doc->nboxes ? &doc->boxes[it->image] : &none;
}

static void measure_table(State *s, long ti, Table *t);

/* Narrowest width the items can be squeezed into (the widest word or
   picture) and the width they take with no wrapping at all. */
static void measure_range(State *s, long i, long end, int base, int *pmin, int *pmax)
{
    const Doc *doc = s->doc;
    int min = 0, max = 0, cur = 0, words = 0, lead = 0;

    while (i < end && !s->failed) {
        const DocItem *it = &doc->items[i];
        int ind = (it->indent > base ? it->indent - base : 0) * LAYOUT_INDENT;
        switch (it->type) {
        case IT_TEXT:
        case IT_BOX:
        case IT_IMAGE:
        case IT_CONTROL: {
            long j = i;
            int gw = 0, sw = 0;
            do {
                gw += item_width(s, &doc->items[j]);
                j++;
            } while (j < end &&
                     (doc->items[j].type == IT_TEXT || doc->items[j].type == IT_BOX ||
                      doc->items[j].type == IT_IMAGE || doc->items[j].type == IT_CONTROL) &&
                     doc->items[j].space == 0);
            if (words && it->space)
                sw = s->m->text_width(s->m->ctx, layout_font_slot(it), it->style, " ", 1);
            if (!words) {
                lead = ind;
                cur = lead;
            }
            cur += sw + gw;
            words++;
            if (lead + gw > min)
                min = lead + gw;
            i = j;
            continue;
        }
        case IT_TABLE: {
            Table t;
            if (cur > max)
                max = cur;
            cur = words = 0;
            measure_table(s, i, &t);
            if (ind + t.min > min)
                min = ind + t.min;
            if (ind + t.max > max)
                max = ind + t.max;
            i = t.end;
            continue;
        }
        case IT_HR:
            if (ind + 8 > min)
                min = ind + 8;
            /* fall through */
        case IT_BREAK:
        case IT_BLOCK:
        case IT_BULLET:
            if (cur > max)
                max = cur;
            cur = words = 0;
            break;
        default:
            break;
        }
        i++;
    }
    if (cur > max)
        max = cur;
    if (max < min)
        max = min;
    *pmin = min;
    *pmax = max;
}

/* Find the cells of the table starting at item ti, their grid places and
   the widths they need. The caller frees t->cells. */
static void scan_table(State *s, long ti, Table *t)
{
    const Doc *doc = s->doc;
    const DocItem *tit = &doc->items[ti];
    int spanleft[MAX_COLS];
    long k = ti + 1;
    int row = -1, col = 0, c, i;

    memset(t, 0, sizeof(*t));
    t->bx = docbox(doc, tit);
    t->border = t->bx->border;
    t->pad = t->bx->padding;
    t->spacing = t->bx->spacing;
    t->cb = t->border ? 1 : 0;
    t->end = doc->nitems;
    memset(spanleft, 0, sizeof(spanleft));

    while (k < doc->nitems) {
        const DocItem *it = &doc->items[k];
        if (it->type == IT_TABLE_END) {
            t->end = k + 1;
            break;
        }
        if (it->type == IT_ROW) {
            if (row >= 0)
                for (c = 0; c < MAX_COLS; c++)
                    if (spanleft[c] > 0)
                        spanleft[c]--;
            row++;
            col = 0;
        } else if (it->type == IT_CELL) {
            const DocBox *b = docbox(doc, it);
            long j = k + 1;
            int depth = 0;
            TCell *tc;
            while (j < doc->nitems) {
                int ty = doc->items[j].type;
                if (ty == IT_TABLE)
                    depth++;
                else if (ty == IT_TABLE_END && --depth < 0)
                    break;
                else if (ty == IT_CELL_END && depth == 0)
                    break;
                j++;
            }
            if (row < 0)
                row = 0;
            while (col < MAX_COLS && spanleft[col] > 0)
                col++;
            if (col < MAX_COLS) {
                if (t->ncells == t->cap) {
                    int ncap = t->cap ? t->cap * 2 : 16;
                    TCell *nc = realloc(t->cells, (size_t)ncap * sizeof(TCell));
                    if (!nc) {
                        s->failed = 1;
                        break;
                    }
                    t->cells = nc;
                    t->cap = ncap;
                }
                tc = &t->cells[t->ncells++];
                memset(tc, 0, sizeof(*tc));
                tc->item = k;
                tc->start = k + 1;
                tc->end = j;
                tc->row = row;
                tc->col = col;
                tc->cs = b->colspan;        /* 0: every column (caption) */
                tc->rs = b->rowspan;
                if (col + tc->cs > MAX_COLS)
                    tc->cs = MAX_COLS - col;
                for (c = col; c < col + (tc->cs ? tc->cs : 1); c++)
                    spanleft[c] = tc->rs;
                col += tc->cs ? tc->cs : 1;
                if (col > t->ncols && tc->cs)
                    t->ncols = col;
            }
            k = j < doc->nitems && doc->items[j].type == IT_CELL_END ? j + 1 : j;
            continue;
        } else if (it->type == IT_TABLE) {
            /* a table outside any cell (shouldn't happen): skip it */
            int depth = 0;
            for (; k < doc->nitems; k++) {
                if (doc->items[k].type == IT_TABLE)
                    depth++;
                else if (doc->items[k].type == IT_TABLE_END && --depth == 0)
                    break;
            }
        }
        k++;
    }
    t->nrows = row + 1;
    if (t->ncols < 1)
        t->ncols = 1;

    for (i = 0; i < t->ncells; i++) {
        TCell *tc = &t->cells[i];
        const DocBox *b = docbox(doc, &doc->items[tc->item]);
        int mn, mx, extra = 2 * (t->pad + t->cb);
        if (tc->cs == 0)
            tc->cs = t->ncols - tc->col > 0 ? t->ncols - tc->col : 1;
        if (tc->row + tc->rs > t->nrows)
            tc->rs = t->nrows - tc->row;
        measure_range(s, tc->start, tc->end, doc->items[tc->item].indent, &mn, &mx);
        if (b->nowrap)
            mn = mx;
        tc->min = mn + extra;
        tc->max = mx + extra;
        if (b->width && !b->width_pct) {
            if (b->width > tc->max)
                tc->max = b->width;
            if (tc->max < tc->min)
                tc->max = tc->min;
            tc->fixed = 1;
        }
    }

    /* column widths: single cells first, then spread the spanning ones */
    for (i = 0; i < t->ncells; i++) {
        TCell *tc = &t->cells[i];
        const DocBox *b = docbox(doc, &doc->items[tc->item]);
        if (tc->cs != 1)
            continue;
        if (tc->min > t->cmin[tc->col]) t->cmin[tc->col] = tc->min;
        if (tc->max > t->cmax[tc->col]) t->cmax[tc->col] = tc->max;
        if (tc->fixed) t->cfixed[tc->col] = 1;
        if (b->width && b->width_pct && b->width > t->cpct[tc->col])
            t->cpct[tc->col] = b->width;
    }
    for (i = 0; i < t->ncells; i++) {
        TCell *tc = &t->cells[i];
        int smin = t->spacing * (tc->cs - 1), smax = smin;
        if (tc->cs == 1)
            continue;
        for (c = tc->col; c < tc->col + tc->cs; c++) {
            smin += t->cmin[c];
            smax += t->cmax[c];
        }
        for (c = tc->col; c < tc->col + tc->cs; c++) {
            if (tc->min > smin)
                t->cmin[c] += (tc->min - smin) / tc->cs + (c == tc->col ? (tc->min - smin) % tc->cs : 0);
            if (tc->max > smax)
                t->cmax[c] += (tc->max - smax) / tc->cs + (c == tc->col ? (tc->max - smax) % tc->cs : 0);
        }
    }
    t->min = t->max = 2 * t->border + t->spacing * (t->ncols + 1);
    for (c = 0; c < t->ncols; c++) {
        if (t->cmax[c] < t->cmin[c])
            t->cmax[c] = t->cmin[c];
        t->min += t->cmin[c];
        t->max += t->cmax[c];
    }
}

static void measure_table(State *s, long ti, Table *t)
{
    scan_table(s, ti, t);
    free(t->cells);
    t->cells = NULL;
    if (t->bx->width && !t->bx->width_pct) {
        int w = t->bx->width > t->min ? t->bx->width : t->min;
        t->min = t->max = w;
    }
}

static long add_box(State *s, int kind)
{
    Layout *lo = s->lo;
    LBox *b;
    if (lo->nboxes == lo->boxcap) {
        long ncap = lo->boxcap ? lo->boxcap * 2 : 64;
        LBox *nb = realloc(lo->boxes, (size_t)ncap * sizeof(LBox));
        if (!nb) {
            s->failed = 1;
            return -1;
        }
        lo->boxes = nb;
        lo->boxcap = ncap;
    }
    b = &lo->boxes[lo->nboxes];
    memset(b, 0, sizeof(*b));
    b->kind = (unsigned char)kind;
    b->bg = COLOR_DEFAULT;
    return lo->nboxes++;
}

/* Share out 'content' pixels between the columns. */
static void column_widths(Table *t, int content, int stretch)
{
    int c, summin = 0, summax = 0, n = t->ncols;
    for (c = 0; c < n; c++) {
        if (t->cpct[c]) {
            int want = (int)((long)content * t->cpct[c] / 100);
            if (want > t->cmax[c]) t->cmax[c] = want;
            t->cfixed[c] = 1;
        }
        summin += t->cmin[c];
        summax += t->cmax[c];
    }
    if (content >= summax) {
        int extra = content - summax, flex = 0, flexmax = 0, given = 0, last = -1;
        for (c = 0; c < n; c++)
            t->cw[c] = t->cmax[c];
        if (!stretch || !extra)
            return;
        for (c = 0; c < n; c++)
            if (!t->cfixed[c]) {
                flex++;
                flexmax += t->cmax[c];
            }
        for (c = 0; c < n; c++) {
            int add;
            if (flex && t->cfixed[c])
                continue;
            if (flex)
                add = flexmax ? (int)((long)extra * t->cmax[c] / flexmax) : extra / flex;
            else
                add = summax ? (int)((long)extra * t->cmax[c] / summax) : extra / n;
            t->cw[c] += add;
            given += add;
            last = c;
        }
        if (last >= 0)
            t->cw[last] += extra - given;      /* rounding */
    } else if (content > summin && summax > summin) {
        long room = content - summin, span = summax - summin;
        for (c = 0; c < n; c++)
            t->cw[c] = t->cmin[c] + (int)(room * (t->cmax[c] - t->cmin[c]) / span);
    } else {
        for (c = 0; c < n; c++)
            t->cw[c] = t->cmin[c];
    }
}

static void shift_cell(State *s, const TCell *tc, long dy)
{
    long k;
    if (!dy)
        return;
    for (k = tc->frag_first; k < tc->frag_end; k++)
        s->lo->frags[k].top += dy;
    for (k = tc->box_first; k < tc->box_end; k++)
        s->lo->boxes[k].top += dy;
}

/* Lay out the table starting at item ti at s->y; returns the item after it. */
static long layout_table(State *s, long ti)
{
    const Doc *doc = s->doc;
    const DocItem *tit = &doc->items[ti];
    Table t;
    int avail, left, W, content, tx, c, i, r;
    long y0 = s->y, ry, *rtop, *rh, tbox;
    long end;

    scan_table(s, ti, &t);
    end = t.end;
    if (s->failed || !t.ncells) {
        free(t.cells);
        return end;
    }

    left = s->box_left + (tit->indent > s->base_indent ? tit->indent - s->base_indent : 0) * LAYOUT_INDENT;
    avail = s->box_right - left;
    if (t.bx->width && t.bx->width_pct)
        W = (int)((long)avail * t.bx->width / 100);
    else if (t.bx->width)
        W = t.bx->width;
    else
        W = t.max < avail ? t.max : avail;
    if (W < t.min)
        W = t.min;
    content = W - 2 * t.border - t.spacing * (t.ncols + 1);
    column_widths(&t, content, t.bx->width != 0);
    W = 2 * t.border + t.spacing * (t.ncols + 1);
    for (c = 0; c < t.ncols; c++)
        W += t.cw[c];

    tx = left;
    if (t.bx->align == AL_CENTER && W < avail)
        tx = left + (avail - W) / 2;
    else if (t.bx->align == AL_RIGHT && W < avail)
        tx = s->box_right - W;

    rtop = calloc((size_t)t.nrows + 1, sizeof(long));
    rh = calloc((size_t)t.nrows + 1, sizeof(long));
    if (!rtop || !rh) {
        free(rtop);
        free(rh);
        free(t.cells);
        s->failed = 1;
        return end;
    }

    tbox = add_box(s, LB_TABLE);
    ry = y0 + t.border + t.spacing;
    for (r = 0; r < t.nrows && !s->failed; r++) {
        rtop[r] = ry;
        for (i = 0; i < t.ncells; i++) {
            TCell *tc = &t.cells[i];
            State sub;
            int x, w, inset = t.cb + t.pad;
            if (tc->row != r)
                continue;
            x = tx + t.border + t.spacing;
            for (c = 0; c < tc->col; c++)
                x += t.cw[c] + t.spacing;
            w = t.spacing * (tc->cs - 1);
            for (c = tc->col; c < tc->col + tc->cs; c++)
                w += t.cw[c];

            tc->box_slot = add_box(s, LB_CELL);
            if (tc->box_slot >= 0) {
                LBox *b = &s->lo->boxes[tc->box_slot];
                const DocBox *db = docbox(doc, &doc->items[tc->item]);
                b->x = x;
                b->w = w;
                b->bg = db->bgcolor;
                b->border = (unsigned char)(db->caption ? 0 : t.cb);
            }
            sub = *s;
            sub.box_left = x + inset;
            sub.box_right = x + w - inset;
            if (sub.box_right < sub.box_left + 1)
                sub.box_right = sub.box_left + 1;
            sub.base_indent = doc->items[tc->item].indent;
            sub.y = ry + inset;
            sub.line_open = 0;
            sub.placed_any = 0;
            sub.pending_gap = -1;
            sub.nfl = sub.nfq = 0;
            tc->frag_first = s->lo->nfrags;
            tc->box_first = s->lo->nboxes;
            run_range(&sub, tc->start, tc->end);
            finish_line(&sub);
            sub.y = floats_bottom(&sub, 3);   /* tall enough for its floats */
            if (sub.failed)
                s->failed = 1;
            tc->frag_end = s->lo->nfrags;
            tc->box_end = s->lo->nboxes;
            tc->need = sub.y - ry + inset;
            if (tc->frag_first == tc->frag_end && tc->box_slot >= 0)
                s->lo->boxes[tc->box_slot].border = 0;   /* empty cells get no frame */
            if (tc->rs == 1 && tc->need > rh[r])
                rh[r] = tc->need;
        }
        /* cells spanning down to this row may need it taller */
        for (i = 0; i < t.ncells; i++) {
            TCell *tc = &t.cells[i];
            long have;
            int k;
            if (tc->rs < 2 || tc->row + tc->rs - 1 != r)
                continue;
            have = rh[r] + (long)t.spacing * (tc->rs - 1);
            for (k = tc->row; k < r; k++)
                have += rh[k];
            if (tc->need > have)
                rh[r] += tc->need - have;
        }
        ry += rh[r] + t.spacing;
    }

    /* now the heights are known: frames, and vertical alignment */
    for (i = 0; i < t.ncells; i++) {
        TCell *tc = &t.cells[i];
        const DocBox *db = docbox(doc, &doc->items[tc->item]);
        long h = (long)t.spacing * (tc->rs - 1), dy = 0;
        int k;
        for (k = tc->row; k < tc->row + tc->rs; k++)
            h += rh[k];
        if (tc->box_slot >= 0) {
            s->lo->boxes[tc->box_slot].top = rtop[tc->row];
            s->lo->boxes[tc->box_slot].h = (int)h;
        }
        if (db->valign == VA_MIDDLE)
            dy = (h - tc->need) / 2;
        else if (db->valign == VA_BOTTOM)
            dy = h - tc->need;
        if (dy > 0)
            shift_cell(s, tc, dy);
    }
    if (tbox >= 0) {
        LBox *b = &s->lo->boxes[tbox];
        b->top = y0;
        b->x = tx;
        b->w = W;
        b->h = (int)(ry - y0 + t.border);
        b->border = (unsigned char)t.border;
    }
    s->y = ry + t.border;

    free(rtop);
    free(rh);
    free(t.cells);
    return end;
}

int layout_run(Layout *lo, const Doc *doc, const Measurer *m, int width)
{
    State s;
    int a, d;
    long i, reach;

    lo->nfrags = 0;
    lo->nboxes = 0;
    lo->height = 0;
    lo->width = width;

    memset(&s, 0, sizeof(s));
    s.lo = lo;
    s.doc = doc;
    s.m = m;
    s.width = width;
    s.pending_gap = -1;
    s.box_left = LAYOUT_MARGIN;
    s.box_right = width - LAYOUT_MARGIN;
    if (s.box_right < s.box_left + 40)
        s.box_right = s.box_left + 40;
    m->metrics(m->ctx, 0, &a, &d);
    s.normal_height = a + d + 1;
    s.y = LAYOUT_MARGIN / 2;

    run_range(&s, 0, doc->nitems);
    finish_line(&s);
    s.y = floats_bottom(&s, 3);

    /* the keys for finding what is in view */
    reach = 0;
    for (i = 0; i < lo->nfrags; i++) {
        Frag *f = &lo->frags[i];
        if (f->top + f->height > reach)
            reach = f->top + f->height;
        f->reach = reach;
    }
    for (i = lo->nfrags - 1; i >= 0; i--) {
        Frag *f = &lo->frags[i];
        f->low = (i + 1 < lo->nfrags && lo->frags[i + 1].low < f->top) ? lo->frags[i + 1].low : f->top;
    }

    lo->height = (lo->nfrags > 0 && reach > s.y ? reach : s.y) + LAYOUT_MARGIN;   /* positioned ones may reach further */
    /* give back what the doubling didn't use; the next layout grows it again */
    if (lo->nfrags > 0 && lo->nfrags < lo->cap) {
        Frag *nf = realloc(lo->frags, (size_t)lo->nfrags * sizeof(Frag));
        if (nf) {
            lo->frags = nf;
            lo->cap = lo->nfrags;
        }
    }
    if (lo->nboxes > 0 && lo->nboxes < lo->boxcap) {
        LBox *nb = realloc(lo->boxes, (size_t)lo->nboxes * sizeof(LBox));
        if (nb) {
            lo->boxes = nb;
            lo->boxcap = lo->nboxes;
        }
    }
    return s.failed ? -1 : 0;
}

void layout_free(Layout *lo)
{
    free(lo->frags);
    free(lo->boxes);
    memset(lo, 0, sizeof(*lo));
}

long layout_first_visible(const Layout *lo, long y)
{
    long lo_i = 0, hi = lo->nfrags;
    while (lo_i < hi) {
        long mid = (lo_i + hi) / 2;
        if (lo->frags[mid].reach <= y)
            lo_i = mid + 1;
        else
            hi = mid;
    }
    return lo_i;
}

long layout_hit(const Layout *lo, int x, long y)
{
    long i = layout_first_visible(lo, y);
    for (; i < lo->nfrags && lo->frags[i].low <= y; i++) {
        const Frag *f = &lo->frags[i];
        if (y >= f->top && y < f->top + f->height && x >= f->x && x < f->x + f->w)
            return i;
    }
    return -1;
}
