/* Host tests for the settings file. Run with: make test */

#include <stdio.h>
#include <string.h>

#include "prefs.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void)
{
    Prefs p, q;
    char buf[10000];
    unsigned long c;
    const char *text;

    prefs_defaults(&p);
    CHECK(strcmp(p.font, "helvetica") == 0 && p.font_size == 13);
    CHECK(p.toolbar == TB_PICTURES && p.auto_images && p.underline_links);
    CHECK(p.link_color == 0x0000EE && p.http_proxy[0] == '\0');

    /* round trip */
    p.toolbar = TB_BOTH;
    p.start = START_BLANK;
    strcpy(p.home, "http://aminet.net/");
    strcpy(p.font, "CGTriumvirate");
    p.font_size = 15;
    p.bg_color = 0xC0C0C0;
    p.always_my_colors = 1;
    p.auto_images = 0;
    strcpy(p.http_proxy, "proxy.local");
    p.http_proxy_port = 3128;
    p.cookies = COOKIES_SAME_SITE;
    prefs_format(&p, buf, sizeof(buf));
    prefs_defaults(&q);
    prefs_parse(&q, buf, (long)strlen(buf));
    CHECK(memcmp(&p, &q, sizeof(p)) == 0);

    /* helpers: kept, replaced by a saved list, emptied */
    CHECK(p.nhelpers == 5);
    prefs_defaults(&p);
    p.nhelpers = 1;
    helper_parse("audio/x-mod;mod;open;Work:Play %s", &p.helpers[0]);
    prefs_format(&p, buf, sizeof(buf));
    prefs_defaults(&q);
    prefs_parse(&q, buf, (long)strlen(buf));
    CHECK(q.nhelpers == 1 && strcmp(q.helpers[0].program, "Work:Play %s") == 0);
    prefs_defaults(&q);
    prefs_parse(&q, "font=times\n", 11);
    CHECK(q.nhelpers == 5);
    prefs_parse(&q, "helpers=custom\nhelper=junk\n", 27);
    CHECK(q.nhelpers == 0);

    /* tolerant parsing: spaces, CRLF, comments, junk, bad values ignored */
    prefs_defaults(&q);
    text = "# comment\r\n  font = times \r\nfont_size=abc\nfixed_size=0\nbogus=1\nauto_images = no\n"
           "toolbar=text\ntoolbar=sideways\nlink_color=#ff0000\nbg_color=zz0000\nhttp_proxy_port=70000\nno equals here";
    prefs_parse(&q, text, (long)strlen(text));
    CHECK(strcmp(q.font, "times") == 0);
    CHECK(q.font_size == 13 && q.fixed_size == 13);
    CHECK(q.auto_images == 0);
    CHECK(q.toolbar == TB_TEXT);
    CHECK(q.cookies == COOKIES_ACCEPT);
    CHECK(q.link_color == 0xFF0000 && q.bg_color == 0xFFFFFF);
    CHECK(q.http_proxy_port == 8080);

    /* long values are cut, not overflowed */
    {
        char longtext[2000];
        memset(longtext, 'x', sizeof(longtext));
        memcpy(longtext, "font=", 5);
        longtext[sizeof(longtext) - 1] = '\0';
        prefs_parse(&q, longtext, (long)strlen(longtext));
        CHECK(strlen(q.font) == PREFS_NAME_MAX - 1);
    }

    /* colours */
    CHECK(prefs_parse_color("#0a0B0c", &c) && c == 0x0A0B0C);
    CHECK(prefs_parse_color("ffffff", &c) && c == 0xFFFFFF);
    CHECK(!prefs_parse_color("#12345", &c));
    CHECK(!prefs_parse_color("#1234567", &c));
    {
        char s[8];
        prefs_format_color(0x551A8B, s);
        CHECK(strcmp(s, "#551A8B") == 0);
    }

    /* proxy bypass */
    prefs_defaults(&q);
    strcpy(q.no_proxy, "localhost, .lan,example.com");
    CHECK(prefs_bypass_proxy(&q, "localhost"));
    CHECK(prefs_bypass_proxy(&q, "printer.lan"));
    CHECK(prefs_bypass_proxy(&q, "example.com"));
    CHECK(prefs_bypass_proxy(&q, "WWW.Example.com"));
    CHECK(!prefs_bypass_proxy(&q, "notexample.com"));
    CHECK(!prefs_bypass_proxy(&q, "aminet.net"));
    q.no_proxy[0] = '\0';
    CHECK(!prefs_bypass_proxy(&q, "localhost"));

    /* heading sizes step through the stock sizes */
    CHECK(prefs_size_step(13, 0) == 13);
    CHECK(prefs_size_step(13, 1) == 15 && prefs_size_step(13, 2) == 18 && prefs_size_step(13, 3) == 24);
    CHECK(prefs_size_step(13, -1) == 11);
    CHECK(prefs_size_step(11, 3) == 18 && prefs_size_step(9, -1) == 9);
    CHECK(prefs_size_step(14, 0) == 14);

    printf("prefs: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
