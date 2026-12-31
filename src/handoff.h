/* Things Walkabout hands to the rest of the Amiga: names for saved files
   and the command that starts a mail program. Portable, host-tested. */
#ifndef WA_HANDOFF_H
#define WA_HANDOFF_H

/* A file name to offer when saving 'url': the Content-Disposition
   filename if there is one (disposition may be NULL), else the last part
   of the path, else "index.html". Characters AmigaDOS can't take are
   replaced, and long names are shortened, keeping the extension. */
void suggest_filename(const char *url, const char *disposition, char *out, int outlen);

/* Is this Content-Disposition "attachment" (save rather than show)? */
int  disposition_is_attachment(const char *disposition);

/* The address of a mailto: link ("" if none). Returns 0 if it is safe to
   put in a command line (letters, digits and @ . _ + - only, commas
   between several), -1 if not. */
int  mailto_address(const char *url, char *out, int outlen);

/* The command to run for a mailto: link: 'fmt' with %s replaced by the
   address and %u by the whole link (quoted, unsafe characters escaped).
   With no %s or %u the address is added at the end. Returns 0, or -1 if
   it doesn't fit. */
int  mail_command(const char *fmt, const char *url, const char *address, char *out, int outlen);

/* The command to start the mail program with no address (File > Send
   Mail): 'fmt' without its "MAILTO %s", %s or %u. */
void mail_command_plain(const char *fmt, char *out, int outlen);

/* The "Mail program" setting for a mail program chosen as a file: YAM
   and SimpleMail are given their MAILTO argument, others just the
   address. Paths with spaces are quoted. */
void mail_command_for(const char *path, char *out, int outlen);

#endif
