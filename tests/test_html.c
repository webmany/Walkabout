/* Host tests for the HTML parser and layout engine. Run with: make test */

#include <stdio.h>
#include <string.h>

#include "html.h"
#include "layout.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)

/* Render the item list as a compact string: words joined by their spaces,
   | for breaks, / for blocks, * for bullets, [..] for boxes, = for rules. */
static const char *flat(const Doc *d)
{
    static char buf[4096];
    long i;
    int n = 0;
    buf[0] = '\0';
    for (i = 0; i < d->nitems && n < (int)sizeof(buf) - 64; i++) {
        const DocItem *it = &d->items[i];
        switch (it->type) {
        case IT_TEXT:
            n += snprintf(buf + n, sizeof(buf) - (size_t)n, "%s%s", it->space ? " " : "", doc_text(d, it));
            break;
        case IT_BOX:
            n += snprintf(buf + n, sizeof(buf) - (size_t)n, "%s[%s]", it->space ? " " : "", doc_text(d, it));
            break;
        case IT_IMAGE:
            n += snprintf(buf + n, sizeof(buf) - (size_t)n, "%s{%s%s%s}", it->space ? " " : "",
                          doc_text(d, it), it->len ? " " : "", doc_image_src(d, it->image));
            break;
        case IT_BREAK:  n += snprintf(buf + n, sizeof(buf) - (size_t)n, "|"); break;
        case IT_BLOCK:  n += snprintf(buf + n, sizeof(buf) - (size_t)n, "/"); break;
        case IT_HR:     n += snprintf(buf + n, sizeof(buf) - (size_t)n, "="); break;
        case IT_BULLET: n += snprintf(buf + n, sizeof(buf) - (size_t)n, "*%s ", doc_text(d, it)); break;
        }
    }
    return buf;
}

static const char *parse_flat(const char *html)
{
    static char out[4096];
    Doc *d = doc_from_html(html, (long)strlen(html));
    snprintf(out, sizeof(out), "%s", d ? flat(d) : "(null)");
    doc_free(d);
    return out;
}

static const DocItem *find_word(const Doc *d, const char *w)
{
    long i;
    for (i = 0; i < d->nitems; i++)
        if ((d->items[i].type == IT_TEXT || d->items[i].type == IT_BOX) && strcmp(doc_text(d, &d->items[i]), w) == 0)
            return &d->items[i];
    return NULL;
}

/* Fake font: 8 px per character, ascent 10, descent 3 (bigger for headings). */
static int fake_width(void *ctx, int slot, int style, const char *s, int len)
{
    (void)ctx; (void)style; (void)s;
    return len * ((slot % SZ_COUNT) == SZ_H1 ? 16 : 8);
}

static void fake_metrics(void *ctx, int slot, int *a, int *d)
{
    (void)ctx;
    *a = (slot % SZ_COUNT) == SZ_H1 ? 20 : 10;
    *d = 3;
}

static const Measurer fake = { fake_width, fake_metrics, NULL, NULL };

/* Fake decoder: image 0 is "loaded" at 100x50, the rest are not. */
static int fake_image(void *ctx, int image, int *w, int *h)
{
    (void)ctx;
    if (image != 0)
        return 0;
    *w = 100;
    *h = 50;
    return 1;
}

static const Measurer fake_img = { fake_width, fake_metrics, fake_image, NULL };

static void test_images(void)
{
    Layout lo;
    Doc *d;
    const char *h;

    memset(&lo, 0, sizeof(lo));

    /* attributes parsed; percentages ignored */
    h = "<img src=a.gif width=40 height=\"30\" border=0><img src=b.gif width=50% height=7>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d->nimages == 2);
    if (d->nimages == 2) {
        CHECK(d->images[0].width == 40 && d->images[0].height == 30 && d->images[0].border == 0);
        CHECK(d->images[1].width == 0 && d->images[1].height == 7 && d->images[1].border == -1);
    }
    doc_free(d);

    /* sized by attributes, not loaded: a 40x30 picture alone on its line */
    h = "<img src=a.gif width=40 height=30>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(layout_run(&lo, d, &fake, 300) == 0);
    CHECK(lo.nfrags == 1);
    if (lo.nfrags == 1) {
        CHECK(lo.frags[0].w == 40);
        CHECK(lo.frags[0].height == 31);
        CHECK(lo.frags[0].baseline == 30);
    }
    doc_free(d);

    /* unknown size: alt box ("Logo" = 32 px + frame), or a small box */
    h = "<img src=a.gif alt=Logo> <img src=b.gif>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    CHECK(lo.nfrags == 2);
    if (lo.nfrags == 2) {
        CHECK(lo.frags[0].w == 32 + 2 * BOX_PAD + 2);
        CHECK(lo.frags[1].w == IMAGE_PLACEHOLDER_W + 2 * BOX_PAD + 2);
    }
    doc_free(d);

    /* decoded size used when the HTML gives none; one side scales the other */
    h = "<img src=a.gif> <img src=b.gif width=10 height=10>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake_img, 300);
    CHECK(lo.nfrags == 2 && lo.frags[0].w == 100 && lo.frags[0].height == 51);
    doc_free(d);
    h = "<img src=a.gif width=50>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake_img, 300);
    CHECK(lo.nfrags == 1 && lo.frags[0].w == 50 && lo.frags[0].height == 26);
    doc_free(d);

    /* a linked image gets a 2 px border unless border= says otherwise;
       text beside it shares its baseline */
    h = "<a href=x><img src=b.gif width=40 height=30></a> hi <a href=y><img src=c.gif width=8 height=8 border=0></a>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    CHECK(lo.nfrags == 3);
    if (lo.nfrags == 3) {
        CHECK(lo.frags[0].w == 44);
        CHECK(lo.frags[0].baseline == 34);
        CHECK(lo.frags[1].baseline == 34);
        CHECK(lo.frags[0].height == 34 + 3 + 1);
        CHECK(lo.frags[2].w == 8);
        CHECK(layout_hit(&lo, lo.frags[0].x + 5, lo.frags[0].top + 5) == 0);
    }
    doc_free(d);

    layout_free(&lo);
}

static void test_parser(void)
{
    Doc *d;
    const DocItem *it;

    /* whitespace collapsing and inline tags */
    CHECK_STR(parse_flat("  Hello   <b>big</b>\n world  "), "Hello big world");
    CHECK_STR(parse_flat("foo<b>bar</b> baz"), "foobar baz");
    CHECK_STR(parse_flat("a<br>b<br/>c"), "a|b|c");
    CHECK_STR(parse_flat("<p>One</p><p>Two</p>"), "One/Two/");
    CHECK_STR(parse_flat("<h1>Title</h1>Body"), "Title/Body");

    /* entities */
    CHECK_STR(parse_flat("Fish &amp; chips &lt;3 &#65;&#x42; caf&eacute;"), "Fish & chips <3 AB caf\xe9");
    CHECK_STR(parse_flat("a&nbsp;b"), "a\xa0" "b");
    CHECK_STR(parse_flat("&ldquo;q&rdquo; &unknown; &#8212;"), "\"q\" &unknown; -");
    CHECK_STR(parse_flat("AT&T"), "AT&T");

    /* skipped and raw content */
    CHECK_STR(parse_flat("a<script>if (x < 3) document.write('<b>');</script>b"), "ab");
    CHECK_STR(parse_flat("a<style>p { x: y }</style> b"), "a b");
    CHECK_STR(parse_flat("a<!-- <b>hidden</b> -->b"), "ab");
    CHECK_STR(parse_flat("x <!DOCTYPE html> y"), "x y");
    CHECK_STR(parse_flat("1 < 2"), "1 < 2");

    /* lists, rules, pre, boxes */
    CHECK_STR(parse_flat("<ul><li>a<li>b</ul>"), "* a/* b/");
    CHECK_STR(parse_flat("<ol start=3><li>x<li>y</ol>"), "*3. x/*4. y/");
    CHECK_STR(parse_flat("a<hr>b"), "a/=/b");
    CHECK_STR(parse_flat("<pre>\n  x\ty\n z</pre>"), "  x     y| z/");   /* no gap at the top */
    CHECK_STR(parse_flat("<img src=a.gif alt=\"Logo\"> <img src=s.gif alt=\"\"> <img src=b.gif>"),
              "{Logo a.gif} {s.gif} {b.gif}");
    CHECK_STR(parse_flat("<img alt=\"No source\"> <img> x"), "[No source] [Image] x");
    CHECK_STR(parse_flat("<input type=hidden name=q><input type=submit value=Go>"), "[Go]");
    CHECK_STR(parse_flat("<input name=q size=5>"), "[     ]");

    /* title, styles, links */
    {
        const char *h = "<html><head><title> My\n  Page </title></head>"
                        "<body bgcolor=\"#C0C0C0\" link=blue>"
                        "<a href=\"/x?a=1&amp;b=2\">click <i>me</i></a> plain"
                        "<font color=red>red</font><h1>Big</h1><tt>mono</tt></body>";
        d = doc_from_html(h, (long)strlen(h));
    }
    CHECK(d != NULL);
    if (!d)
        return;
    CHECK_STR(d->title, "My Page");
    CHECK(d->bgcolor == 0xC0C0C0);
    CHECK(d->link_color == 0x0000FF);
    CHECK(d->nlinks == 1);
    CHECK_STR(doc_link(d, 0), "/x?a=1&b=2");
    it = find_word(d, "click");
    CHECK(it && it->link == 0);
    it = find_word(d, "me");
    CHECK(it && it->link == 0 && (it->style & ST_ITALIC));
    it = find_word(d, "plain");
    CHECK(it && it->link == -1 && it->style == 0);
    it = find_word(d, "red");
    CHECK(it && it->color == 0xFF0000);
    it = find_word(d, "Big");
    CHECK(it && it->size == SZ_H1 && (it->style & ST_BOLD));
    it = find_word(d, "mono");
    CHECK(it && (it->style & ST_FIXED) && it->size == SZ_NORMAL);
    doc_free(d);

    /* colour parsing */
    CHECK(html_parse_color("#ff8800") == 0xFF8800);
    CHECK(html_parse_color("FF8800") == 0xFF8800);
    CHECK(html_parse_color("#f80") == 0xFF8800);
    CHECK(html_parse_color("Navy") == 0x000080);
    CHECK(html_parse_color("nonsense") == COLOR_DEFAULT);

    /* plain text */
    d = doc_from_text("<b>not bold</b>\nline 2\r\n", 23);
    CHECK(d && strcmp(flat(d), "<b>not bold</b>|line 2|") == 0);
    if (d) {
        it = find_word(d, "<b>not bold</b>");
        CHECK(it && (it->style & ST_FIXED));
    }
    doc_free(d);
}

static void test_layout(void)
{
    Layout lo;
    Doc *d;
    const char *h;
    long i;

    memset(&lo, 0, sizeof(lo));

    /* "aaa bbb ccc" at 8 px per char in a 100 px wide page: usable width
       100 - 16 = 84 px, so "aaa bbb" (56 px) fits and "ccc" wraps. */
    h = "aaa bbb ccc";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(layout_run(&lo, d, &fake, 100) == 0);
    CHECK(lo.nfrags == 3);
    if (lo.nfrags == 3) {
        CHECK(lo.frags[0].x == LAYOUT_MARGIN);
        CHECK(lo.frags[1].x == LAYOUT_MARGIN + 32);         /* 24 + space 8 */
        CHECK(lo.frags[1].top == lo.frags[0].top);
        CHECK(lo.frags[2].x == LAYOUT_MARGIN);
        CHECK(lo.frags[2].top == lo.frags[0].top + 14);     /* 10 + 3 + 1 */
        CHECK(layout_hit(&lo, LAYOUT_MARGIN + 34, lo.frags[1].top + 2) == 1);
        CHECK(layout_hit(&lo, 99, lo.frags[1].top + 2) == -1);
        CHECK(layout_first_visible(&lo, lo.frags[2].top) == 2);
    }
    doc_free(d);

    /* words joined without a space wrap together */
    h = "aaaaaaa bb<b>cc</b>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 100);
    CHECK(lo.nfrags == 3);
    if (lo.nfrags == 3) {
        CHECK(lo.frags[1].top == lo.frags[2].top);          /* bb and cc on one line */
        CHECK(lo.frags[1].top > lo.frags[0].top);           /* ...the next one */
        CHECK(lo.frags[2].x == lo.frags[1].x + 16);
    }
    doc_free(d);

    /* centring */
    h = "<center>ab</center>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 116);                         /* usable 100, word 16 */
    CHECK(lo.nfrags == 1 && lo.frags[0].x == LAYOUT_MARGIN + 42);
    doc_free(d);

    /* paragraph gap, heading line height, bullets hang left of the indent */
    h = "<p>one</p><p>two</p><h1>Big</h1><ul><li>item</ul>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    CHECK(lo.nfrags == 5);
    if (lo.nfrags == 5) {
        CHECK(lo.frags[1].top == lo.frags[0].top + 14 + 14);  /* line + full-line gap */
        CHECK(lo.frags[2].height == 24);                       /* 20 + 3 + 1 */
        CHECK(lo.frags[3].x < LAYOUT_MARGIN + LAYOUT_INDENT);  /* bullet */
        CHECK(lo.frags[4].x == LAYOUT_MARGIN + LAYOUT_INDENT); /* item text */
        CHECK(lo.frags[3].top == lo.frags[4].top);
    }
    for (i = 1; i < lo.nfrags; i++)
        CHECK(lo.frags[i].top >= lo.frags[i - 1].top);         /* sorted for searching */
    CHECK(lo.height > lo.frags[lo.nfrags - 1].top);
    doc_free(d);

    /* two <br> make an empty line */
    h = "a<br><br>b";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    CHECK(lo.nfrags == 2 && lo.frags[1].top == lo.frags[0].top + 28);
    doc_free(d);

    layout_free(&lo);
}

static void test_find(void)
{
    const char *src = "<h1>Walkabout Help</h1><p>The <b>quick</b> brown fox. The QUICK one.</p>"
                      "<p>Bo<i>ld</i> move</p><ul><li>caf\xe9 CAF\xc9</ul>";
    Doc *d = doc_from_html(src, (long)strlen(src));
    DocMatch m, m2;
    CHECK(d != NULL);
    if (!d)
        return;
    CHECK(doc_find(d, "quick brown", 0, 0, &m));
    CHECK_STR(doc_text(d, &d->items[m.first]), "quick");
    CHECK_STR(doc_text(d, &d->items[m.last]), "brown");
    /* next match, case-insensitive */
    CHECK(doc_find(d, "quick", 0, m.pos + 1, &m2) && m2.pos > m.pos);
    CHECK_STR(doc_text(d, &d->items[m2.first]), "QUICK");
    CHECK(!doc_find(d, "quick", 0, m2.pos + 1, &m2));
    /* case-sensitive */
    CHECK(doc_find(d, "QUICK", 1, 0, &m) && strcmp(doc_text(d, &d->items[m.first]), "QUICK") == 0);
    /* across a heading/paragraph break and extra spaces in the needle */
    CHECK(doc_find(d, "  help   the ", 0, 0, &m));
    CHECK_STR(doc_text(d, &d->items[m.first]), "Help");
    /* a word split by a tag has no space inside */
    CHECK(doc_find(d, "bold move", 0, 0, &m));
    CHECK(!doc_find(d, "bo ld", 0, 0, &m));
    /* Latin-1 letters fold too */
    CHECK(doc_find(d, "caf\xc9", 0, 0, &m) && doc_find(d, "caf\xe9", 0, m.pos + 1, &m2));
    CHECK(!doc_find(d, "", 0, 0, &m) && !doc_find(d, "zebra", 0, 0, &m));
    /* starting from an item */
    CHECK(doc_find(d, "the", 0, doc_find_pos(d, m.first), &m2) == 0);
    doc_free(d);
}

int main(void)
{
    test_find();
    test_images();
    test_parser();
    test_layout();
    printf("html/layout: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
