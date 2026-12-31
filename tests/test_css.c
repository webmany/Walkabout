/* Host tests for basic CSS. Run with: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "css.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)

static CssStyle style_of(const CssSheet *sh, const char *spec, const char *inline_style)
{
    /* spec: "tag#id.cls.cls[attributes] tag.cls ..." outermost first */
    static char buf[8][3][64], attrs[8][128];
    CssElem chain[8];
    CssStyle st;
    int n = 0;
    const char *p = spec;
    while (*p && n < 8) {
        char word[128], *w = word, *id, *cls;
        attrs[n][0] = 0;
        while (*p == ' ')
            p++;
        while (*p && *p != ' ' && *p != '[')
            *w++ = *p++;
        *w = 0;
        if (*p == '[') {
            char *t = attrs[n];
            p++;
            while (*p && *p != ']')
                *t++ = *p++;
            *t = 0;
            if (*p)
                p++;
        }
        cls = strchr(word, '.');
        id = strchr(word, '#');
        if (cls) *cls++ = 0;
        if (id) *id++ = 0;
        strcpy(buf[n][0], word);
        strcpy(buf[n][1], id ? id : "");
        strcpy(buf[n][2], cls ? cls : "");
        for (w = buf[n][2]; *w; w++)
            if (*w == '.')
                *w = ' ';
        chain[n].tag = buf[n][0];
        chain[n].id = id ? buf[n][1] : NULL;
        chain[n].classes = cls ? buf[n][2] : NULL;
        chain[n].attrs = attrs[n][0] ? attrs[n] : NULL;
        chain[n].attrs_len = (int)strlen(attrs[n]);
        n++;
    }
    css_compute(sh, chain, n, inline_style, &st);
    return st;
}

int main(void)
{
    const char *css =
        "/* comment */ <!-- body { color: #333; background: #fff url(x.png) no-repeat; }\n"
        "h1, h2.big { font-size: 2em; font-weight: normal }\n"
        ".nav { display: none } .nav.shown { display: block !important }\n"
        "#main p { color: rgb(255, 0, 0) } #main > p.note { color: blue; }\n"
        "div.menu li { display: inline; }\n"
        "a:hover { color: red } a:visited { color: purple } li:first-child { font-weight: bold }\n"
        "input[type=text] { display: none } p + p { display: none } p::before { display: none }\n"
        "code, .mono { font-family: Menlo, Consolas, monospace }\n"
        ".sans { font-family: Arial, sans-serif }\n"
        "@media print { body { display: none } }\n"
        "@media screen and (max-width: 600px) { .wide { display: none } }\n"
        "@media screen and (min-width: 600px) { .narrow { display: none } }\n"
        "@media (prefers-color-scheme: dark) { body { background: #000 } }\n"
        "@font-face { font-family: X; src: url(x.woff) }\n"
        "@import url(other.css);\n"
        "@supports (display: grid) { .grid { text-align: center } }\n"
        "td.price { width: 25%; white-space: nowrap; text-align: right }\n"
        "table.list { width: 600px; background-color: #EEE }\n"
        ".small { font-size: 11px } .big2 { font: italic bold 24px/1.2 Georgia, serif }\n"
        ".u { text-decoration: underline red } a.plain { text-decoration: none }\n"
        ".gone { visibility: hidden } .see { color: rgba(0,0,0,0.1) }\n"
        "p { color: green }\n"
        "} stray { color: red }\n";
    CssSheet *sh = css_parse(css, (long)strlen(css), 640);
    CssStyle st;

    CHECK(sh != NULL);
    st = style_of(sh, "html body", NULL);
    CHECK(st.color == 0x333333 && st.background == 0xFFFFFF && st.display == CSS_UNSET);
    st = style_of(sh, "html body h1", NULL);
    CHECK(st.size == CSS_SIZE_H1 && st.bold == 0);
    st = style_of(sh, "h2", NULL);
    CHECK(st.size == CSS_UNSET);
    st = style_of(sh, "h2.big", NULL);
    CHECK(st.size == CSS_SIZE_H1);

    /* !important beats the more specific rule later; order and specificity */
    st = style_of(sh, "body ul.nav", NULL);
    CHECK(st.display == CSS_DISPLAY_NONE);
    st = style_of(sh, "body ul.nav.shown", "display: none");
    CHECK(st.display == CSS_DISPLAY_BLOCK);
    st = style_of(sh, "body div#main div p", NULL);
    CHECK(st.color == 0xFF0000);              /* #main p beats the later p */
    st = style_of(sh, "body div#main p.note", NULL);
    CHECK(st.color == 0x0000FF);
    st = style_of(sh, "body div#main div p.note", NULL);
    CHECK(st.color == 0xFF0000);              /* not a child of #main */
    st = style_of(sh, "body p", NULL);
    CHECK(st.color == 0x008000);
    st = style_of(sh, "body p", "color: #123456; font-weight: 700");
    CHECK(st.color == 0x123456 && st.bold == 1);
    st = style_of(sh, "div.menu ul li", NULL);
    CHECK(st.display == CSS_DISPLAY_INLINE && st.bold == CSS_UNSET);

    /* skipped rules: hover, first-child, attribute, sibling, pseudo-element */
    st = style_of(sh, "a", NULL);
    CHECK(st.color == 0x800080);
    st = style_of(sh, "form input", NULL);
    CHECK(st.display == CSS_UNSET);

    st = style_of(sh, "p code", NULL);
    CHECK(st.fixed == 1);
    st = style_of(sh, "p span.sans", NULL);
    CHECK(st.fixed == 0);

    /* @media for a 640-pixel screen; print and dark mode are not us */
    st = style_of(sh, "body div.wide", NULL);
    CHECK(st.display == CSS_UNSET);
    st = style_of(sh, "body div.narrow", NULL);
    CHECK(st.display == CSS_DISPLAY_NONE);
    st = style_of(sh, "body", NULL);
    CHECK(st.display == CSS_UNSET && st.background == 0xFFFFFF);
    st = style_of(sh, "div.grid", NULL);
    CHECK(st.align == 1);

    st = style_of(sh, "table tr td.price", NULL);
    CHECK(st.width == 25 && st.width_pct && st.nowrap == 1 && st.align == 2);
    st = style_of(sh, "table.list", NULL);
    CHECK(st.width == 600 && !st.width_pct && st.background == 0xEEEEEE);
    st = style_of(sh, "p span.small", NULL);
    CHECK(st.size == CSS_SIZE_SMALL);
    st = style_of(sh, "p span.big2", NULL);
    CHECK(st.size == CSS_SIZE_H2 && st.italic == 1 && st.bold == 1 && st.fixed == 0);
    st = style_of(sh, "p span.u", NULL);
    CHECK(st.underline == 1);
    st = style_of(sh, "p a.plain", NULL);
    CHECK(st.underline == 0);
    st = style_of(sh, "p span.gone", NULL);
    CHECK(st.hidden == 1);
    st = style_of(sh, "p span.see", NULL);
    CHECK(st.color == CSS_NO_COLOR);
    st = style_of(sh, "stray", NULL);
    CHECK(st.color == 0xFF0000);              /* recovered after the stray } */

    CHECK(css_color("#abc", 4) == 0xAABBCC);
    CHECK(css_color(" #A0B0C0 ", 9) == 0xA0B0C0);
    CHECK(css_color("rgb(10%, 50%, 100%)", 19) == 0x197FFF);
    CHECK(css_color("transparent", 11) == CSS_NO_COLOR);
    CHECK(css_color("LightGrey", 9) == 0xD3D3D3);
    CHECK(css_color("#12", 3) == CSS_NO_COLOR);
    CHECK(css_rule_count(sh) > 20);
    css_free(sh);

    /* no sheet: only the style attribute */
    st = style_of(NULL, "p", "display:none;color:red");
    CHECK(st.display == CSS_DISPLAY_NONE && st.color == 0xFF0000);

    /* junk doesn't crash */
    {
        const char *junk[] = { "{{{", "}}}", "a{", "@media", "@media screen {", "a{color:", "/*", "a,,b{color:red}",
                               "a{b:c;;;d}", "\"unclosed{", ">>>{x:y}", "*{}", "#{}" };
        int i;
        for (i = 0; i < (int)(sizeof(junk) / sizeof(junk[0])); i++) {
            sh = css_parse(junk[i], (long)strlen(junk[i]), 640);
            CHECK(sh != NULL);
            style_of(sh, "a b", "color:");
            css_free(sh);
        }
    }
    /* attribute selectors */
    {
        CssSheet *sh;
        const char *css = "figure[typeof~='mw:File/Thumb']{float:right}"
                          "[hidden]{display:none}"
                          "a[href^=\"http\"]{font-weight:bold}"
                          "a[href$='.pdf']{font-style:italic}"
                          "div[lang|=en] p{text-align:center}"
                          "input[type=submit]{color:red}"
                          "span[title*=amiga]{text-decoration:underline}"
                          "p[class=x] {color:blue}"
                          "[data-x=\"a]b\"]{color:#123456}";
        CssStyle st;
        sh = css_parse(css, (long)strlen(css), 640);
        CHECK(sh && css_rule_count(sh) == 9);
        st = style_of(sh, "figure[typeof=\"mw:File/Thumb mw:Error\" class=x]", NULL);
        CHECK(st.floating == CSS_FLOAT_RIGHT);
        st = style_of(sh, "figure[typeof=\"mw:File/Frameless\"]", NULL);
        CHECK(st.floating == CSS_UNSET);
        st = style_of(sh, "figure", NULL);
        CHECK(st.floating == CSS_UNSET);
        st = style_of(sh, "span[hidden]", NULL);
        CHECK(st.display == CSS_DISPLAY_NONE);
        st = style_of(sh, "span[nothidden=1]", NULL);
        CHECK(st.display == CSS_UNSET);
        st = style_of(sh, "a[href=https://aminet.net/]", NULL);
        CHECK(st.bold == 1);
        st = style_of(sh, "a[href=/local/file.pdf]", NULL);
        CHECK(st.bold == CSS_UNSET && st.italic == 1);
        st = style_of(sh, "div[lang=en-CA] p", NULL);
        CHECK(st.align == 1);
        st = style_of(sh, "div[lang=english] p", NULL);
        CHECK(st.align == CSS_UNSET);
        st = style_of(sh, "input[TYPE='submit']", NULL);       /* names in any case */
        CHECK(st.color == 0xFF0000);
        st = style_of(sh, "span[title='my amiga 500']", NULL);
        CHECK(st.underline == 1);
        st = style_of(sh, "p.x[class=x]", NULL);
        CHECK(st.color == 0x0000FF);
        st = style_of(sh, "p[data-x=\"a]", NULL);               /* cut short: no crash */
        CHECK(st.color == CSS_NO_COLOR);
        css_free(sh);
        /* broken ones are skipped, the rest of the sheet still works */
        sh = css_parse("b[x=]{color:red} i{color:#00ff00} u[=y]{color:red}", 50, 640);
        CHECK(sh && css_rule_count(sh) == 1);
        css_free(sh);
    }
    printf("css: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
