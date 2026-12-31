/* Host tests for bookmarks. Run with: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bookmarks.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void)
{
    Bookmarks b, c;
    char *s, *page;
    const char *ns =
        "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<TITLE>Bookmarks for Mike</TITLE>\n<H1>Bookmarks</H1>\n"
        "<DL><p>\n  <DT><H3 ADD_DATE=\"1\">Amiga</H3>\n  <DL><p>\n"
        "    <DT><A HREF=\"http://aminet.net/\" ADD_DATE=\"866\" LAST_VISIT=\"9\">Aminet</A>\n"
        "    <DT><a href='http://68k.news/'>68k <b>News</b>\n  &amp; more</a>\n"
        "  </DL><p>\n  <DT><A HREF=http://frogfind.com/>FrogFind</A>\n"
        "  <DT><A HREF=\"http://x.org/?a=1&amp;b=2\"></A>\n</DL><p>\n";

    bm_init(&b);
    bm_parse(&b, ns, (long)strlen(ns));
    CHECK(b.n == 4);
    CHECK(strcmp(b.items[0].title, "Aminet") == 0 && strcmp(b.items[0].url, "http://aminet.net/") == 0);
    CHECK(strcmp(b.items[1].title, "68k News & more") == 0);
    CHECK(strcmp(b.items[2].url, "http://frogfind.com/") == 0);
    CHECK(strcmp(b.items[3].url, "http://x.org/?a=1&b=2") == 0 && strcmp(b.items[3].title, b.items[3].url) == 0);

    /* add, duplicate, remove, move */
    CHECK(bm_add(&b, "  A <tag> \"page\"  ", "http://a/") == 0 && b.n == 5);
    CHECK(strcmp(b.items[4].title, "A <tag> \"page\"") == 0);
    CHECK(bm_add(&b, "again", "http://a/") == 1 && b.n == 5);
    CHECK(bm_add(&b, "", "http://empty/") == 0 && strcmp(b.items[5].title, "http://empty/") == 0);
    bm_remove(&b, 5);
    bm_remove(&b, 99);
    CHECK(b.n == 5);
    bm_move(&b, 4, -1);
    CHECK(strcmp(b.items[3].url, "http://a/") == 0);
    bm_move(&b, 0, -1);
    CHECK(strcmp(b.items[0].url, "http://aminet.net/") == 0);

    /* round trip through the file format */
    s = bm_format(&b);
    CHECK(s && strstr(s, "NETSCAPE-Bookmark-file-1") && strstr(s, "&quot;page&quot;") && strstr(s, "a=1&amp;b=2"));
    bm_init(&c);
    bm_parse(&c, s, (long)strlen(s));
    CHECK(c.n == b.n);
    CHECK(c.n == 5 && strcmp(c.items[3].title, "A <tag> \"page\"") == 0 && strcmp(c.items[4].url, b.items[4].url) == 0);

    page = bm_page(&b);
    CHECK(page && strstr(page, "about:bookmarks?remove=4") && strstr(page, "about:bookmarks?up=1") &&
          !strstr(page, "about:bookmarks?up=0") && !strstr(page, "down=4"));
    free(page);
    free(s);
    bm_free(&c);
    bm_free(&b);
    page = bm_page(&b);
    CHECK(page && strstr(page, "No bookmarks yet"));
    free(page);

    printf("bookmarks: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
