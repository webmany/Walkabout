#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__amigaos__) || defined(AMIGA)
#include <proto/dos.h>
static void make_dir(const char *path)
{
    BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (!lock)
        lock = CreateDir((CONST_STRPTR)path);
    if (lock)
        UnLock(lock);
}
#else
#include <sys/stat.h>
static void make_dir(const char *path)
{
    mkdir(path, 0755);
}
#endif

#include "cache.h"

#define PATH_MAX_LEN 600
#define INDEX_FLUSH  20               /* rewrite the index every n changes */

typedef struct {
    unsigned long hash;
    long size;
    unsigned long use;                /* higher = used more recently */
} DiskItem;

static CacheEntry *head, *tail;
static long mem_limit, mem_used;
static long disk_limit, disk_used;
static char dir[PATH_MAX_LEN];
static DiskItem *items;
static int nitems, items_cap, changes;
static unsigned long use_counter;
static int index_loaded;

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static unsigned long hash_url(const char *s)
{
    unsigned long h = 2166136261UL;   /* FNV-1a */
    while (*s) {
        h ^= (unsigned char)*s++;
        h = (h * 16777619UL) & 0xFFFFFFFFUL;
    }
    return h;
}

static void path_for(char *out, const char *name)
{
    size_t n = strlen(dir);
    const char *sep = n && (dir[n - 1] == ':' || dir[n - 1] == '/') ? "" : "/";
    snprintf(out, PATH_MAX_LEN, "%s%s%s", dir, sep, name);
}

static void file_for(char *out, unsigned long h)
{
    char name[16];
    snprintf(name, sizeof(name), "%08lx", h);
    path_for(out, name);
}

/* ------------------------------------------------------------------ */
/* Headers                                                             */

int cache_header(const char *headers, const char *name, char *out, int outlen)
{
    const char *p = headers;
    size_t nl = strlen(name);
    if (!headers)
        return -1;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t i;
        if (!eol)
            eol = p + strlen(p);
        for (i = 0; i < nl && p + i < eol && lower((unsigned char)p[i]) == lower((unsigned char)name[i]); i++)
            ;
        if (i == nl && p[nl] == ':') {
            const char *v = p + nl + 1;
            const char *e = eol;
            int n;
            while (v < e && (*v == ' ' || *v == '\t'))
                v++;
            while (e > v && (e[-1] == '\r' || e[-1] == ' '))
                e--;
            n = (int)(e - v);
            if (n > outlen - 1)
                n = outlen - 1;
            memcpy(out, v, (size_t)n);
            out[n] = '\0';
            return 0;
        }
        p = *eol ? eol + 1 : eol;
    }
    return -1;
}

int cache_storable(const char *headers)
{
    char v[200];
    int i;
    if (cache_header(headers, "Cache-Control", v, sizeof(v)) != 0)
        return 1;
    for (i = 0; v[i]; i++)
        v[i] = (char)lower((unsigned char)v[i]);
    return !strstr(v, "no-store") && !strstr(v, "no-cache") && !strstr(v, "private");
}

/* ------------------------------------------------------------------ */
/* Memory cache                                                        */

static long entry_size(const CacheEntry *e)
{
    return e->hdr_len + e->body_len + (long)strlen(e->url) + (long)strlen(e->final_url) + 64;
}

static void unlink_entry(CacheEntry *e)
{
    if (e->prev) e->prev->next = e->next; else head = e->next;
    if (e->next) e->next->prev = e->prev; else tail = e->prev;
    e->prev = e->next = NULL;
}

static void free_entry(CacheEntry *e)
{
    unlink_entry(e);
    mem_used -= entry_size(e);
    free(e->url);
    free(e->final_url);
    free(e->headers);
    free(e->body);
    free(e);
}

static void push_front(CacheEntry *e)
{
    e->prev = NULL;
    e->next = head;
    if (head) head->prev = e; else tail = e;
    head = e;
}

/* Drop the oldest entries until under the limit. The newest one stays even
   if alone it is over the limit, because the caller is about to use it. */
static void trim_memory(void)
{
    while (tail && tail != head && mem_used > mem_limit)
        free_entry(tail);
}

static CacheEntry *find_memory(const char *url)
{
    CacheEntry *e;
    for (e = head; e; e = e->next)
        if (strcmp(e->url, url) == 0)
            return e;
    return NULL;
}

static char *dup_bytes(const char *s, long n)
{
    char *d = malloc((size_t)n + 1);
    if (d) {
        if (n)
            memcpy(d, s, (size_t)n);
        d[n] = '\0';
    }
    return d;
}

static CacheEntry *new_entry(const char *url, const char *final_url, int status,
                             const char *headers, long hdr_len, const char *body, long body_len)
{
    CacheEntry *e = calloc(1, sizeof(*e));
    if (!e)
        return NULL;
    e->url = dup_bytes(url, (long)strlen(url));
    e->final_url = dup_bytes(final_url, (long)strlen(final_url));
    e->headers = dup_bytes(headers, hdr_len);
    e->body = dup_bytes(body, body_len);
    if (!e->url || !e->final_url || !e->headers || !e->body) {
        free(e->url); free(e->final_url); free(e->headers); free(e->body); free(e);
        return NULL;
    }
    e->status = status;
    e->hdr_len = hdr_len;
    e->body_len = body_len;
    mem_used += entry_size(e);
    push_front(e);
    return e;
}

void cache_clear_memory(void)
{
    while (head)
        free_entry(head);
    mem_used = 0;
}

long cache_memory_used(void)
{
    return mem_used;
}

/* ------------------------------------------------------------------ */
/* Disk cache                                                          */

static int find_item(unsigned long h)
{
    int i;
    for (i = 0; i < nitems; i++)
        if (items[i].hash == h)
            return i;
    return -1;
}

static void set_item(unsigned long h, long size)
{
    int i = find_item(h);
    if (i < 0) {
        if (nitems == items_cap) {
            int cap = items_cap ? items_cap * 2 : 64;
            DiskItem *ni = realloc(items, (size_t)cap * sizeof(DiskItem));
            if (!ni)
                return;
            items = ni;
            items_cap = cap;
        }
        i = nitems++;
        items[i].hash = h;
        items[i].size = 0;
    }
    disk_used += size - items[i].size;
    items[i].size = size;
    items[i].use = ++use_counter;
    changes++;
}

static void remove_item(int i)
{
    char path[PATH_MAX_LEN];
    file_for(path, items[i].hash);
    remove(path);
    disk_used -= items[i].size;
    items[i] = items[--nitems];
    changes++;
}

static void write_index(void)
{
    char path[PATH_MAX_LEN];
    FILE *f;
    int i;
    if (!index_loaded || !dir[0])
        return;
    path_for(path, "index");
    f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "BBCACHE 1 %lu\n", use_counter);
    for (i = 0; i < nitems; i++)
        fprintf(f, "%08lx %ld %lu\n", items[i].hash, items[i].size, items[i].use);
    fclose(f);
    changes = 0;
}

static void load_index(void)
{
    char path[PATH_MAX_LEN], line[100];
    FILE *f;
    nitems = 0;
    disk_used = 0;
    use_counter = 0;
    index_loaded = 1;
    path_for(path, "index");
    f = fopen(path, "r");
    if (!f)
        return;
    if (fgets(line, sizeof(line), f) && sscanf(line, "BBCACHE 1 %lu", &use_counter) == 1) {
        while (fgets(line, sizeof(line), f)) {
            unsigned long h, use;
            long size;
            if (sscanf(line, "%lx %ld %lu", &h, &size, &use) == 3 && size >= 0) {
                set_item(h, size);
                items[nitems - 1].use = use;
            }
        }
    }
    fclose(f);
    changes = 0;
}

static void trim_disk(long room)
{
    while (nitems > 0 && disk_used + room > disk_limit) {
        int i, oldest = 0;
        for (i = 1; i < nitems; i++)
            if (items[i].use < items[oldest].use)
                oldest = i;
        remove_item(oldest);
    }
}

static void write_disk(const CacheEntry *e)
{
    char path[PATH_MAX_LEN];
    unsigned long h = hash_url(e->url);
    long size = e->hdr_len + e->body_len + (long)strlen(e->url) + (long)strlen(e->final_url) + 40;
    FILE *f;
    int i;

    if (size > disk_limit / 2)            /* one huge file shouldn't empty the cache */
        return;
    if ((i = find_item(h)) >= 0)
        remove_item(i);
    trim_disk(size);
    file_for(path, h);
    f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "BBC1\n%s\n%s\n%d\n%ld %ld\n", e->url, e->final_url, e->status, e->hdr_len, e->body_len);
    if (fwrite(e->headers, 1, (size_t)e->hdr_len, f) != (size_t)e->hdr_len ||
        fwrite(e->body, 1, (size_t)e->body_len, f) != (size_t)e->body_len) {
        fclose(f);
        remove(path);
        return;
    }
    if (fclose(f) != 0) {
        remove(path);
        return;
    }
    set_item(h, size);
    if (changes >= INDEX_FLUSH)
        write_index();
}

static int read_line(FILE *f, char *out, int outlen)
{
    int c, n = 0;
    while ((c = fgetc(f)) != EOF && c != '\n')
        if (n < outlen - 1)
            out[n++] = (char)c;
    out[n] = '\0';
    return c == EOF && n == 0 ? -1 : 0;
}

static CacheEntry *read_disk(const char *url)
{
    static char line_url[2048], line_final[2048];
    char path[PATH_MAX_LEN], line[64];
    unsigned long h = hash_url(url);
    long hl, bl;
    int status;
    char *hdr = NULL, *body = NULL;
    CacheEntry *e = NULL;
    FILE *f;

    file_for(path, h);
    f = fopen(path, "rb");
    if (!f)
        return NULL;
    if (read_line(f, line, sizeof(line)) != 0 || strcmp(line, "BBC1") != 0 ||
        read_line(f, line_url, sizeof(line_url)) != 0 || strcmp(line_url, url) != 0 ||
        read_line(f, line_final, sizeof(line_final)) != 0 ||
        read_line(f, line, sizeof(line)) != 0 || sscanf(line, "%d", &status) != 1 ||
        read_line(f, line, sizeof(line)) != 0 || sscanf(line, "%ld %ld", &hl, &bl) != 2 ||
        hl < 0 || bl < 0 || hl > 65536 || bl > 16L * 1024 * 1024)
        goto done;
    hdr = malloc((size_t)hl + 1);
    body = malloc((size_t)bl + 1);
    if (!hdr || !body || fread(hdr, 1, (size_t)hl, f) != (size_t)hl || fread(body, 1, (size_t)bl, f) != (size_t)bl)
        goto done;
    hdr[hl] = body[bl] = '\0';
    e = new_entry(url, line_final, status, hdr, hl, body, bl);
    if (e) {
        int i = find_item(h);
        if (i >= 0)
            items[i].use = ++use_counter;
        else
            set_item(h, hl + bl + (long)strlen(url) + (long)strlen(line_final) + 40);
    }
done:
    fclose(f);
    free(hdr);
    free(body);
    return e;
}

void cache_clear_disk(void)
{
    char path[PATH_MAX_LEN];
    if (!dir[0])
        return;
    while (nitems > 0)
        remove_item(nitems - 1);
    disk_used = 0;
    path_for(path, "index");
    remove(path);
    changes = 0;
}

long cache_disk_used(void)
{
    return disk_used;
}

/* ------------------------------------------------------------------ */

void cache_setup(long mem_kb, long disk_kb, const char *d)
{
    mem_limit = mem_kb * 1024;
    trim_memory();
    if (mem_limit == 0)
        cache_clear_memory();

    if (strcmp(d ? d : "", dir) != 0 || (disk_kb > 0) != (disk_limit > 0)) {
        write_index();
        nitems = 0;
        disk_used = 0;
        index_loaded = 0;
        snprintf(dir, sizeof(dir), "%s", disk_kb > 0 && d ? d : "");
        if (dir[0]) {
            make_dir(dir);
            load_index();
        }
    }
    disk_limit = dir[0] ? disk_kb * 1024 : 0;
    if (dir[0])
        trim_disk(0);
}

CacheEntry *cache_lookup(const char *url)
{
    CacheEntry *e = find_memory(url);
    if (e) {
        int i = disk_limit > 0 ? find_item(hash_url(url)) : -1;
        if (i >= 0)
            items[i].use = ++use_counter;   /* keep it on disk longer too */
        unlink_entry(e);
        push_front(e);
        return e;
    }
    if (disk_limit > 0 && (e = read_disk(url)) != NULL)
        trim_memory();
    return e;
}

void cache_store(const char *url, const char *final_url, int status,
                 const char *headers, long hdr_len,
                 const char *body, long body_len)
{
    CacheEntry *e;
    if (status != 200 || (mem_limit == 0 && disk_limit == 0))
        return;
    if ((e = find_memory(url)) != NULL)
        free_entry(e);
    e = new_entry(url, final_url, status, headers, hdr_len, body, body_len);
    if (!e)
        return;
    e->verified = 1;
    if (disk_limit > 0)
        write_disk(e);
    if (mem_limit == 0) {
        free_entry(e);
        return;
    }
    trim_memory();
}

void cache_shutdown(void)
{
    write_index();
    cache_clear_memory();
    free(items);
    items = NULL;
    nitems = items_cap = 0;
    dir[0] = '\0';
    index_loaded = 0;
    disk_limit = 0;
}
