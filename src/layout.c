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
    *w = W;
    *h = H;
    return 1;
}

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
} State;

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
    s->left = LAYOUT_MARGIN + it->indent * LAYOUT_INDENT;
    s->right = s->width - LAYOUT_MARGIN;
    if (s->left > s->right - 40)
        s->left = s->right - 40 > LAYOUT_MARGIN ? s->right - 40 : LAYOUT_MARGIN;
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
}

static int item_width(State *s, const DocItem *it)
{
    int w;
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
static long place_group(State *s, long i)
{
    const Doc *doc = s->doc;
    const DocItem *first = &doc->items[i];
    long j = i, k;
    int gw = 0, sw = 0;

    do {
        gw += item_width(s, &doc->items[j]);
        j++;
    } while (j < doc->nitems &&
             (doc->items[j].type == IT_TEXT || doc->items[j].type == IT_BOX ||
              doc->items[j].type == IT_IMAGE) &&
             doc->items[j].space == 0);

    if (s->line_open && s->line_words && first->space)
        sw = s->m->text_width(s->m->ctx, layout_font_slot(first), first->style, " ", 1);

    if (s->line_open && s->line_words && s->x + sw + gw > s->right) {
        finish_line(s);
        sw = 0;
    }
    start_line(s, first);
    s->x += sw;

    for (k = i; k < j; k++) {
        const DocItem *it = &doc->items[k];
        int w = item_width(s, it);
        if (add_frag(s, k, s->x, w) != 0)
            return doc->nitems;
        if (it->type == IT_IMAGE) {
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

int layout_run(Layout *lo, const Doc *doc, const Measurer *m, int width)
{
    State s;
    long i;
    int a, d;

    lo->nfrags = 0;
    lo->height = 0;
    lo->width = width;

    memset(&s, 0, sizeof(s));
    s.lo = lo;
    s.doc = doc;
    s.m = m;
    s.width = width;
    s.pending_gap = -1;
    m->metrics(m->ctx, 0, &a, &d);
    s.normal_height = a + d + 1;
    s.y = LAYOUT_MARGIN / 2;

    for (i = 0; i < doc->nitems && !s.failed; ) {
        const DocItem *it = &doc->items[i];

        switch (it->type) {
        case IT_TEXT:
        case IT_BOX:
        case IT_IMAGE:
            i = place_group(&s, i);
            continue;

        case IT_BREAK:
            if (s.line_open) {
                finish_line(&s);
            } else {
                int fa, fd;
                start_line(&s, it);       /* applies any pending gap */
                s.line_open = 0;
                m->metrics(m->ctx, layout_font_slot(it), &fa, &fd);
                s.y += fa + fd + 1;
                s.placed_any = 1;
            }
            break;

        case IT_BLOCK:
            finish_line(&s);
            if (it->space > s.pending_gap)
                s.pending_gap = it->space;
            break;

        case IT_HR:
            finish_line(&s);
            start_line(&s, it);
            add_frag(&s, i, s.left, s.right - s.left);
            s.asc = 4;
            s.desc = 3;
            finish_line(&s);
            break;

        case IT_BULLET: {
            int w, bx;
            finish_line(&s);
            start_line(&s, it);
            if (it->len) {
                w = item_width(&s, it);
                use_font(&s, layout_font_slot(it));
            } else {
                int fa, fd;
                m->metrics(m->ctx, layout_font_slot(it), &fa, &fd);
                w = fa / 2 + 2;            /* a small disc */
                use_font(&s, layout_font_slot(it));
            }
            bx = s.left - w - 6;
            if (bx < 2)
                bx = 2;
            add_frag(&s, i, bx, w);     /* hangs in the margin left of the text */
            break;
        }
        }
        i++;
    }
    finish_line(&s);

    lo->height = s.y + LAYOUT_MARGIN;
    return s.failed ? -1 : 0;
}

void layout_free(Layout *lo)
{
    free(lo->frags);
    memset(lo, 0, sizeof(*lo));
}

long layout_first_visible(const Layout *lo, long y)
{
    long lo_i = 0, hi = lo->nfrags;
    while (lo_i < hi) {
        long mid = (lo_i + hi) / 2;
        if (lo->frags[mid].top + lo->frags[mid].height <= y)
            lo_i = mid + 1;
        else
            hi = mid;
    }
    return lo_i;
}

long layout_hit(const Layout *lo, int x, long y)
{
    long i = layout_first_visible(lo, y);
    for (; i < lo->nfrags && lo->frags[i].top <= y; i++) {
        const Frag *f = &lo->frags[i];
        if (y >= f->top && y < f->top + f->height && x >= f->x && x < f->x + f->w)
            return i;
    }
    return -1;
}
