/* Host-side tests for the portable parts of Walkabout. Run with: make test */

#include <stdio.h>
#include <string.h>

#include "url.h"
#include "text.h"

static int failures, checks;

#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static const char *parsed(const char *in)
{
    static char buf[URL_PATH_MAX + 300];
    Url u;
    if (url_parse(in, &u) != 0)
        return "(error)";
    url_format(&u, buf, sizeof(buf));
    return buf;
}

static const char *resolved(const char *base, const char *ref)
{
    static char buf[URL_PATH_MAX + 300];
    Url b, u;
    if (url_parse(base, &b) != 0 || url_resolve(&b, ref, &u) != 0)
        return "(error)";
    url_format(&u, buf, sizeof(buf));
    return buf;
}

static const char *normalized(const char *in)
{
    static char buf[256];
    long n = (long)strlen(in);
    memcpy(buf, in, (size_t)n + 1);
    text_normalize(buf, n);
    return buf;
}

int main(void)
{
    /* url_parse */
    CHECK_STR(parsed("example.com"), "http://example.com/");
    CHECK_STR(parsed("  Example.COM/Path  "), "http://example.com/Path");
    CHECK_STR(parsed("http://aminet.net"), "http://aminet.net/");
    CHECK_STR(parsed("ftp.aminet.net/pub"), "ftp://ftp.aminet.net/pub");
    CHECK_STR(parsed("Gopher.Floodgap.com"), "gopher://gopher.floodgap.com/");
    CHECK_STR(parsed("gopher://h:7070/1/x"), "gopher://h:7070/1/x");
    CHECK_STR(parsed("gopher://h:70/0/a"), "gopher://h/0/a");
    CHECK_STR(parsed("ftp://ftp.example.org:2121/"), "ftp://ftp.example.org:2121/");
    CHECK_STR(parsed("ftp://me:secret@Host.org/x"), "ftp://me:secret@host.org/x");
    CHECK_STR(parsed("ftp://anon@host.org"), "ftp://anon@host.org/");
    CHECK_STR(parsed("ftpsite.com"), "http://ftpsite.com/");
    CHECK_STR(parsed("http://host/a@b"), "http://host/a@b");
    CHECK_STR(resolved("ftp://me:pw@h/pub/", "x.lha"), "ftp://me:pw@h/pub/x.lha");
    CHECK_STR(parsed("HTTP://host:8080/a?b=1#frag"), "http://host:8080/a?b=1");
    CHECK_STR(parsed("http://host:80/x"), "http://host/x");
    CHECK_STR(parsed("https://secure.example/"), "https://secure.example/");
    CHECK_STR(parsed("host?q=1"), "http://host/?q=1");
    CHECK_STR(parsed(""), "(error)");
    CHECK_STR(parsed("http://"), "(error)");
    CHECK_STR(parsed("http://host:99999/"), "(error)");
    CHECK_STR(parsed("http://host:/"), "(error)");

    /* url_resolve */
    CHECK_STR(resolved("http://a.com/dir/page.html", "other.html"), "http://a.com/dir/other.html");
    CHECK_STR(resolved("http://a.com/dir/page.html", "/root.html"), "http://a.com/root.html");
    CHECK_STR(resolved("http://a.com/dir/page.html", "//b.com/x"), "http://b.com/x");
    CHECK_STR(resolved("http://a.com/dir/page.html", "https://c.com/"), "https://c.com/");
    CHECK_STR(resolved("http://a.com/dir/page.html?x=1", "?y=2"), "http://a.com/dir/page.html?y=2");
    CHECK_STR(resolved("http://a.com/dir/?q=a/b", "img.gif"), "http://a.com/dir/img.gif");
    CHECK_STR(resolved("http://a.com:8080/", "sub/"), "http://a.com:8080/sub/");
    CHECK_STR(resolved("http://a.com/dir/page.html", "#top"), "http://a.com/dir/page.html");
    CHECK_STR(resolved("http://a.com/", "page?next=http://x/"), "http://a.com/page?next=http://x/");

    /* text_normalize */
    CHECK_STR(normalized("a\r\nb\rc\nd"), "a\nb\nc\nd");
    CHECK_STR(normalized("tab\there"), "tab\there");                /* tabs kept for <pre> */
    CHECK_STR(normalized("caf\xc3\xa9"), "caf\xe9");               /* UTF-8 e-acute -> Latin-1 */
    CHECK_STR(normalized("caf\xe9"), "caf\xe9");                   /* already Latin-1 */
    CHECK_STR(normalized("\xe2\x80\x9cquote\xe2\x80\x9d"), "\"quote\"");
    CHECK_STR(normalized("snow\xe2\x98\x83man"), "snow?man");      /* not in Latin-1 */
    CHECK_STR(normalized("x\x85y"), "x.y");                        /* Windows-1252 ellipsis */
    CHECK_STR(normalized("\x93hi\x94"), "\"hi\"");                 /* Windows-1252 quotes */
    CHECK_STR(normalized("\xf0\x9f\x98\x80!"), "?!");              /* emoji */
    {
        char buf[8] = "ab\r\n";
        CHECK(text_normalize(buf, 4) == 3);
    }

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
