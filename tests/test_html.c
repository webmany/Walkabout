/* Host tests for the HTML parser and layout engine. Run with: make test */

#include <stdio.h>
#include <string.h>

#include "html.h"
#include "text.h"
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
        case IT_TABLE:     n += snprintf(buf + n, sizeof(buf) - (size_t)n, "<T>"); break;
        case IT_ROW:       n += snprintf(buf + n, sizeof(buf) - (size_t)n, "<R>"); break;
        case IT_CELL:      n += snprintf(buf + n, sizeof(buf) - (size_t)n, "<C>"); break;
        case IT_CELL_END:  n += snprintf(buf + n, sizeof(buf) - (size_t)n, "</C>"); break;
        case IT_ROW_END:   n += snprintf(buf + n, sizeof(buf) - (size_t)n, "</R>"); break;
        case IT_TABLE_END: n += snprintf(buf + n, sizeof(buf) - (size_t)n, "</T>"); break;
        case IT_CONTROL:   /* (type letter, then a button's label) */
            n += snprintf(buf + n, sizeof(buf) - (size_t)n, "%s(%c%s)", it->space ? " " : "",
                          "tpHcrSRbAs"[d->controls[it->image].type], doc_text(d, it));
            break;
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
    CHECK_STR(parse_flat("&ldquo;q&rdquo; &unknown; &#8212;"), "\"q\" &unknown; --");
    CHECK_STR(parse_flat("&hellip; &euro;9 &rarr; &Scaron;koda &alpha;&#x3b2;"), "... EUR9 -> Skoda av");
    {
        const char *h = "<title>Caf&eacute; &mdash; &trade;</title>x";
        Doc *t = doc_from_html(h, (long)strlen(h));
        CHECK(t != NULL);
        if (t)
            CHECK_STR(t->title, "Caf\xe9 -- (TM)");
        doc_free(t);
        /* the server's character set, then <meta charset> */
        doc_set_charset(text_charset("koi8-r"));
        t = doc_from_html("<p>\xed\xcf\xd3\xcb\xd7\xc1", 9);
        doc_set_charset(TEXT_AUTO);
        CHECK(t != NULL);
        if (t)
            CHECK_STR(flat(t), "Moskva");
        doc_free(t);
        CHECK_STR(parse_flat("<meta charset=windows-1251><p>\xcc\xee\xf1\xea\xe2\xe0"), "Moskva");
    }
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
    CHECK_STR(parse_flat("<input type=hidden name=q><input type=submit value=Go>"), "(SGo)");
    CHECK_STR(parse_flat("<input name=q size=5>"), "(t)");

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

static long frag_of(const Layout *lo, const Doc *d, const char *w)
{
    long i;
    for (i = 0; i < lo->nfrags; i++) {
        const DocItem *it = &d->items[lo->frags[i].item];
        if (it->type == IT_TEXT && strcmp(doc_text(d, it), w) == 0)
            return i;
    }
    return -1;
}

/* the frag showing picture number 'image' */
static long image_frag(const Layout *lo, const Doc *d, int image)
{
    long i;
    for (i = 0; i < lo->nfrags; i++)
        if (d->items[lo->frags[i].item].type == IT_IMAGE && d->items[lo->frags[i].item].image == image)
            return i;
    return -1;
}

/* CSS margins, padding, width and margin:auto move a block's text. */
static long first_x(const char *html, const char *css)
{
    Layout lo;
    Doc *d = doc_from_html_css(html, (long)strlen(html), css, (long)strlen(css), 300);
    long x = -1;
    memset(&lo, 0, sizeof lo);
    if (d && layout_run(&lo, d, &fake, 300) == 0 && lo.nfrags > 0)
        x = lo.frags[0].x;
    layout_free(&lo);
    doc_free(d);
    return x;
}

static void test_box_model(void)
{
    long plain = first_x("<div>a</div>", "");
    CHECK(plain >= 0);
    CHECK(first_x("<div class=m>a</div>", ".m{margin-left:20px}") == plain + 20);
    CHECK(first_x("<div class=m>a</div>", ".m{padding:0 0 0 1em}") == plain + 9);
    CHECK(first_x("<div class=m>a</div>", ".m{margin:5px 10px 5px 15px;padding:3px}") == plain + 18);
    /* a 100px column centred with margin: 0 auto */
    {
        long c = first_x("<div class=m>a</div>", ".m{width:100px;margin:0 auto}");
        CHECK(c > plain + 50 && c < plain + 150);
    }
    CHECK(first_x("<div class=m>a</div>", ".m{margin-left:-50px}") == plain);       /* no negatives */
    CHECK(first_x("<div class=m>a</div>", ".m{margin-left:99999px}") == plain);     /* no room: dropped */
    CHECK(first_x("<body class=m>a</body>", ".m{margin:40px}") == plain);           /* body keeps its own */
}

/* Page background pictures: body background=, and CSS on body. */
static const char *bg_src(const char *html, const char *css)
{
    static char out[128];
    Doc *d = doc_from_html_css(html, (long)strlen(html), css, (long)strlen(css), 300);
    out[0] = '\0';
    if (d && d->bg_image >= 0 && d->bg_image < d->nimages)
        snprintf(out, sizeof out, "%s", d->pool + d->images[d->bg_image].src);
    doc_free(d);
    return out;
}

static void test_bg_image(void)
{
    CHECK(strcmp(bg_src("<body background=t.gif>x", ""), "t.gif") == 0);
    CHECK(strcmp(bg_src("<body>x", "body{background:#fff url('a b.png') repeat}"), "a b.png") == 0);
    CHECK(strcmp(bg_src("<body style=\"background-image:url(c.gif)\">x", ""), "c.gif") == 0);
    CHECK(strcmp(bg_src("<body background=t.gif>x", "body{background-image:none}"), "") == 0);
    CHECK(strcmp(bg_src("<body>x", "body{background:url(data:image/png;base64,AAAA)}"), "") == 0);
    CHECK(strcmp(bg_src("<p>x", ""), "") == 0);
}

/* position: absolute / fixed, and the hiding of off-page text. */
static int frag_at(const char *html, const char *css, const char *word, long *x, long *y)
{
    Layout lo;
    Doc *d = doc_from_html_css(html, (long)strlen(html), css, (long)strlen(css), 300);
    int found = 0;
    long i;
    memset(&lo, 0, sizeof lo);
    if (d && layout_run(&lo, d, &fake, 300) == 0)
        for (i = 0; i < lo.nfrags && !found; i++) {
            const DocItem *it = &d->items[lo.frags[i].item];
            if (it->type == IT_TEXT && it->len == (long)strlen(word) && !memcmp(doc_text(d, it), word, it->len)) {
                *x = lo.frags[i].x;
                *y = lo.frags[i].top;
                found = 1;
            }
        }
    layout_free(&lo);
    doc_free(d);
    return found;
}

static void test_positioned(void)
{
    long x = 0, y = 0, x2 = 0, y2 = 0;
    const char *page = "<p>one</p><p>two</p><p>three</p><div class=a>badge</div><p>four</p>";
    CHECK(frag_at(page, ".a{position:absolute;top:2px;left:200px}", "badge", &x, &y));
    CHECK(x == 200 && y == 2);
    /* out of the flow: "four" is where it is without the badge */
    CHECK(frag_at(page, ".a{position:absolute;top:2px;left:200px}", "four", &x, &y));
    CHECK(frag_at("<p>one</p><p>two</p><p>three</p><p>four</p>", "", "four", &x2, &y2));
    CHECK(y == y2);
    /* right: from the right edge */
    CHECK(frag_at(page, ".a{position:fixed;top:0;right:0}", "badge", &x, &y));
    CHECK(x > 200 && y == 0);
    /* no offsets: where it would have been */
    CHECK(frag_at(page, ".a{position:absolute}", "badge", &x, &y));
    CHECK(frag_at(page, "", "badge", &x2, &y2));
    CHECK(y == y2);
    /* skip links and text for screen readers are not shown */
    CHECK(!frag_at(page, ".a{position:absolute;left:-9999px}", "badge", &x, &y));
    CHECK(!frag_at(page, ".a{position:absolute;width:1px;height:1px;overflow:hidden}", "badge", &x, &y));
    CHECK(!frag_at(page, ".a{position:absolute;clip:rect(0 0 0 0)}", "badge", &x, &y));
    /* inside a positioned parent: offsets ignored (left where it is) */
    CHECK(frag_at("<p>one</p><div class=r><div class=a>badge</div></div>", ".r{position:relative}.a{position:absolute;top:0;left:200px}", "badge", &x, &y));
    CHECK(y > 0 && x < 200);
}

/* display: grid with grid-template-columns: items in rows of N. */
static void test_grid(void)
{
    const char *g = "<div class=g><div>aa</div><div>bb</div><div>cc</div><div>dd</div></div>";
    long ax, ay, bx, by, cx, cy;
    CHECK(frag_at(g, ".g{display:grid;grid-template-columns:1fr 1fr 1fr}", "aa", &ax, &ay));
    CHECK(frag_at(g, ".g{display:grid;grid-template-columns:1fr 1fr 1fr}", "bb", &bx, &by));
    CHECK(frag_at(g, ".g{display:grid;grid-template-columns:1fr 1fr 1fr}", "dd", &cx, &cy));
    CHECK(by == ay && bx > ax + 50);          /* side by side */
    CHECK(cy > ay && cx == ax);               /* the fourth starts the next row */
    CHECK(frag_at(g, ".g{display:grid;grid-template-columns:repeat(2, minmax(0, 1fr))}", "cc", &cx, &cy));
    CHECK(cy > ay && cx == ax);               /* two columns: the third starts row 2 */
    CHECK(frag_at(g, ".g{display:grid}", "aa", &ax, &ay));
    CHECK(frag_at(g, ".g{display:grid}", "bb", &bx, &by));
    CHECK(by > ay && bx == ax);               /* no columns given: one column */
    CHECK(frag_at(g, ".g{display:grid;grid-template-columns:1fr 1fr 1fr}", "aa", &ax, &ay));
    CHECK(frag_at(g, ".g{display:grid;grid-template-columns:[a] 100px [b] auto}", "cc", &cx, &cy));
    CHECK(cy > ay && cx == ax);               /* line names are not columns */
}

/* Alignments nested deeper than the parser keeps (once read past its array). */
static void test_deep_align(void)
{
    char buf[1200];
    int i, n = 0;
    Doc *d;
    long k;
    for (i = 0; i < 20; i++)
        n += sprintf(buf + n, "<div align=%s>", i % 2 ? "right" : "center");
    n += sprintf(buf + n, "deep");
    for (i = 0; i < 20; i++)
        n += sprintf(buf + n, "</div>");
    n += sprintf(buf + n, "after");
    d = doc_from_html(buf, n);
    CHECK(d != NULL);
    for (k = 0; d && k < d->nitems; k++)
        if (d->items[k].type == IT_TEXT && d->items[k].len == 5 && !memcmp(doc_text(d, &d->items[k]), "after", 5))
            CHECK(d->items[k].align == AL_LEFT);      /* all popped again */
    doc_free(d);
}

static void test_floats(void)
{
    Layout lo = { 0 };
    const char *h;
    Doc *d;
    long f, g, i;
    int wide;

    /* align=right picture: at the right edge, text wraps beside it, then
       goes full width below it */
    h = "<img src=a.gif width=100 height=50 align=right>aa bb cc dd ee ff gg hh ii jj kk ll mm nn oo pp "
        "qq rr ss tt uu vv ww xx yy zz ab ac ad ae af ag ah ai aj ak al am an ao ap";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->images[0].floated == AL_RIGHT + 1);
    layout_run(&lo, d, &fake, 300);
    f = image_frag(&lo, d, 0);
    g = frag_of(&lo, d, "aa");
    CHECK(f >= 0 && lo.frags[f].x == 300 - LAYOUT_MARGIN - 100 && lo.frags[f].top == LAYOUT_MARGIN / 2);
    CHECK(g >= 0 && lo.frags[g].x == LAYOUT_MARGIN && lo.frags[g].top == lo.frags[f].top);
    wide = 0;
    for (i = 0; i < lo.nfrags; i++) {
        const Frag *fr = &lo.frags[i];
        if (i == f)
            continue;
        if (fr->top < lo.frags[f].top + 50)
            CHECK(fr->x + fr->w <= lo.frags[f].x - 8);     /* beside: never under it */
        else if (fr->x + fr->w > lo.frags[f].x)
            wide = 1;                                       /* below: full width */
    }
    CHECK(wide);
    doc_free(d);

    /* align=left: text starts after it */
    h = "<img src=a.gif width=60 height=40 align=left>hello";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    g = frag_of(&lo, d, "hello");
    CHECK(g >= 0 && lo.frags[g].x == LAYOUT_MARGIN + 60 + 8);
    CHECK(lo.height >= LAYOUT_MARGIN / 2 + 40);            /* the page is as tall as the float */
    doc_free(d);

    /* <br clear=all> goes below it */
    h = "<img src=a.gif width=60 height=40 align=left>one<br clear=all>two";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    g = frag_of(&lo, d, "two");
    CHECK(g >= 0 && lo.frags[g].x == LAYOUT_MARGIN && lo.frags[g].top >= LAYOUT_MARGIN / 2 + 40);
    doc_free(d);

    /* met mid-line: placed below that line */
    h = "aaa <img src=a.gif width=50 height=20 align=right> bbb";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = image_frag(&lo, d, 0);
    g = frag_of(&lo, d, "bbb");
    CHECK(f >= 0 && g >= 0 && lo.frags[g].top == LAYOUT_MARGIN / 2 && lo.frags[f].top == LAYOUT_MARGIN / 2 + 14);
    doc_free(d);

    /* CSS float on a picture and on a block with a width */
    h = "<img src=a.gif width=50 height=50 style=\"float:right\">t";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = image_frag(&lo, d, 0);
    CHECK(f >= 0 && lo.frags[f].x == 300 - LAYOUT_MARGIN - 50);
    doc_free(d);
    h = "<style>.box{float:right;width:100px}</style><div class=box>boxed words</div><p>text";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = frag_of(&lo, d, "boxed");
    g = frag_of(&lo, d, "text");
    CHECK(f >= 0 && lo.frags[f].x >= 300 - LAYOUT_MARGIN - 100);
    CHECK(g >= 0 && lo.frags[g].x == LAYOUT_MARGIN && lo.frags[g].top < lo.frags[f].top + 30);   /* beside it, after <p>'s gap */
    doc_free(d);
    /* clear: both on a block */
    h = "<div style=\"float:left;width:80px\">a<br>b<br>c</div>x<p style=\"clear:both\">y";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = frag_of(&lo, d, "c");
    g = frag_of(&lo, d, "y");
    CHECK(f >= 0 && g >= 0 && lo.frags[g].top >= lo.frags[f].top + lo.frags[f].height && lo.frags[g].x == LAYOUT_MARGIN);
    g = frag_of(&lo, d, "x");
    CHECK(g >= 0 && lo.frags[g].x >= LAYOUT_MARGIN + 8 + 8 && lo.frags[g].top == LAYOUT_MARGIN / 2);
    doc_free(d);

    /* Wikipedia's pictures: a figure floated by an attribute selector */
    h = "<style>figure[typeof~='mw:File/Thumb']{float:right}</style>"
        "<figure typeof=\"mw:File/Thumb\"><img src=a.gif width=100 height=50><figcaption>cap</figcaption></figure>"
        "<p>text";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = image_frag(&lo, d, 0);
    g = frag_of(&lo, d, "text");
    CHECK(f >= 0 && g >= 0 && lo.frags[f].x >= 300 - LAYOUT_MARGIN - 100 && lo.frags[g].x == LAYOUT_MARGIN &&
          lo.frags[g].top < lo.frags[f].top + 50);
    doc_free(d);

    /* flexbox: a row's items side by side; a column stays stacked */
    CHECK_STR(parse_flat("<style>.bar{display:flex}</style><div class=bar><a href=a>One</a> <span>Two</span>"
                         " loose <div>Three</div></div>after"),
              "<T><R><C>One</C><C>Two</C><C>loose</C><C>Three</C></R></T>/after");
    h = "<style>.bar{display:flex}</style><div class=bar><div>Left</div><div>Right</div></div>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = frag_of(&lo, d, "Left");
    g = frag_of(&lo, d, "Right");
    CHECK(f >= 0 && g >= 0 && lo.frags[g].top == lo.frags[f].top && lo.frags[g].x > lo.frags[f].x + 32);
    doc_free(d);
    CHECK_STR(parse_flat("<style>.c{display:flex;flex-direction:column}</style><div class=c><div>A</div><div>B</div></div>"),
              "A/B/");
    CHECK_STR(parse_flat("<style>ul{display:flex} .bg{background:#eee;display:flex}</style>"
                         "<div class=bg><p>x</p></div><ul><li>a<li>b</ul>z"),
              "/<T><R><C>x</C></R></T>/<T><R><C>* a</C><C>* b</C></R></T>/z");

    /* list-style: none drops the bullets, for the list and what's inside */
    CHECK_STR(parse_flat("<style>.n{list-style:none}</style><ul class=n><li>a<li>b<ul><li>c</ul></ul><ul><li>d</ul>"),
              "a/b/c/* d/");
    CHECK_STR(parse_flat("<ul style=\"list-style-type:none\"><li>a<li style=\"list-style:disc\">b</ul>"),
              "a/* b/");

    /* an inline frame: a framed link to its page; fallback text skipped */
    CHECK_STR(parse_flat("a <iframe src=\"https://www.youtube.com/embed/xyz\" title=\"Boing demo\">no frames</iframe> b"
                         " <iframe src=\"map.html\"></iframe> <iframe src=about:blank></iframe>c"),
              "a [Inline frame: Boing demo] b [Inline frame: map.html] c");
    h = "<iframe src=\"http://example.com/x\"></iframe>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->nitems >= 1 && d->items[0].type == IT_BOX && d->items[0].link >= 0);
    doc_free(d);

    /* <table align=right>: text beside it */
    h = "<table align=right><tr><td>cell</td></tr></table>beside";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 300);
    f = frag_of(&lo, d, "cell");
    g = frag_of(&lo, d, "beside");
    CHECK(f >= 0 && g >= 0 && lo.frags[f].x > 200 && lo.frags[g].x == LAYOUT_MARGIN &&
          lo.frags[g].top < lo.frags[f].top + lo.frags[f].height);
    doc_free(d);
    layout_free(&lo);
}

static void test_forms(void)
{
    const char *h;
    Doc *d;
    const DocControl *c;

    CHECK_STR(parse_flat("Name: <input name=n> <input type=password name=pw>"
                         "<input type=checkbox name=c checked> <input type=radio name=r value=1>"
                         "<input type=submit> <input type=reset> <input type=image name=go alt=Go>"
                         "<textarea name=t>hi</textarea><select name=s><option>A</select>"),
              "Name: (t) (p)(c) (r)(SSubmit) (RReset) (SGo)(A)(s)");

    h = "<form action=\"/find?x=1\" method=POST>"
        "<input name=q size=12 maxlength=40 value=\"amiga &amp; more\">"
        "<input type=hidden name=lang value=en>"
        "<input type=checkbox name=c checked><input type=radio name=r value=a><input type=radio name=r value=b checked>"
        "<textarea name=t rows=4 cols=40>\nline 1\nline &lt;2&gt;</textarea>"
        "<select name=s><option value=x>Ex<option selected>  Why  <option value=z>Zed</select>"
        "</form><form><input type=submit name=go value=Go></form><input name=outside>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->nforms == 2 && d->ncontrols == 9 && d->noptions == 3);
    if (d && d->nforms == 2 && d->ncontrols == 9 && d->noptions == 3) {
        CHECK_STR(doc_str(d, d->forms[0].action), "/find?x=1");
        CHECK(d->forms[0].post && !d->forms[1].post && d->forms[1].action == -1);
        c = &d->controls[0];
        CHECK(c->type == FC_TEXT && c->form == 0 && c->size == 12 && c->maxlength == 40);
        CHECK_STR(doc_str(d, c->name), "q");
        CHECK_STR(doc_str(d, c->value), "amiga & more");
        CHECK(d->controls[1].type == FC_HIDDEN && strcmp(doc_str(d, d->controls[1].value), "en") == 0);
        CHECK(d->controls[2].checked && strcmp(doc_str(d, d->controls[2].value), "on") == 0);
        CHECK(!d->controls[3].checked && d->controls[4].checked);
        c = &d->controls[5];
        CHECK(c->type == FC_TEXTAREA && c->rows == 4 && c->cols == 40);
        CHECK_STR(doc_str(d, c->value), "line 1\nline <2>");
        c = &d->controls[6];
        CHECK(c->type == FC_SELECT && c->nopts == 3 && c->selected == 1);
        CHECK_STR(doc_str(d, d->options[c->opt_first + 1].text), "Why");
        CHECK_STR(doc_str(d, d->options[c->opt_first + 1].value), "Why");
        CHECK_STR(doc_str(d, d->options[c->opt_first].value), "x");
        CHECK(d->controls[7].form == 1 && d->controls[7].type == FC_SUBMIT);
        CHECK(d->controls[8].form == -1);
    }
    doc_free(d);

    {
        /* a 5-character field: 5 x 8 px + padding 3+3 + frame 2 */
        Layout lo;
        long x;
        memset(&lo, 0, sizeof(lo));
        h = "<input size=5>x <textarea rows=2 cols=4></textarea>";
        d = doc_from_html(h, (long)strlen(h));
        CHECK(layout_run(&lo, d, &fake, 400) == 0);
        x = d ? -1 : 0;
        if (d) {
            long i;
            for (i = 0; i < lo.nfrags; i++)
                if (d->items[lo.frags[i].item].type == IT_TEXT)
                    x = i;
        }
        CHECK(x >= 0 && lo.frags[x].x == LAYOUT_MARGIN + 48);
        /* the textarea makes its line 2 rows of 14 px + 4 tall */
        CHECK(lo.nfrags == 3 && lo.frags[2].height == 2 * 14 + 4 + 1);
        layout_free(&lo);
        doc_free(d);
    }
}

static void test_tables(void)
{
    Layout lo;
    Doc *d;
    const char *h;
    long a, b, c, x;

    /* structure, with what pages leave out filled in */
    CHECK_STR(parse_flat("<table border=1><tr><td>a<td>b</table>"), "<T><R><C>a</C><C>b</C></R></T>");
    CHECK_STR(parse_flat("<table><td>x<tr><td>y</table>z"), "<T><R><C>x</C></R><R><C>y</C></R></T>z");
    CHECK_STR(parse_flat("<table><tr><td>q"), "<T><R><C>q</C></R></T>");
    CHECK_STR(parse_flat("<table>hi<tr><td>a</td></tr></table>"), "<T><R><C>hi</C></R><R><C>a</C></R></T>");
    CHECK_STR(parse_flat("<table><tr><td><table><tr><td>in</table>out</table>"),
              "<T><R><C><T><R><C>in</C></R></T>out</C></R></T>");
    CHECK_STR(parse_flat("<td>no table</td>"), "no table");
    CHECK_STR(parse_flat("<table><caption>Cap</caption><tr><td>a</table>"),
              "<T><R><C>Cap</C></R><R><C>a</C></R></T>");
    h = "<table><caption>Cap</caption><tr><td>a<td>b</table>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->nboxes == 6 && d->boxes[2].caption && d->boxes[2].colspan == 0 && d->boxes[2].align == AL_CENTER);
    memset(&lo, 0, sizeof(lo));
    if (d && layout_run(&lo, d, &fake, 400) == 0) {
        /* the caption spans both columns, unframed */
        CHECK(lo.nboxes == 4 && lo.boxes[1].border == 0 && lo.boxes[1].w == lo.boxes[2].w + lo.boxes[3].w + 2);
        layout_free(&lo);
    }
    doc_free(d);

    /* attributes */
    h = "<table border cellpadding=4 width=80% align=center><tr bgcolor=red valign=top>"
        "<th>H<td colspan=2 rowspan=3 width=50 nowrap>x</table>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->nboxes == 4);
    if (d && d->nboxes == 4) {
        CHECK(d->boxes[0].border == 1 && d->boxes[0].padding == 4 && d->boxes[0].spacing == 2);
        CHECK(d->boxes[0].width == 80 && d->boxes[0].width_pct && d->boxes[0].align == AL_CENTER);
        CHECK(d->boxes[2].bgcolor == 0xFF0000 && d->boxes[2].valign == VA_TOP && d->boxes[2].align == AL_CENTER);
        CHECK(d->boxes[3].colspan == 2 && d->boxes[3].rowspan == 3 && d->boxes[3].width == 50 &&
              !d->boxes[3].width_pct && d->boxes[3].nowrap && d->boxes[3].align == AL_LEFT);
        CHECK(find_word(d, "H") && (find_word(d, "H")->style & ST_BOLD));
        CHECK(find_word(d, "x") && !(find_word(d, "x")->style & ST_BOLD));
    }
    doc_free(d);

    memset(&lo, 0, sizeof(lo));

    /* two cells side by side: spacing 2, padding 1, no border */
    h = "<table><tr><td>aaa<td>bb</table>zz";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(layout_run(&lo, d, &fake, 400) == 0);
    a = frag_of(&lo, d, "aaa");
    b = frag_of(&lo, d, "bb");
    c = frag_of(&lo, d, "zz");
    CHECK(a >= 0 && b >= 0 && c >= 0);
    if (a >= 0 && b >= 0 && c >= 0) {
        CHECK(lo.frags[a].x == 11 && lo.frags[b].x == 39);
        CHECK(lo.frags[a].top == 7 && lo.frags[b].top == 7);
        CHECK(lo.frags[c].top == 24 && lo.frags[c].x == LAYOUT_MARGIN);
    }
    CHECK(lo.nboxes == 3);
    if (lo.nboxes == 3) {
        CHECK(lo.boxes[0].kind == LB_TABLE && lo.boxes[0].x == 8 && lo.boxes[0].w == 50 &&
              lo.boxes[0].top == 4 && lo.boxes[0].h == 20 && lo.boxes[0].border == 0);
        CHECK(lo.boxes[1].kind == LB_CELL && lo.boxes[1].w == 26 && lo.boxes[2].w == 18 && lo.boxes[2].x == 38);
    }
    doc_free(d);

    /* too narrow: the first column wraps; the second is centred down */
    h = "<table><tr><td>aaa bbb ccc<td>dd</table>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 60);
    a = frag_of(&lo, d, "aaa");
    b = frag_of(&lo, d, "bbb");
    c = frag_of(&lo, d, "ccc");
    x = frag_of(&lo, d, "dd");
    CHECK(a >= 0 && b >= 0 && c >= 0 && x >= 0);
    if (a >= 0 && b >= 0 && c >= 0 && x >= 0) {
        CHECK(lo.frags[a].top == 7 && lo.frags[b].top == 21 && lo.frags[c].top == 35);
        CHECK(lo.frags[x].top == 21 && lo.frags[x].x == 39);
        /* in-view search works though frags aren't sorted by position */
        CHECK(layout_first_visible(&lo, 30) == b);
        CHECK(layout_hit(&lo, lo.frags[x].x + 2, lo.frags[x].top + 2) == x);
        CHECK(layout_hit(&lo, lo.frags[c].x + 2, lo.frags[c].top + 2) == c);
    }
    doc_free(d);

    /* width=100% with a border stretches the columns evenly */
    h = "<table border=1 width=100%><tr><td>a<td>b</table>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 200);
    b = frag_of(&lo, d, "b");
    CHECK(b >= 0 && lo.frags[b].x == 103);
    CHECK(lo.nboxes == 3 && lo.boxes[0].w == 184 && lo.boxes[0].border == 1 && lo.boxes[1].border == 1);
    doc_free(d);

    /* colspan spreads its width over the columns it covers */
    h = "<table><tr><td colspan=2>aaaaaaaaaa<tr><td>a<td>b</table>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 400);
    b = frag_of(&lo, d, "b");
    CHECK(b >= 0 && lo.frags[b].x == 53);
    doc_free(d);

    /* rowspan makes the last row it covers taller */
    h = "<table><tr><td rowspan=2>a<br>b<br>c<td>x<tr><td>y</table>";
    d = doc_from_html(h, (long)strlen(h));
    layout_run(&lo, d, &fake, 400);
    x = frag_of(&lo, d, "y");
    CHECK(x >= 0 && lo.frags[x].top == 30);
    doc_free(d);

    /* a table in a cell, and a centred one */
    h = "<table><tr><td>L<td><table border=1><tr><td>in</table></table>"
        "<center><table><tr><td>mid</table></center>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(layout_run(&lo, d, &fake, 400) == 0);
    x = frag_of(&lo, d, "in");
    CHECK(x >= 0 && lo.frags[x].x > frag_of(&lo, d, "L"));
    x = frag_of(&lo, d, "mid");
    CHECK(x >= 0 && lo.frags[x].x > 150 && lo.frags[x].x < 220);
    doc_free(d);

    layout_free(&lo);
}

static void test_refresh(void)
{
    int secs = -9;
    char u[100];
    Doc *d;
    const char *h = "<meta http-equiv=\"Refresh\" content=\"3; URL='next.html'\"><p>x";
    CHECK(html_parse_refresh("5", &secs, u, sizeof(u)) == 0 && secs == 5 && u[0] == 0);
    CHECK(html_parse_refresh(" 0;url=http://a.b/c ", &secs, u, sizeof(u)) == 0 && secs == 0 &&
          strcmp(u, "http://a.b/c") == 0);
    CHECK(html_parse_refresh("2.5, URL = \"x y.html\"", &secs, u, sizeof(u)) == 0 && secs == 2 &&
          strcmp(u, "x y.html") == 0);
    CHECK(html_parse_refresh("10;page.html", &secs, u, sizeof(u)) == 0 && strcmp(u, "page.html") == 0);
    CHECK(html_parse_refresh("url=x", &secs, u, sizeof(u)) == -1);
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->refresh_secs == 3 && d->refresh_url >= 0 && strcmp(doc_str(d, d->refresh_url), "next.html") == 0);
    doc_free(d);
    d = doc_from_html("<p>x", 4);
    CHECK(d && d->refresh_secs == -1);
    doc_free(d);
}

static void test_css(void)
{
    Doc *d;
    const DocItem *it;
    char hrefs[4][512];
    const char *h;

    /* display: none hides an element and all inside it, tags included */
    CHECK_STR(parse_flat("<style>.ad{display:none}</style><p>one <span class=ad>two <b>three</b>"
                         "<table><tr><td>x</td></tr></table></span> four"),
              "one four");
    CHECK_STR(parse_flat("<p>a <img src=x.gif style=\"display:none\"> b <span hidden>c</span> d"),
              "a b d");
    /* a hidden <select> still skips its options */
    CHECK_STR(parse_flat("<p>a <select style=display:none><option>zz</select> b"), "a b");

    /* display: inline lists become runs of words; display: block breaks */
    CHECK_STR(parse_flat("<style>ul.menu li{display:inline} ul.menu{display:inline}</style>"
                         "<ul class=menu><li>Home<li>News</li><li>About</ul>"),
              "Home News About");
    CHECK_STR(parse_flat("<style>a.b{display:block}</style><p>x <a class=b href=y>link</a> z"),
              "x/link/z");

    /* colours, weight, size, monospace; the body's colours */
    h = "<style>body{background:#102030;color:#eee} .w{font-weight:normal} .c{color:#00ff00}"
        ".big{font-size:32px} pre, .m{font-family:monospace} h1{font-size:12px}</style>"
        "<body><p><b class=w>thin</b> <b>bold</b> <span class=c>green <i>gi</i></span> after "
        "<span class=big>huge</span> <span class=m>mono</span><h1>tiny</h1><b><span style=\"font-weight:400\">"
        "lean</span>fat</b>";
    d = doc_from_html(h, (long)strlen(h));
    CHECK(d && d->bgcolor == 0x102030 && d->text_color == 0xEEEEEE);
    if (d) {
        CHECK((it = find_word(d, "thin")) && !(it->style & ST_BOLD));
        CHECK((it = find_word(d, "bold")) && (it->style & ST_BOLD));
        CHECK((it = find_word(d, "green")) && it->color == 0x00FF00);
        CHECK((it = find_word(d, "gi")) && it->color == 0x00FF00 && (it->style & ST_ITALIC));
        CHECK((it = find_word(d, "after")) && it->color == COLOR_DEFAULT);
        CHECK((it = find_word(d, "huge")) && it->size == SZ_H1);
        CHECK((it = find_word(d, "mono")) && (it->style & ST_FIXED));
        CHECK((it = find_word(d, "tiny")) && it->size == SZ_SMALL && (it->style & ST_BOLD));
        CHECK((it = find_word(d, "lean")) && !(it->style & ST_BOLD));
        CHECK((it = find_word(d, "fat")) && (it->style & ST_BOLD));
    }
    doc_free(d);

    /* text-align and table colours and widths */
    h = "<style>.c{text-align:center} td.n{background-color:#ff0;width:30%;text-align:right}"
        "tr.odd{background:#ccc}</style><div class=c>mid</div>left"
        "<table><tr class=odd><td>r1</td><td class=n>r2</td></tr></table>";
    d = doc_from_html(h, (long)strlen(h));
    if (d) {
        long i;
        int cells = 0;
        CHECK((it = find_word(d, "mid")) && it->align == AL_CENTER);
        CHECK((it = find_word(d, "left")) && it->align == AL_LEFT);
        for (i = 0; i < d->nitems; i++)
            if (d->items[i].type == IT_CELL) {
                const DocBox *b = &d->boxes[d->items[i].image];
                if (cells == 0)
                    CHECK(b->bgcolor == 0xCCCCCC);
                else
                    CHECK(b->bgcolor == 0xFFFF00 && b->width == 30 && b->width_pct && b->align == AL_RIGHT);
                cells++;
            }
        CHECK(cells == 2);
    }
    doc_free(d);

    /* linked sheets come first, then <style>; the page's own wins on order */
    h = "<link rel=stylesheet href=a.css><link rel=\"alternate stylesheet\" href=b.css>"
        "<link rel=stylesheet media=print href=c.css><link rel=icon href=i.ico>"
        "<script>document.write('<link rel=stylesheet href=no.css>')</script>"
        "<LINK REL=StyleSheet HREF=\"d.css\" media=\"screen,print\">"
        "<style>p{color:#0000ff}</style><p>word";
    CHECK(html_find_stylesheets(h, (long)strlen(h), hrefs, 4) == 2);
    CHECK(strcmp(hrefs[0], "a.css") == 0 && strcmp(hrefs[1], "d.css") == 0);
    d = doc_from_html_css(h, (long)strlen(h), "p{color:#ff0000} p{font-style:italic}", 37, 640);
    CHECK(d && (it = find_word(d, "word")) && it->color == 0x0000FF && (it->style & ST_ITALIC));
    doc_free(d);

    /* block backgrounds: paired items, and a box under the text */
    {
        const char *cases[] = {
            "<style>.n{background:#335}</style><div class=n>a</div>b",
            "<style>.n{background:#335}</style><div class=n>never closed",
            "<style>.n{background:#335}</style><table><tr><td><div class=n>in cell</td></tr></table>",
            "<style>span{background:#335}</style><p>an <span>inline</span> one has none",
        };
        int k;
        for (k = 0; k < 4; k++) {
            Layout lo;
            long i;
            int starts = 0, ends = 0, blocks = 0;
            d = doc_from_html(cases[k], (long)strlen(cases[k]));
            CHECK(d != NULL);
            if (!d)
                continue;
            for (i = 0; i < d->nitems; i++) {
                if (d->items[i].type == IT_BG_START) {
                    starts++;
                    CHECK(d->items[i].color == 0x333355);
                }
                ends += d->items[i].type == IT_BG_END;
            }
            CHECK(starts == ends && starts == (k < 3));
            memset(&lo, 0, sizeof(lo));
            if (layout_run(&lo, d, &fake, 400) == 0) {
                for (i = 0; i < lo.nboxes; i++)
                    if (lo.boxes[i].kind == LB_BLOCK) {
                        blocks++;
                        CHECK(lo.boxes[i].bg == 0x333355 && lo.boxes[i].h > 10 && lo.boxes[i].w > 0);
                    }
                layout_free(&lo);
            }
            CHECK(blocks == (k < 3));
            doc_free(d);
        }
    }

    /* an unclosed element inside another closes with it */
    CHECK_STR(parse_flat("<style>.x{color:red}</style><div class=x><b>a</div>b"), "a/b");
    d = doc_from_html("<style>.x{color:red}</style><div class=x><span>a</div>b", 55);
    CHECK(d && (it = find_word(d, "b")) && it->color == COLOR_DEFAULT);
    doc_free(d);
}

static void fake_resolve(void *ctx, const char *base, int frame, const char *ref, char *out, int outlen)
{
    (void)ctx;
    if (strncmp(ref, "http:", 5) == 0)
        snprintf(out, (size_t)outlen, "%s", ref);
    else
        snprintf(out, (size_t)outlen, "http://%s/f%d/%s", base ? base : "site", frame, ref);
}

static void test_frames(void)
{
    const char *top =
        "<html><head><title>Framed</title></head>"
        "<frameset cols=\"150,*\" frameborder=\"1\">"
        "<frame src=\"nav.html\" name=\"nav\">"
        "<frameset rows=\"50%,50%\"><frame src=\"main.html\" name=\"main\"><frame src=\"foot.html\"></frameset>"
        "</frameset><noframes><p>Your browser can't do frames.</noframes></html>";
    const char *nav = "<body bgcolor=#ccccff text=#000080><base target=main>"
                      "<a href=a.html>A</a> <a href=b.html target=_top>B</a> <a href=c.html target=nav>C</a>"
                      " <a href=d.html target=other>D</a> <img src=pic.gif alt=P>";
    const char *main_pg = "<base href=\"x.org\"><p>Main <a href=\"http://e.com/\">E</a>"
                          "<form action=go><input name=q><input type=submit></form>"
                          "<table><tr><td>cell</td></tr></table>";
    Doc *t = doc_from_html(top, (long)strlen(top)), *docs[3], *c;
    long i;
    int tables = 0, ends = 0, cells = 0;

    CHECK(t && doc_frame_count(t) == 3);
    if (!t)
        return;
    CHECK(strcmp(doc_frame_src(t, 0), "nav.html") == 0 && strcmp(doc_frame_src(t, 2), "foot.html") == 0);
    CHECK(strcmp(doc_frame_src(t, 3), "") == 0);
    CHECK(t->nframes == 5 && t->frames[0].is_set && t->frames[0].by_cols && t->frames[3].parent == 2);

    docs[0] = doc_from_html(nav, (long)strlen(nav));
    docs[1] = doc_from_html(main_pg, (long)strlen(main_pg));
    docs[2] = NULL;                      /* failed to load: an empty cell */
    c = doc_compose_frames(t, docs, 3, fake_resolve, NULL);
    CHECK(c != NULL && strcmp(c->title, "Framed") == 0);
    if (c) {
        for (i = 0; i < c->nitems; i++) {
            tables += c->items[i].type == IT_TABLE;
            ends += c->items[i].type == IT_TABLE_END;
            if (c->items[i].type == IT_CELL) {
                const DocBox *b = &c->boxes[c->items[i].image];
                if (cells == 0)
                    CHECK(b->width == 150 && !b->width_pct && b->bgcolor == 0xCCCCFF);
                cells++;
            }
        }
        /* the outer frameset, the inner one, and main's own table */
        CHECK(tables == 3 && ends == 3 && cells == 5);
        CHECK(c->nlinks == 5);
        CHECK(strcmp(doc_link(c, 0), "http://site/f0/a.html") == 0 && strcmp(doc_link_target(c, 0), "#1") == 0);
        CHECK(strcmp(doc_link_target(c, 1), "_top") == 0);
        CHECK(strcmp(doc_link_target(c, 2), "#0") == 0);
        CHECK(strcmp(doc_link_target(c, 3), "_top") == 0);
        CHECK(strcmp(doc_link(c, 4), "http://e.com/") == 0 && strcmp(doc_link_target(c, 4), "#1") == 0);
        CHECK(c->nimages == 1 && strcmp(doc_image_src(c, 0), "http://site/f0/pic.gif") == 0);
        CHECK(c->nforms == 1 && strcmp(doc_str(c, c->forms[0].action), "http://x.org/f1/go") == 0 &&
              strcmp(doc_str(c, c->forms[0].target), "#1") == 0);
        CHECK(c->ncontrols == 2 && c->controls[0].form == 0 && strcmp(doc_str(c, c->controls[0].name), "q") == 0);
        CHECK(find_word(c, "Main") && find_word(c, "cell"));
        {
            const DocItem *a = find_word(c, "A");
            CHECK(a && a->link == 0);
            a = find_word(c, "P");
            CHECK(!a);                   /* the picture's alt text is not a word */
        }
        CHECK(!find_word(c, "browser"));  /* noframes content is left out */
        {
            const DocItem *w = find_word(c, "Main");
            CHECK(w && doc_frame_of_item(c, w - c->items) == 1);
            w = find_word(c, "A");
            CHECK(w && doc_frame_of_item(c, w - c->items) == 0);
            CHECK(doc_frame_of_item(c, 0) == -1);      /* the outer table */
        }
        {
            /* every word can be found where it is drawn */
            Layout lo;
            memset(&lo, 0, sizeof(lo));
            if (layout_run(&lo, c, &fake, 600) == 0) {
                long bad = -1;
                for (i = 0; i < lo.nfrags; i++) {
                    const Frag *f = &lo.frags[i];
                    if (f->w > 0 && f->height > 0 &&
                        layout_hit(&lo, f->x + f->w / 2, f->top + f->height / 2) != i && bad < 0)
                        bad = i;
                }
                if (bad >= 0)
                    printf("  frag %ld ('%s') not hit; top %ld h %d reach %ld low %ld\n", bad,
                           doc_text(c, &c->items[lo.frags[bad].item]), lo.frags[bad].top, lo.frags[bad].height,
                           lo.frags[bad].reach, lo.frags[bad].low);
                CHECK(bad < 0);
                layout_free(&lo);
            }
        }
    }
    doc_free(c);
    doc_free(docs[0]);
    doc_free(docs[1]);
    doc_free(t);

    /* no frameset: no frames; a <frame> outside one is ignored */
    t = doc_from_html("<frame src=x.html><p>plain", 26);
    CHECK(t && doc_frame_count(t) == 0);
    doc_free(t);
}

static void test_image_maps(void)
{
    const char *src =
        "<img src=map.gif usemap=\"#nav\" width=200 height=100>"
        "<map name=nav>"
        "<area shape=rect coords=\"0,0,50,50\" href=a.html>"
        "<area shape=circle coords=\"100,50,20\" href=b.html target=main>"
        "<area shape=poly coords=\"150,10, 190,10, 170,90\" href=c.html>"
        "<area shape=rect coords=\"0,60,40,99\" nohref>"
        "<area shape=default href=d.html>"
        "<area shape=star coords=1,2,3 href=x.html>"
        "<area shape=rect coords=1,2 href=y.html>"
        "</map>"
        "<a href=/cgi/map><img src=s.gif ismap></a>"
        "<img src=n.gif usemap=#missing>";
    Doc *d = doc_from_html(src, (long)strlen(src));
    CHECK(d != NULL);
    if (!d)
        return;
    CHECK(d->nimages == 3 && d->nareas == 5);
    CHECK(strcmp(doc_str(d, d->images[0].usemap), "nav") == 0 && !d->images[0].ismap);
    CHECK(d->images[1].ismap && d->images[1].usemap < 0);
    CHECK(strcmp(doc_link(d, doc_map_link(d, 0, 10, 10)), "a.html") == 0);
    CHECK(strcmp(doc_link(d, doc_map_link(d, 0, 50, 50)), "a.html") == 0);   /* edges count */
    CHECK(strcmp(doc_link(d, doc_map_link(d, 0, 110, 60)), "b.html") == 0);
    CHECK(strcmp(doc_link_target(d, doc_map_link(d, 0, 110, 60)), "main") == 0);
    CHECK(strcmp(doc_link(d, doc_map_link(d, 0, 170, 30)), "c.html") == 0);
    CHECK(strcmp(doc_link(d, doc_map_link(d, 0, 152, 80)), "d.html") == 0);  /* outside the triangle */
    CHECK(doc_map_link(d, 0, 10, 70) == -1);                               /* nohref hides the default */
    CHECK(strcmp(doc_link(d, doc_map_link(d, 0, 60, 5)), "d.html") == 0);
    CHECK(doc_map_link(d, 1, 5, 5) == -1 && doc_map_link(d, 2, 5, 5) == -1 && doc_map_link(d, 9, 0, 0) == -1);
    {
        /* the ismap picture keeps its surrounding link */
        long i;
        for (i = 0; i < d->nitems; i++)
            if (d->items[i].type == IT_IMAGE && d->items[i].image == 1)
                CHECK(d->items[i].link >= 0 && strcmp(doc_link(d, d->items[i].link), "/cgi/map") == 0);
    }
    doc_free(d);
}

int main(void)
{
    test_image_maps();
    test_frames();
    test_css();
    test_refresh();
    test_forms();
    test_tables();
    test_find();
    test_images();
    test_parser();
    test_layout();
    test_floats();
    test_deep_align();
    test_box_model();
    test_bg_image();
    test_positioned();
    test_grid();
    printf("html/layout: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
