#ifndef BB_HELPERS_H
#define BB_HELPERS_H

/* Helpers, like Netscape's: what to do with each kind of file - let
   Walkabout handle it, save it, or open it in another program. Matched
   by file name extension first, then by MIME type (a star after the slash,
   as in audio/ and a star, matches any audio). Portable, tested on the host. */

#define HELPERS_MAX      16
#define HELPER_TYPE_MAX  48
#define HELPER_EXTS_MAX  48
#define HELPER_PROG_MAX  200

enum { HELP_BUILTIN, HELP_SAVE, HELP_OPEN };

typedef struct Helper {
    char type[HELPER_TYPE_MAX];        /* "audio/x-mod", audio/ and a star, or "" */
    char exts[HELPER_EXTS_MAX];        /* "mod med", space-separated */
    int  action;                       /* HELP_ */
    char program[HELPER_PROG_MAX];     /* HELP_OPEN: %s is the file */
} Helper;

/* The ones Walkabout starts with. Returns how many. */
int  helpers_defaults(Helper *h);

/* One helper as stored in the preferences: "type;exts;action;program",
   action being builtin, save or open. Returns 0, or -1 if not valid. */
int  helper_parse(const char *s, Helper *h);
void helper_format(const Helper *h, char *out, int outlen);

/* The helper for a file of this Content-Type (parameters ignored) and
   name, or -1. */
int  helper_match(const Helper *h, int n, const char *type, const char *name);

/* The command to run: 'program' with %s replaced by the quoted file
   name, or the file name added at the end. Returns 0, -1 if too long. */
int  helper_command(const char *program, const char *path, char *out, int outlen);

#endif
