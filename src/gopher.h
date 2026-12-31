#ifndef BB_GOPHER_H
#define BB_GOPHER_H

/* Gopher (RFC 1436) pieces that need no network: working out what to
   ask for from a gopher:// address, and turning a menu into a page.
   Portable, tested on the host. */

/* From the path of gopher://host/<path>: the item type (the first
   character, '1' for a menu when there is none) and the selector to send,
   %-escapes decoded. For a search (type 7) the address's ?query, or a
   form's "?search=words", becomes the selector + TAB + the words.
   Returns the type, or 0 if the selector doesn't fit. */
int gopher_request(const char *path, char *selector, int sellen);

/* The Content-Type to show an item of this type as ("text/html" for
   menus and searches, which become pages). */
const char *gopher_type(int type, const char *selector);

/* Text items end with a line holding "."; lines starting ".." stand for
   ".". Undo that in place and return the new length. */
long gopher_text_end(char *text, long len);

/* A menu as an HTML page (malloc'd, NUL-terminated, length in *outlen).
   'host', 'port' and 'selector' say which menu it is, for the title.
   NULL if out of memory. */
char *gopher_menu_html(const char *menu, long len, const char *host, int port,
                       const char *selector, long *outlen);

/* The page a search item opens before anything is typed: a box whose
   form goes to 'address' with ?search=words. NULL if out of memory. */
char *gopher_search_html(const char *address, long *outlen);

#endif
