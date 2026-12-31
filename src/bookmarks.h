#ifndef WA_BOOKMARKS_H
#define WA_BOOKMARKS_H

/* Bookmarks, kept in Netscape's bookmark file format (an HTML page of
   <DT><A HREF="...">title</A> lines), so the file can be shared with
   other browsers and viewed as a page. Portable, tested on the host. */

#define BM_TITLE_MAX 128
#define BM_URL_MAX   512

typedef struct {
    char title[BM_TITLE_MAX];
    char url[BM_URL_MAX];
} Bookmark;

typedef struct {
    Bookmark *items;
    int n, cap;
} Bookmarks;

void bm_init(Bookmarks *b);
void bm_free(Bookmarks *b);

/* Read the links from a bookmark file (any HTML with <A HREF> works). */
void bm_parse(Bookmarks *b, const char *text, long len);

/* Write the file; returns a malloc'd NUL-terminated string. */
char *bm_format(const Bookmarks *b);

/* Add at the end (an empty title uses the address). 0 on success, 1 if
   that address is already there, -1 if out of memory. */
int  bm_add(Bookmarks *b, const char *title, const char *url);
void bm_remove(Bookmarks *b, int i);
void bm_move(Bookmarks *b, int i, int delta);    /* up (-1) or down (+1) */

/* The bookmarks as a page for about:bookmarks, with Remove / Up / Down
   links (about:bookmarks?remove=N etc). malloc'd. */
char *bm_page(const Bookmarks *b);

#endif
