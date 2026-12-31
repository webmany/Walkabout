#include <stdlib.h>
#include <string.h>

#include <proto/graphics.h>

#include "view.h"
#include "text.h"

#define MARGIN 6

void view_init(View *v)
{
    memset(v, 0, sizeof(*v));
}

void view_free(View *v)
{
    free(v->text);
    free(v->lines);
    view_init(v);
}

int view_set_text(View *v, const char *text, long len)
{
    char *copy = malloc((size_t)len + 1);
    if (!copy)
        return -1;
    memcpy(copy, text, (size_t)len);
    free(v->text);
    v->text = copy;
    v->text_len = text_normalize(copy, len);
    v->nlines = 0;
    v->top = 0;
    v->wrap_width = 0;
    return 0;
}

static int add_line(View *v, long start, long len)
{
    if (v->nlines == v->cap) {
        long ncap = v->cap ? v->cap * 2 : 1024;
        ViewLine *nl = realloc(v->lines, (size_t)ncap * sizeof(ViewLine));
        if (!nl)
            return -1;
        v->lines = nl;
        v->cap = ncap;
    }
    v->lines[v->nlines].start = start;
    v->lines[v->nlines].len = len;
    v->nlines++;
    return 0;
}

void view_layout(View *v, struct RastPort *rp, int width)
{
    long p = 0, end = v->text_len;
    int i;

    width -= 2 * MARGIN;
    if (width < 16)
        width = 16;
    if (v->wrap_width == width && v->nlines)
        return;

    for (i = 0; i < 256; i++) {
        char c = (char)i;
        v->widths[i] = TextLength(rp, (STRPTR)&c, 1);
    }
    v->line_height = rp->TxHeight + 1;
    v->baseline = rp->TxBaseline;

    v->nlines = 0;
    v->wrap_width = width;
    if (!v->text)
        return;

    while (p < end) {
        long start = p, last_space = -1, len;
        int w = 0;

        while (p < end && v->text[p] != '\n') {
            int cw = v->widths[(UBYTE)v->text[p]];
            if (w + cw > width && p > start)
                break;
            if (v->text[p] == ' ')
                last_space = p;
            w += cw;
            p++;
        }

        if (p < end && v->text[p] != '\n' && last_space > start) {
            /* Broke mid-line: wrap at the last space. */
            len = last_space - start;
            p = last_space + 1;
        } else {
            len = p - start;
            if (p < end && v->text[p] == '\n')
                p++;
        }
        if (add_line(v, start, len) != 0)
            break;
    }
}

long view_visible(const View *v, int height)
{
    long n;
    if (!v->line_height)
        return 1;
    n = (height - 2 * MARGIN / 2) / v->line_height;
    return n > 0 ? n : 1;
}

BOOL view_scroll_to(View *v, long top, int height)
{
    long max = v->nlines - view_visible(v, height);
    if (max < 0)
        max = 0;
    if (top > max)
        top = max;
    if (top < 0)
        top = 0;
    if (top == v->top)
        return FALSE;
    v->top = top;
    return TRUE;
}

void view_draw(View *v, struct RastPort *rp, const struct IBox *box, UWORD textpen, UWORD bgpen)
{
    long i, vis;
    int y;

    SetAPen(rp, bgpen);
    RectFill(rp, box->Left, box->Top, box->Left + box->Width - 1, box->Top + box->Height - 1);
    if (!v->nlines)
        return;

    SetAPen(rp, textpen);
    SetBPen(rp, bgpen);
    SetDrMd(rp, JAM2);

    vis = view_visible(v, box->Height);
    y = box->Top + MARGIN / 2 + v->baseline;
    for (i = v->top; i < v->nlines && i < v->top + vis; i++) {
        long len = v->lines[i].len;
        if (len > 0) {
            Move(rp, box->Left + MARGIN, y);
            Text(rp, (STRPTR)(v->text + v->lines[i].start), (UWORD)(len > 32767 ? 32767 : len));
        }
        y += v->line_height;
    }
}
