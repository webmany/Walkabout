#ifndef BB_CACHE_H
#define BB_CACHE_H

/* Page and picture cache, like Netscape's: a memory cache for quick Back
   and Forward, and a disk cache that lasts between sessions. Entries keep
   the server's reply headers so pages can be checked with If-Modified-Since
   or If-None-Match. Portable C (stdio), tested on the host. */

typedef struct CacheEntry {
    struct CacheEntry *prev, *next;   /* memory cache, most recent first */
    char *url;                        /* the address asked for */
    char *final_url;                  /* after redirects */
    int   status;
    char *headers;                    /* NUL-terminated reply headers */
    long  hdr_len;
    char *body;                       /* NUL-terminated, body_len bytes */
    long  body_len;
    int   verified;                   /* fetched or checked this session */
} CacheEntry;

/* Limits in KB (0 turns that cache off) and the disk cache folder. Can be
   called again when the settings change. */
void cache_setup(long mem_kb, long disk_kb, const char *dir);

/* Find an entry. It stays valid until the next cache call. */
CacheEntry *cache_lookup(const char *url);

/* Remember a reply (status 200 only; others are ignored). */
void cache_store(const char *url, const char *final_url, int status,
                 const char *headers, long hdr_len,
                 const char *body, long body_len);

/* Can this reply be kept? (No "Cache-Control: no-store" or "no-cache".) */
int  cache_storable(const char *headers);

/* Copy a header of an entry's reply (case-insensitive name); 0 if found. */
int  cache_header(const char *headers, const char *name, char *out, int outlen);

void cache_clear_memory(void);
void cache_clear_disk(void);
long cache_memory_used(void);         /* bytes */
long cache_disk_used(void);

/* Write the disk index and free the memory cache. */
void cache_shutdown(void);

#endif
