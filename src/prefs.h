#ifndef BB_PREFS_H
#define BB_PREFS_H

/* Settings, modelled on Netscape 3's General and Network Preferences.
   Stored as "key=value" lines in ENV:Walkabout.prefs (Use) and
   ENVARC:Walkabout.prefs (Save). Parsing and writing are portable and
   tested on the host. */

enum { TB_PICTURES, TB_TEXT, TB_BOTH };          /* show toolbar as */
enum { START_HOME, START_BLANK };                 /* browser starts with */
enum { VERIFY_ONCE, VERIFY_EVERY, VERIFY_NEVER }; /* check cached pages */
enum { COOKIES_ACCEPT, COOKIES_SAME_SITE, COOKIES_NEVER };

#include "helpers.h"

#define PREFS_URL_MAX  512
#define PREFS_NAME_MAX 64
#define PREFS_HOST_MAX 128

typedef struct Prefs {
    /* Appearance */
    int  toolbar;                      /* TB_ */
    int  start;                        /* START_ */
    char home[PREFS_URL_MAX];
    int  underline_links;
    /* Fonts */
    char font[PREFS_NAME_MAX];         /* proportional, e.g. "helvetica" */
    int  font_size;
    char fixed_font[PREFS_NAME_MAX];
    char bold_font[PREFS_NAME_MAX];    /* for bold text; "" = the font made bold */
    int  fixed_size;
    /* Colours, 0xRRGGBB */
    unsigned long text_color, bg_color, link_color, followed_color;
    int  always_my_colors;             /* ignore the page's colours */
    int  use_css;                      /* follow the page's style sheets */
    /* Images */
    int  auto_images;
    int  animate;                      /* play animated GIFs */
    /* Network */
    char http_proxy[PREFS_HOST_MAX];   /* empty: none */
    int  http_proxy_port;
    char secure_proxy[PREFS_HOST_MAX]; /* fetches https:// pages for us */
    int  secure_proxy_port;
    char no_proxy[PREFS_URL_MAX];      /* comma-separated hosts/domains */
    int  connections;                  /* 1-4: connections kept open for reuse */
    int  cookies;                      /* COOKIES_ */
    /* Cache */
    int  mem_cache_kb;                 /* 0: off */
    int  disk_cache_kb;                /* 0: off */
    char cache_dir[PREFS_URL_MAX];
    int  verify;                       /* VERIFY_ */

    char download_dir[PREFS_URL_MAX];  /* where Save offers to put files */
    char mail_program[PREFS_URL_MAX];  /* run for mailto: links; %s address, %u link */
    /* Helpers: "helpers=custom" then one "helper=" line each */
    Helper helpers[HELPERS_MAX];
    int  nhelpers;
} Prefs;

void prefs_defaults(Prefs *p);

/* Read "key=value" lines over the current values. Unknown keys and bad
   values are skipped. */
void prefs_parse(Prefs *p, const char *text, long len);

/* Write all settings; returns the length (truncated at outlen - 1). */
int  prefs_format(const Prefs *p, char *out, int outlen);

/* "#rrggbb" or "rrggbb" -> 0xRRGGBB; returns 0 if not valid. */
int  prefs_parse_color(const char *s, unsigned long *out);
void prefs_format_color(unsigned long c, char out[8]);

/* Should this host be fetched without the proxy? */
int  prefs_bypass_proxy(const Prefs *p, const char *host);

/* Font sizes the stock bitmap fonts come in; headings use the next sizes
   up from the chosen one, small text the next down. */
int  prefs_size_step(int size, int steps);

#endif
