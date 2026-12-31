/* Host tests for the cookie jar. Run with: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cookies.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)


#define NOW 1800000000L      /* 2027-01-15 */

int main(void)
{
    CookieJar j;
    char h[512];
    char *txt;
    long len;

    /* dates */
    CHECK(cookies_parse_date("Sun, 06 Nov 1994 08:49:37 GMT") == 784111777L);
    CHECK(cookies_parse_date("Sunday, 06-Nov-94 08:49:37 GMT") == 784111777L);
    CHECK(cookies_parse_date("Sun Nov  6 08:49:37 1994") == 784111777L);
    CHECK(cookies_parse_date("Thu, 01 Jan 1970 00:00:00 GMT") == 0);
    CHECK(cookies_parse_date("nonsense") == -1);

    cookies_init(&j);
    /* host-only, default path from /shop/cart.php is /shop */
    CHECK(cookies_set(&j, "Www.Example.com", "/shop/cart.php?x=1", 0, "id=42", NOW) == 1);
    CHECK(cookies_header(&j, "www.example.com", "/shop/item", 0, NOW, h, sizeof(h)) > 0);
    CHECK_STR(h, "id=42");
    CHECK(cookies_header(&j, "www.example.com", "/", 0, NOW, h, sizeof(h)) == 0);
    CHECK(cookies_header(&j, "www.example.com", "/shopping", 0, NOW, h, sizeof(h)) == 0);
    CHECK(cookies_header(&j, "a.www.example.com", "/shop/", 0, NOW, h, sizeof(h)) == 0);

    /* Domain= covers subdomains; a longer path comes first */
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "site = yes ; Domain=.example.com; Path=/", NOW) == 1);
    CHECK(cookies_header(&j, "news.example.com", "/", 0, NOW, h, sizeof(h)) > 0);
    CHECK_STR(h, "site=yes");
    cookies_header(&j, "www.example.com", "/shop/x", 0, NOW, h, sizeof(h));
    CHECK_STR(h, "id=42; site=yes");

    /* refused: another site's domain, a top-level domain, secure over http */
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "x=1; domain=other.com", NOW) == 0);
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "x=1; domain=com", NOW) == 0);
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "x=1; secure", NOW) == 0);
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "novalue", NOW) == 0);
    CHECK(cookies_set(&j, "www.example.com", "/", 1, "s=1; Secure; Path=/", NOW) == 1);
    cookies_header(&j, "www.example.com", "/", 0, NOW, h, sizeof(h));
    CHECK_STR(h, "site=yes");
    cookies_header(&j, "www.example.com", "/", 1, NOW, h, sizeof(h));
    CHECK_STR(h, "site=yes; s=1");

    /* replacing, Max-Age and Expires, deleting */
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "site=no; domain=example.com; path=/; max-age=3600", NOW) == 1);
    cookies_header(&j, "x.example.com", "/", 0, NOW, h, sizeof(h));
    CHECK_STR(h, "site=no");
    CHECK(cookies_header(&j, "x.example.com", "/", 0, NOW + 3601, h, sizeof(h)) == 0);
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "keep=1; Path=/; Expires=Fri, 01 Jan 2038 00:00:00 GMT", NOW) == 1);
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "keep=gone; Path=/; Expires=Thu, 01 Jan 1970 00:00:01 GMT", NOW) == 1);
    cookies_header(&j, "www.example.com", "/", 0, NOW, h, sizeof(h));
    CHECK(strstr(h, "keep") == NULL);
    CHECK(cookies_set(&j, "www.example.com", "/", 0, "keep=1; Path=/; Max-Age=86400", NOW) == 1);

    /* cookies.txt: session cookies aren't written */
    j.changed = 0;
    txt = cookies_format(&j, NOW, &len);
    CHECK(txt && strstr(txt, "www.example.com\tFALSE\t/\tFALSE\t1800086400\tkeep\t1\n") != NULL);
    CHECK(txt && strstr(txt, "id\t42") == NULL);
    {
        CookieJar k;
        cookies_init(&k);
        cookies_parse(&k, txt, len, NOW);
        CHECK(k.n == 1);
        cookies_header(&k, "www.example.com", "/a", 0, NOW, h, sizeof(h));
        CHECK_STR(h, "keep=1");
        cookies_free(&k);
        cookies_init(&k);
        cookies_parse(&k, txt, len, NOW + 90000);  /* expired by then */
        CHECK(k.n == 0);
        cookies_parse(&k, ".example.org\tTRUE\t/\tTRUE\t1900000000\tsid\tabc\r\n#x\n", 46, NOW);
        CHECK(k.n == 1 && !k.c[0].host_only && k.c[0].secure);
        cookies_header(&k, "a.example.org", "/", 1, NOW, h, sizeof(h));
        CHECK_STR(h, "sid=abc");
        cookies_free(&k);
    }
    free(txt);

    /* IP addresses get host-only cookies */
    CHECK(cookies_set(&j, "127.0.0.1", "/", 0, "ip=1", NOW) == 1);
    CHECK(cookies_header(&j, "127.0.0.1", "/", 0, NOW, h, sizeof(h)) > 0);
    CHECK(cookies_header(&j, "1.127.0.0.1", "/", 0, NOW, h, sizeof(h)) == 0);

    /* per-host limit */
    {
        int i, n = 0;
        char c[32];
        for (i = 0; i < COOKIES_PER_HOST + 5; i++) {
            snprintf(c, sizeof(c), "c%d=%d", i, i);
            cookies_set(&j, "many.test", "/", 0, c, NOW);
        }
        for (i = 0; i < j.n; i++)
            n += strcmp(j.c[i].domain, "many.test") == 0;
        CHECK(n == COOKIES_PER_HOST);
    }

    /* same site */
    CHECK(cookies_same_site("www.example.com", "img.example.com"));
    CHECK(cookies_same_site("example.com", "WWW.EXAMPLE.COM"));
    CHECK(!cookies_same_site("example.com", "ads.com"));
    CHECK(cookies_same_site("a.bbc.co.uk", "bbc.co.uk"));
    CHECK(!cookies_same_site("bbc.co.uk", "itv.co.uk"));
    CHECK(!cookies_same_site("127.0.0.1", "127.0.0.2"));

    cookies_free(&j);
    printf("cookies: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
