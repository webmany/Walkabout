/* Host tests for the page cache. Run with: make test */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cache.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static const char *HDR = "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nLast-Modified: Tue, 01 Dec 2026 10:00:00 GMT\r\nETag: \"abc\"";

static void put(const char *url, const char *body)
{
    cache_store(url, url, 200, HDR, (long)strlen(HDR), body, (long)strlen(body));
}

int main(void)
{
    char dir[] = "build/test_cache_dir";
    char v[100], big[3000];
    CacheEntry *e;
    int i;

    system("rm -rf build/test_cache_dir");

    /* headers */
    CHECK(cache_header(HDR, "etag", v, sizeof(v)) == 0 && strcmp(v, "\"abc\"") == 0);
    CHECK(cache_header(HDR, "content-type", v, sizeof(v)) == 0 && strcmp(v, "text/html") == 0);
    CHECK(cache_header(HDR, "Content", v, sizeof(v)) != 0);
    CHECK(cache_storable(HDR));
    CHECK(!cache_storable("HTTP/1.0 200 OK\r\nCache-Control: private, no-store"));
    CHECK(cache_storable("HTTP/1.0 200 OK\r\nCache-Control: max-age=60"));

    /* memory and disk */
    cache_setup(16, 64, dir);
    put("http://a/", "page a");
    put("http://b/", "page b");
    e = cache_lookup("http://a/");
    CHECK(e && strcmp(e->body, "page a") == 0 && e->verified && e->status == 200);
    CHECK(cache_lookup("http://c/") == NULL);
    cache_store("http://r/", "http://r/", 404, HDR, 5, "x", 1);
    CHECK(cache_lookup("http://r/") == NULL);          /* only 200 replies */
    put("http://a/", "page a v2");                     /* replaces */
    e = cache_lookup("http://a/");
    CHECK(e && strcmp(e->body, "page a v2") == 0);

    /* survives a restart through the disk cache, unverified */
    cache_shutdown();
    cache_setup(16, 64, dir);
    CHECK(cache_memory_used() == 0 && cache_disk_used() > 0);
    e = cache_lookup("http://b/");
    CHECK(e && strcmp(e->body, "page b") == 0 && !e->verified);
    CHECK(e && cache_header(e->headers, "ETag", v, sizeof(v)) == 0);
    e = cache_lookup("http://a/");
    CHECK(e && strcmp(e->body, "page a v2") == 0);

    /* memory limit: old entries drop out of memory but stay on disk */
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    for (i = 0; i < 10; i++) {
        char u[40];
        sprintf(u, "http://big/%d", i);
        put(u, big);
    }
    CHECK(cache_memory_used() <= 16 * 1024 + 4000);
    e = cache_lookup("http://big/0");
    CHECK(e && e->body_len == (long)strlen(big));

    /* disk limit: the oldest files go */
    for (i = 10; i < 40; i++) {
        char u[40];
        sprintf(u, "http://big/%d", i);
        put(u, big);
    }
    CHECK(cache_disk_used() <= 64 * 1024);
    cache_clear_memory();
    CHECK(cache_lookup("http://big/39") != NULL);
    cache_clear_memory();
    CHECK(cache_lookup("http://big/10") == NULL);

    /* clearing */
    cache_clear_disk();
    cache_clear_memory();
    CHECK(cache_disk_used() == 0 && cache_lookup("http://big/39") == NULL);

    /* memory only, disk off */
    cache_setup(16, 0, dir);
    put("http://m/", "mem");
    CHECK(cache_lookup("http://m/") != NULL);
    cache_setup(0, 0, dir);
    CHECK(cache_lookup("http://m/") == NULL);
    put("http://m/", "mem");
    CHECK(cache_lookup("http://m/") == NULL);
    cache_shutdown();

    printf("cache: %d checks, %d failed\n", checks, failures);
    system("rm -rf build/test_cache_dir");
    return failures != 0;
}
