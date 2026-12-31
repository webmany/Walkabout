/* The parts of FTP that don't need the network: reading replies, the
   PASV answer, directory listings and file types. Portable and
   host-tested; net.c does the talking. */
#ifndef WA_FTP_H
#define WA_FTP_H

/* If buf holds a whole reply (one "123 text" line, or "123-" lines up to
   a "123 " line), returns its length and sets *code; else returns 0.
   'text' gets the reply's last line without the code (may be NULL). */
long ftp_reply_end(const char *buf, long len, int *code, char *text, int textlen);

/* "227 Entering Passive Mode (h1,h2,h3,h4,p1,p2)": the port. Returns 0. */
int  ftp_parse_pasv(const char *reply, unsigned char ip[4], int *port);

/* A LIST reply (Unix "ls -l" or DOS style) as an HTML page for directory
   'path' on 'host'. Returns a malloc'd NUL-terminated page or NULL. */
char *ftp_listing_html(const char *list, long len, const char *host, const char *path, long *outlen);

/* A Content-Type for a file, from its name. */
const char *ftp_guess_type(const char *path);

/* Undo %XX escapes in an address path into out ("" on overflow). */
void ftp_unescape(const char *in, char *out, int outlen);

#endif
