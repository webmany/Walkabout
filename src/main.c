/* Walkabout - a web browser for AmigaOS 3.2
 *
 * The window follows the layout of mid-90s browsers: an icon toolbar, a
 * Location bar, a pulser (a W with meteors behind it) in the top-right,
 * the page, and a status bar with a progress meter.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/icclass.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>

#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/button.h>
#include <gadgets/string.h>
#include <gadgets/space.h>
#include <gadgets/scroller.h>
#include <gadgets/fuelgauge.h>
#include <images/label.h>

#include <proto/window.h>
#include <proto/layout.h>
#include <proto/button.h>
#include <proto/string.h>
#include <proto/space.h>
#include <proto/scroller.h>
#include <proto/fuelgauge.h>
#include <proto/label.h>

#include <reaction/reaction_macros.h>
#include <clib/alib_protos.h>

#include "net.h"
#include "url.h"
#include "html.h"
#include "page.h"
#include "pulse.h"
#include "icons.h"
#include "icons_data.h"
#include "prefs.h"
#include "prefswin.h"
#include "cache.h"
#include "print.h"
#include "findwin.h"
#include "bookmarks.h"
#include "cookies.h"
#include "handoff.h"
#include "helpers.h"
#include "tls.h"
#include "imgsize.h"
#include "text.h"
#include <proto/locale.h>
#include <rexx/storage.h>
#include <rexx/errors.h>
#include <proto/rexxsyslib.h>
#include <workbench/workbench.h>
#include <proto/asl.h>
#include <libraries/asl.h>
#include <devices/clipboard.h>
#include <libraries/iffparse.h>
#include <dos/dostags.h>
#include <proto/gadtools.h>
#include <proto/keymap.h>
#include <devices/inputevent.h>
#include <devices/timer.h>

#define VERSION_STR "0.11"
static const char version_tag[] __attribute__((used)) = "$VER: Walkabout " VERSION_STR " (31.12.2026)";

/* Programs started with Run get the Shell's stack (often only 4 KB).
   libnix's startup code moves us onto a stack at least this big. */
unsigned long __stack = 65536;

#define URL_MAX     2048
#define HISTORY_MAX 64
#define PULSE_SIZE  40
#define LINE_STEP   16       /* pixels per cursor key / scroller arrow */
#define PREFS_ENV    "ENV:Walkabout.prefs"
#define PREFS_ENVARC "ENVARC:Walkabout.prefs"
#define VISITED_MAX  500

/* Libraries we open ourselves. exec, dos, intuition, graphics, layers and
   utility are opened automatically by libnix. */
struct Library *WindowBase, *LayoutBase, *ButtonBase, *StringBase, *SpaceBase,
               *ScrollerBase, *FuelGaugeBase, *LabelBase, *SocketBase, *DiskfontBase,
               *DataTypesBase;

enum {
    GID_BACK = 1, GID_FORWARD, GID_HOME, GID_RELOAD, GID_IMAGES, GID_OPEN,
    GID_PRINT, GID_FIND, GID_STOP,
    GID_URL, GID_PULSE, GID_PAGE, GID_SCROLL, GID_STATUS, GID_FUEL
};

/* Toolbar: gadget ID, icon, label, starts disabled */
static const struct { ULONG id; int icon; const char *label; BOOL disabled; } tools[] = {
    { GID_BACK,    ICON_BACK,    "Back",    TRUE },
    { GID_FORWARD, ICON_FORWARD, "Forward", TRUE },
    { GID_HOME,    ICON_HOME,    "Home",    FALSE },
    { GID_RELOAD,  ICON_RELOAD,  "Reload",  FALSE },
    { GID_IMAGES,  ICON_IMAGES,  "Images",  TRUE },
    { GID_OPEN,    ICON_OPEN,    "Open",    FALSE },
    { GID_PRINT,   ICON_PRINT,   "Print",   TRUE },
    { GID_FIND,    ICON_FIND,    "Find",    TRUE },
    { GID_STOP,    ICON_STOP,    "Stop",    TRUE },
};
#define NTOOLS (sizeof(tools) / sizeof(tools[0]))


enum {
    MID_OPEN = 1, MID_RELOAD, MID_QUIT, MID_SOURCE, MID_BACK, MID_FORWARD, MID_HOME,
    MID_ABOUT, MID_AUTOIMG, MID_PREFS, MID_NETPREFS, MID_SAVEOPTS, MID_PRINT, MID_FIND, MID_FINDNEXT, MID_ADDBM, MID_VIEWBM,
    MID_SAVEAS, MID_FRAMESOURCE, MID_SENDMAIL, MID_CHOOSEMAIL, MID_NEWWIN, MID_HISTORY, MID_COPY, MID_SELALL, MID_ANIMATE,
    MID_HELPPAGE = 100, MID_WHATSNEW, MID_BM = 200
};

static struct NewMenu menus[] = {
    { NM_TITLE, (STRPTR)"File",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"New Window",           (STRPTR)"N", 0, 0, (APTR)MID_NEWWIN },
    { NM_ITEM,  (STRPTR)"Open Location...",     (STRPTR)"L", 0, 0, (APTR)MID_OPEN },
    { NM_ITEM,  (STRPTR)"Save As...",           (STRPTR)"S", 0, 0, (APTR)MID_SAVEAS },
    { NM_ITEM,  (STRPTR)"Send Mail...",         NULL, 0, 0, (APTR)MID_SENDMAIL },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Print...",             (STRPTR)"P", 0, 0, (APTR)MID_PRINT },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Quit",                 (STRPTR)"Q", 0, 0, (APTR)MID_QUIT },
    { NM_TITLE, (STRPTR)"Edit",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Copy",                 (STRPTR)"C", 0, 0, (APTR)MID_COPY },
    { NM_ITEM,  (STRPTR)"Select All",           (STRPTR)"A", 0, 0, (APTR)MID_SELALL },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Find...",              (STRPTR)"F", 0, 0, (APTR)MID_FIND },
    { NM_ITEM,  (STRPTR)"Find Again",           (STRPTR)"G", 0, 0, (APTR)MID_FINDNEXT },
    { NM_TITLE, (STRPTR)"View",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Reload",               (STRPTR)"R", 0, 0, (APTR)MID_RELOAD },
    { NM_ITEM,  (STRPTR)"Document Source",      (STRPTR)"U", CHECKIT | MENUTOGGLE, 0, (APTR)MID_SOURCE },
    { NM_ITEM,  (STRPTR)"Frame Source",         NULL, CHECKIT | MENUTOGGLE | NM_ITEMDISABLED, 0, (APTR)MID_FRAMESOURCE },
    { NM_TITLE, (STRPTR)"Go",                   NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Back",                 (STRPTR)"[", 0, 0, (APTR)MID_BACK },
    { NM_ITEM,  (STRPTR)"Forward",              (STRPTR)"]", 0, 0, (APTR)MID_FORWARD },
    { NM_ITEM,  (STRPTR)"Home",                 (STRPTR)"H", 0, 0, (APTR)MID_HOME },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"History...",           (STRPTR)"Y", 0, 0, (APTR)MID_HISTORY },
    { NM_TITLE, (STRPTR)"Options",              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"General Preferences...", NULL, 0, 0, (APTR)MID_PREFS },
    { NM_ITEM,  (STRPTR)"Network Preferences...", NULL, 0, 0, (APTR)MID_NETPREFS },
    { NM_ITEM,  (STRPTR)"Choose Mail Program...", NULL, 0, 0, (APTR)MID_CHOOSEMAIL },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Auto Load Images",     NULL, CHECKIT | MENUTOGGLE | CHECKED, 0, (APTR)MID_AUTOIMG },
    { NM_ITEM,  (STRPTR)"Animate Images",       NULL, CHECKIT | MENUTOGGLE | CHECKED, 0, (APTR)MID_ANIMATE },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Save Options",         NULL, 0, 0, (APTR)MID_SAVEOPTS },
    { NM_TITLE, (STRPTR)"Help",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Walkabout Help",       NULL, 0, 0, (APTR)MID_HELPPAGE },
    { NM_ITEM,  (STRPTR)"What's New?",          NULL, 0, 0, (APTR)MID_WHATSNEW },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"About Walkabout...", NULL, 0, 0, (APTR)MID_ABOUT },
    { NM_END,   NULL, NULL, 0, 0, NULL }
};

static Object *win_obj, *url_gad, *page_gad, *scroll_gad, *status_gad, *fuel_gad, *pulse_gad;
static Object *tool_gad[NTOOLS], *tool_img[NTOOLS];
static struct Window *win;
static struct DrawInfo *dri;
static struct Hook idcmp_hook;

static Page  page;
static BOOL  page_ok;
static Pulse pulse;
static BOOL  pulse_ok;

static char *history[HISTORY_MAX];
static int   hist_count, hist_pos = -1;
static long sel_anchor = -1, sel_first = -1, sel_last = -1;   /* selected words */
static BOOL selecting;
static char  current_url[URL_MAX];

static char save_drawer[256];   /* where the last file went */
static UWORD last_qualifier;    /* of the last mouse click */
static BOOL save_next;          /* save the next page instead of showing it */

/* A page showing just the picture at url. */
static void picture_html(const char *url, char *out, int outlen)
{
    char esc[URL_MAX * 2];
    const char *name = strrchr(url, '/'), *p;
    int n = 0;
    for (p = url; *p && n < (int)sizeof(esc) - 7; p++) {
        if (*p == '"') { strcpy(esc + n, "&quot;"); n += 6; }
        else if (*p == '<') { strcpy(esc + n, "&lt;"); n += 4; }
        else if (*p == '&') { strcpy(esc + n, "&amp;"); n += 5; }
        else esc[n++] = *p;
    }
    esc[n] = '\0';
    snprintf(out, (size_t)outlen, "<html><head><title>%s</title></head><body><img src=\"%s\"></body></html>",
             name && name[1] && !strchr(name, '<') ? name + 1 : "Picture", esc);
}

static char *source;            /* the current page as received */
static long  source_len;
static BOOL  source_is_html;
static BOOL  show_source;       /* View > Document Source */
static BOOL  show_frame_source; /* View > Frame Source */
static int   last_frame = -1;   /* the frame last clicked in */
static char *page_css;          /* the text of the page's linked style sheets */
static long  page_css_len;
static char *next_css;          /* fetched for the page about to be shown */
static long  next_css_len;

/* Frames: the pages in a frameset page's frames, and those fetched for
   the frameset page about to be shown. */
#define MAX_FRAMES 16
typedef struct {
    char  url[URL_MAX];         /* where it came from (after redirects) */
    char *src;                  /* the page, or NULL */
    long  len;
    BOOL  html;
    char *css;                  /* its linked style sheets */
    long  css_len;
    int   charset;              /* from its Content-Type (TEXT_AUTO if none) */
} FrameSrc;
/* 33 KB each, so made only for frameset pages */
static FrameSrc *frames, *next_frames;

static BOOL frames_alloc(void)
{
    if (!frames)
        frames = calloc(MAX_FRAMES, sizeof(FrameSrc));
    if (!next_frames)
        next_frames = calloc(MAX_FRAMES, sizeof(FrameSrc));
    return frames && next_frames;
}
static int nframes, next_nframes;

/* the character set of 'source', and of the next page show_content gets */
static int source_charset = TEXT_AUTO, next_charset = TEXT_AUTO;

/* The character set a response's Content-Type names, or TEXT_AUTO. */
static int resp_charset(HttpResponse *resp)
{
    char ct[100];
    if (http_header(resp, "Content-Type", ct, sizeof(ct)) != 0)
        return TEXT_AUTO;
    return text_type_charset(ct);
}

static char  status_buf[2][300];
static int   status_which;
static char  idle_status[300];  /* what the status bar says when not hovering */
static int   hover_link = -1;
static int   pressed_link = -1;
static char  title_buf[300];

static BOOL  loading, stop_requested, quit_requested;
static BOOL  loading_images;
static Prefs prefs;                       /* current settings */
static char *visited[VISITED_MAX];        /* addresses seen this session */
static int   nvisited, visited_next;
static struct TextFont *label_font;       /* screen font, for toolbar labels */
static char  progress_label[40] = "Document";

/* Navigation asked for while something is loading: loading stops, then this
   happens. */
enum { NAV_NONE, NAV_URL, NAV_HISTORY, NAV_REBUILD };
static struct { int kind; int delta; BOOL add_history; int mode; int frame; char url[URL_MAX]; } pending;

/* How to use the cache: as the settings say, as-is for Back and Forward,
   or always check with the server for Reload. */
enum { FETCH_NORMAL, FETCH_HISTORY, FETCH_RELOAD, FETCH_POST };

static BOOL  page_utf8 = TRUE;          /* forms send text as UTF-8 */
static char *post_data;                 /* body of the POST being sent */
static char program_path[512];              /* this program, for New Window */
static long post_data_len = -1;         /* its length if not a C string (multipart) */
static BOOL post_multipart;
static int page_mode = FETCH_NORMAL;      /* for the current page's images too */

static void go(const char *typed, BOOL add_history, int mode);
static void go_history(int delta);
static void load_images(void);
static void anim_kick(void);
static void handle_input(ULONG result, UWORD code);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */

static Object *tool(ULONG id)
{
    unsigned i;
    for (i = 0; i < NTOOLS; i++)
        if (tools[i].id == id)
            return tool_gad[i];
    return NULL;
}

/* The busy pointer while loading. Set on the window itself: window.class's
   WA_BusyPointer also blocks input, and then Stop can't be clicked. */
static void set_busy(BOOL on)
{
    if (!win)
        return;
    if (on)
        SetWindowPointer(win, WA_BusyPointer, TRUE, WA_PointerDelay, TRUE, TAG_END);
    else
        SetWindowPointer(win, TAG_END);
}

static BOOL gadget_box(Object *gad, struct IBox *box)
{
    struct Gadget *g = (struct Gadget *)gad;
    if (!win || !g)
        return FALSE;
    box->Left = g->LeftEdge;
    box->Top = g->TopEdge;
    box->Width = g->Width;
    box->Height = g->Height;
    return box->Width > 0 && box->Height > 0;
}

static void show_status(const char *text)
{
    char *buf;
    status_which ^= 1;
    buf = status_buf[status_which];
    snprintf(buf, sizeof(status_buf[0]), "%s", text);
    if (win)
        SetGadgetAttrs((struct Gadget *)status_gad, win, NULL, GA_Text, buf, TAG_END);
}

/* Set the resting status text (shown again after hovering over links). */
static void set_status(const char *fmt, const char *arg)
{
    snprintf(idle_status, sizeof(idle_status), fmt, arg ? arg : "");
    hover_link = -1;
    show_status(idle_status);
}

static char page_security[80];             /* the page's TLS connection, if any */

/* "Done", saying so when the page came over a checked secure connection. */
static void done_status(void)
{
    if (page_security[0] && strncmp(current_url, "https://", 8) == 0 && strstr(page_security, "NOT trusted"))
        set_status("Document: Done. Certificate NOT trusted: the connection may not be private.", NULL);
    else if (page_security[0] && strncmp(current_url, "https://", 8) == 0)
        set_status("Document: Done. Secure connection (%s).", page_security);
    else
        set_status("Document: Done.", NULL);
}

static void set_progress(long level)
{
    if (win)
        SetGadgetAttrs((struct Gadget *)fuel_gad, win, NULL, FUELGAUGE_Level, level, TAG_END);
}

static void set_title(const char *page_title)
{
    if (page_title && *page_title)
        snprintf(title_buf, sizeof(title_buf), "Walkabout - [%s]", page_title);
    else
        snprintf(title_buf, sizeof(title_buf), "Walkabout");
    SetAttrs(win_obj, WA_Title, title_buf, TAG_END);
}

static void draw_pulse(BOOL step)
{
    struct IBox box;
    if (!pulse_ok || !gadget_box(pulse_gad, &box))
        return;
    if (step)
        pulse_step(&pulse, win->RPort, box.Left, box.Top, box.Width, box.Height);
    else
        pulse_draw(&pulse, win->RPort, box.Left, box.Top, box.Width, box.Height);
}

static void update_scroller(const struct IBox *box)
{
    SetGadgetAttrs((struct Gadget *)scroll_gad, win, NULL,
                   SCROLLER_Total, page_height(&page),
                   SCROLLER_Visible, box->Height,
                   SCROLLER_Top, page.top,
                   TAG_END);
}

/* Lay out for the current size (if needed) and redraw the page. */
static void refresh_page(void)
{
    struct IBox box;
    if (!page_ok || !gadget_box(page_gad, &box))
        return;
    page_layout(&page, box.Width);
    page_scroll_to(&page, page.top, box.Height);
    update_scroller(&box);
    page_draw(&page, win, &box);
}

static void scroll_page(long top, BOOL update)
{
    struct IBox box;
    if (!page_ok || !gadget_box(page_gad, &box))
        return;
    if (page_scroll_to(&page, top, box.Height)) {
        page_draw(&page, win, &box);
        if (update)
            SetGadgetAttrs((struct Gadget *)scroll_gad, win, NULL, SCROLLER_Top, page.top, TAG_END);
    }
}

static void update_nav_buttons(void)
{
    SetGadgetAttrs((struct Gadget *)tool(GID_BACK), win, NULL, GA_Disabled, hist_pos <= 0, TAG_END);
    SetGadgetAttrs((struct Gadget *)tool(GID_FORWARD), win, NULL, GA_Disabled, hist_pos >= hist_count - 1, TAG_END);
    SetGadgetAttrs((struct Gadget *)tool(GID_STOP), win, NULL, GA_Disabled, !loading, TAG_END);
    SetGadgetAttrs((struct Gadget *)tool(GID_PRINT), win, NULL, GA_Disabled, loading || !page.doc, TAG_END);
    SetGadgetAttrs((struct Gadget *)tool(GID_FIND), win, NULL, GA_Disabled, !page.doc, TAG_END);
    {
        int i, missing = 0;
        for (i = 0; i < page_image_count(&page); i++)
            if (page_image_state(&page, i) != IMG_LOADED)
                missing++;
        SetGadgetAttrs((struct Gadget *)tool(GID_IMAGES), win, NULL,
                       GA_Disabled, loading || !missing || !SocketBase || !DataTypesBase, TAG_END);
    }
}

/* ------------------------------------------------------------------ */
/* Settings file                                                       */

static void load_prefs(void)
{
    /* The last two: settings saved under the browser's earlier name. */
    static const char *const files[] = { PREFS_ENV, PREFS_ENVARC,
                                         "ENV:BoingBrowse.prefs", "ENVARC:BoingBrowse.prefs" };
    int i;
    prefs_defaults(&prefs);
    for (i = 0; i < 4; i++) {
        BPTR fh = Open((CONST_STRPTR)files[i], MODE_OLDFILE);
        if (fh) {
            static char buf[4096];
            LONG n = Read(fh, buf, sizeof(buf) - 1);
            Close(fh);
            if (n > 0) {
                buf[n] = '\0';
                prefs_parse(&prefs, buf, n);
            }
            return;
        }
    }
}

static BOOL write_file(const char *name, const char *data, LONG len)
{
    BPTR fh = Open((CONST_STRPTR)name, MODE_NEWFILE);
    LONG n;
    if (!fh)
        return FALSE;
    n = Write(fh, (APTR)data, len);
    Close(fh);
    return n == len;
}

/* Use: ENV: only. Save: ENV: and ENVARC:, so it lasts past a reboot. */
static BOOL store_prefs(BOOL archive)
{
    static char buf[10000];
    int n = prefs_format(&prefs, buf, sizeof(buf));
    BOOL ok = write_file(PREFS_ENV, buf, n);
    if (archive)
        ok = write_file(PREFS_ENVARC, buf, n) && ok;
    return ok;
}

/* ------------------------------------------------------------------ */
/* Followed links                                                      */

static BOOL is_visited(const char *url)
{
    int i;
    for (i = 0; i < nvisited; i++)
        if (strcmp(visited[i], url) == 0)
            return TRUE;
    return FALSE;
}

static void visited_add(const char *url)
{
    char *copy;
    if (!url[0] || is_visited(url) || !(copy = strdup(url)))
        return;
    if (nvisited < VISITED_MAX) {
        visited[nvisited++] = copy;
    } else {                              /* full: replace the oldest */
        free(visited[visited_next]);
        visited[visited_next] = copy;
        visited_next = (visited_next + 1) % VISITED_MAX;
    }
}

static BOOL resolve_link(int link, char *out, int outlen);
static BOOL ci_starts(const char *s, const char *w);
static void set_menu_check(ULONG id, BOOL on);
static void set_menu_enabled(ULONG id, BOOL on);
static void done_status(void);
static LONG ask(const char *text, const char *gadgets);
static void apply_prefs(const Prefs *np, BOOL save);

static void mark_visited_links(void)
{
    static char url[URL_MAX];
    int i;
    if (!page.doc)
        return;
    for (i = 0; i < page.doc->nlinks; i++)
        if (resolve_link(i, url, sizeof(url)) && is_visited(url))
            page_mark_visited(&page, i);
}

/* Resolve an address found on the current page to an absolute one. */
static BOOL resolve_href(const char *href, char *out, int outlen)
{
    const char *base;
    Url b, u;

    if (strncmp(href, "about:", 6) == 0 || ci_starts(href, "mailto:")) {
        snprintf(out, (size_t)outlen, "%s", href);
        return TRUE;
    }
    base = page.doc ? doc_base(page.doc) : NULL;
    if ((base && url_parse(base, &b) == 0) ||
        (strncmp(current_url, "about:", 6) != 0 && url_parse(current_url, &b) == 0)) {
        if (url_resolve(&b, href, &u) != 0)
            return FALSE;
        url_format(&u, out, outlen);
        return TRUE;
    }
    /* No usable base (an about: page): absolute addresses only. */
    if (!strstr(href, "://") || url_parse(href, &u) != 0)
        return FALSE;
    url_format(&u, out, outlen);
    return TRUE;
}

static BOOL resolve_link(int link, char *out, int outlen)
{
    const char *href;
    if (!page.doc || !(href = doc_link(page.doc, link)))
        return FALSE;
    return resolve_href(href, out, outlen);
}

/* Go somewhere now, or (while loading) stop loading and go there after. */
static void navigate_mode(const char *url, BOOL add_history, int mode)
{
    if (loading) {
        pending.kind = NAV_URL;
        pending.add_history = add_history;
        pending.mode = mode;
        pending.frame = -1;
        snprintf(pending.url, sizeof(pending.url), "%s", url);
        stop_requested = TRUE;
    } else {
        go(url, add_history, mode);
    }
}

static void load_frame(int k, const char *url, int mode);

/* Load url into frame k of a frameset page (now, or after the load
   going on). */
static void navigate_frame(int k, const char *url, int mode)
{
    if (loading) {
        pending.kind = NAV_URL;
        pending.add_history = FALSE;
        pending.mode = mode;
        pending.frame = k;
        snprintf(pending.url, sizeof(pending.url), "%s", url);
        stop_requested = TRUE;
    } else {
        load_frame(k, url, mode);
    }
}

/* Where a link or form's target sends it: a frame's number, or -1 for
   the whole window. */
static int target_frame(const char *target)
{
    return target[0] == '#' && nframes > 0 ? atoi(target + 1) : -1;
}

static void navigate(const char *url, BOOL add_history)
{
    navigate_mode(url, add_history, FETCH_NORMAL);
}

static void navigate_history(int delta)
{
    if (loading) {
        pending.kind = NAV_HISTORY;
        pending.delta = delta;
        stop_requested = TRUE;
    } else {
        go_history(delta);
    }
}

/* ------------------------------------------------------------------ */
/* Built-in pages                                                      */

/* ------------------------------------------------------------------ */
/* Bookmarks and the menu strip                                        */

/* A PROGDIR: path, or without a program folder (started by a tool
   that loads it itself, such as CodeWatcher) the same name in the
   current folder, rather than a "Please insert volume PROGDIR:" requester. */
static const char *home_path(const char *p)
{
    if (!GetProgramDir() && strncasecmp(p, "PROGDIR:", 8) == 0)
        return p + 8;
    return p;
}

#define BM_FILE      "PROGDIR:Bookmarks.html"
#define BM_MENU_MAX  40                 /* bookmarks shown in the menu */
#define BM_LABEL_MAX 44

static Bookmarks bookmarks;
static BOOL page_is_error;              /* the page shown is an error message */
static struct Menu *menu_strip;
static APTR visual_info;
static char bm_labels[BM_MENU_MAX][BM_LABEL_MAX];
static char *bm_page_text;              /* about:bookmarks, malloc'd */

/* ---- Cookies, kept in Netscape's cookies.txt format ---- */

#define COOKIE_FILE "PROGDIR:Cookies.txt"
static CookieJar cookie_jar;

static void load_cookies(void)
{
    FILE *f = fopen(home_path(COOKIE_FILE), "rb");
    long len;
    char *buf;
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len > 0 && len < 2L * 1024 * 1024 && (buf = malloc((size_t)len))) {
        if (fread(buf, 1, (size_t)len, f) == (size_t)len)
            cookies_parse(&cookie_jar, buf, len, http_now());
        free(buf);
    }
    fclose(f);
    cookie_jar.changed = 0;
}

static void save_cookies(void)
{
    long len;
    char *text;
    FILE *f;
    if (!cookie_jar.changed)
        return;
    text = cookies_format(&cookie_jar, http_now(), &len);
    if (!text)
        return;
    if ((f = fopen(home_path(COOKIE_FILE), "wb"))) {
        if (fwrite(text, 1, (size_t)len, f) == (size_t)len && fclose(f) == 0)
            cookie_jar.changed = 0;
        else
            fclose(f);
    }
    free(text);
}

/* Prefs > Network > Remove All Cookies Now */
void forget_cookies(void)
{
    cookies_clear(&cookie_jar);
    save_cookies();
}

static void load_bookmarks(void)
{
    FILE *f = fopen(home_path(BM_FILE), "rb");
    long len;
    char *buf;
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len > 0 && (buf = malloc((size_t)len))) {
        if (fread(buf, 1, (size_t)len, f) == (size_t)len)
            bm_parse(&bookmarks, buf, len);
        free(buf);
    }
    fclose(f);
}

static BOOL save_bookmarks(void)
{
    char *text = bm_format(&bookmarks);
    FILE *f;
    BOOL ok = FALSE;
    if (!text)
        return FALSE;
    if ((f = fopen(home_path(BM_FILE), "wb"))) {
        ok = fwrite(text, 1, strlen(text), f) == strlen(text);
        if (fclose(f) != 0)
            ok = FALSE;
    }
    free(text);
    return ok;
}

/* The menu strip: the fixed menus with a Bookmarks menu (Add, View, then
   the bookmarks themselves) before Directory. Built again when the
   bookmarks change. */
static struct Menu *make_menus(void)
{
    static struct NewMenu nm[sizeof(menus) / sizeof(menus[0]) + BM_MENU_MAX + 8];
    const struct NewMenu *src;
    struct Menu *strip;
    int n = 0, i;

    for (src = menus; src->nm_Type != NM_END; src++) {
        if (src->nm_Type == NM_TITLE && strcmp((const char *)src->nm_Label, "Help") == 0) {
            static const struct NewMenu head[] = {
                { NM_TITLE, (STRPTR)"Bookmarks",        NULL, 0, 0, NULL },
                { NM_ITEM,  (STRPTR)"Add Bookmark",     (STRPTR)"D", 0, 0, (APTR)MID_ADDBM },
                { NM_ITEM,  (STRPTR)"View Bookmarks...", (STRPTR)"B", 0, 0, (APTR)MID_VIEWBM },
            };
            for (i = 0; i < 3; i++)
                nm[n++] = head[i];
            if (bookmarks.n) {
                struct NewMenu bar = { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL };
                nm[n++] = bar;
            }
            for (i = 0; i < bookmarks.n && i < BM_MENU_MAX; i++) {
                const char *t = bookmarks.items[i].title;
                if ((int)strlen(t) < BM_LABEL_MAX)
                    snprintf(bm_labels[i], BM_LABEL_MAX, "%s", t);
                else
                    snprintf(bm_labels[i], BM_LABEL_MAX, "%.*s...", BM_LABEL_MAX - 4, t);
                memset(&nm[n], 0, sizeof(nm[n]));
                nm[n].nm_Type = NM_ITEM;
                nm[n].nm_Label = (STRPTR)bm_labels[i];
                nm[n].nm_UserData = (APTR)(MID_BM + i);
                n++;
            }
            if (bookmarks.n > BM_MENU_MAX) {
                struct NewMenu more = { NM_ITEM, (STRPTR)"More...", NULL, 0, 0, (APTR)MID_VIEWBM };
                nm[n++] = more;
            }
        }
        nm[n] = *src;
        /* ticks follow the current settings */
        if ((ULONG)src->nm_UserData == MID_ANIMATE)
            nm[n].nm_Flags = (UWORD)((src->nm_Flags & ~CHECKED) | (prefs.animate ? CHECKED : 0));
        if ((ULONG)src->nm_UserData == MID_AUTOIMG)
            nm[n].nm_Flags = (UWORD)((src->nm_Flags & ~CHECKED) | (prefs.auto_images ? CHECKED : 0));
        if ((ULONG)src->nm_UserData == MID_SOURCE)
            nm[n].nm_Flags = (UWORD)((src->nm_Flags & ~CHECKED) | (show_source ? CHECKED : 0));
        if ((ULONG)src->nm_UserData == MID_FRAMESOURCE)
            nm[n].nm_Flags = (UWORD)((src->nm_Flags & ~(CHECKED | NM_ITEMDISABLED)) |
                                     (show_frame_source ? CHECKED : 0) | (nframes ? 0 : NM_ITEMDISABLED));
        n++;
    }
    memset(&nm[n], 0, sizeof(nm[n]));
    nm[n].nm_Type = NM_END;

    strip = CreateMenus(nm, TAG_END);
    if (strip && !LayoutMenus(strip, visual_info, GTMN_NewLookMenus, TRUE, TAG_END)) {
        FreeMenus(strip);
        strip = NULL;
    }
    return strip;
}

static void rebuild_menus(void)
{
    struct Menu *strip = make_menus();
    if (!strip || !win)
        return;                         /* keep the old one */
    ClearMenuStrip(win);
    SetAttrs(win_obj, WINDOW_MenuStrip, (ULONG)strip, TAG_END);
    if (win->MenuStrip != strip)
        SetMenuStrip(win, strip);
    if (menu_strip)
        FreeMenus(menu_strip);
    menu_strip = strip;
}

static void add_bookmark(void)
{
    int rc;
    if (!current_url[0] || strncmp(current_url, "about:", 6) == 0 || page_is_error) {
        set_status("Only web pages can be bookmarked.", NULL);
        return;
    }
    rc = bm_add(&bookmarks, page.doc && page.doc->title[0] ? page.doc->title : current_url, current_url);
    if (rc == 1) {
        set_status("This page is already in your bookmarks.", NULL);
        return;
    }
    if (rc != 0) {
        set_status("Not enough memory to add the bookmark.", NULL);
        return;
    }
    rebuild_menus();
    set_status(save_bookmarks() ? "Added \"%s\" to your bookmarks."
                                : "Added \"%s\", but couldn't save PROGDIR:Bookmarks.html.",
               bookmarks.items[bookmarks.n - 1].title);
}

/* about:bookmarks, with ?remove=N, ?up=N or ?down=N from its links. */
static const char *bookmarks_page(const char *url)
{
    const char *q = strchr(url, '?');
    if (q) {
        int i = atoi(strchr(q, '=') ? strchr(q, '=') + 1 : "-1");
        if (strncmp(q + 1, "remove=", 7) == 0)
            bm_remove(&bookmarks, i);
        else if (strncmp(q + 1, "up=", 3) == 0)
            bm_move(&bookmarks, i, -1);
        else if (strncmp(q + 1, "down=", 5) == 0)
            bm_move(&bookmarks, i, 1);
        rebuild_menus();
        if (!save_bookmarks())
            set_status("Couldn't save PROGDIR:Bookmarks.html.", NULL);
    }
    free(bm_page_text);
    bm_page_text = bm_page(&bookmarks);
    return bm_page_text ? bm_page_text : "<p>Not enough memory to show the bookmarks.</p>";
}

/* A field of a form query ("a=1&b=x%20y"), decoded. */
static void query_field(const char *q, const char *name, char *out, int outlen)
{
    size_t n = strlen(name);
    int o = 0;
    out[0] = '\0';
    while (q && *q) {
        if (strncmp(q, name, n) == 0 && q[n] == '=') {
            q += n + 1;
            while (*q && *q != '&' && o < outlen - 1) {
                if (*q == '+') {
                    out[o++] = ' ';
                    q++;
                } else if (*q == '%' && isxdigit((unsigned char)q[1]) && isxdigit((unsigned char)q[2])) {
                    char h[3] = { q[1], q[2], 0 };
                    out[o++] = (char)strtol(h, NULL, 16);
                    q += 3;
                } else {
                    out[o++] = *q++;
                }
            }
            out[o] = '\0';
            return;
        }
        q = strchr(q, '&');
        if (q)
            q++;
    }
}

/* Text made safe to put in a page. */
static void html_safe(const char *in, char *out, int outlen)
{
    int o = 0;
    for (; *in && o < outlen - 7; in++) {
        const char *e = *in == '<' ? "&lt;" : *in == '>' ? "&gt;" : *in == '&' ? "&amp;" : *in == '"' ? "&quot;" : NULL;
        if (e) {
            strcpy(out + o, e);
            o += (int)strlen(e);
        } else {
            out[o++] = *in;
        }
    }
    out[o] = '\0';
}

/* The page asking for a name and password, for a 401 reply. */
static const char *login_page(const char *url, const char *www_auth)
{
    static char page[3000];
    char realm[100] = "", safe_realm[300], safe_url[URL_MAX * 2], safe_host[300];
    const char *r = strstr(www_auth, "realm=");
    Url u;
    if (r) {
        int i = 0;
        r += 6;
        if (*r == '"')
            r++;
        while (*r && *r != '"' && i < (int)sizeof(realm) - 1)
            realm[i++] = *r++;
        realm[i] = '\0';
    }
    if (url_parse(url, &u) != 0)
        return NULL;
    html_safe(realm[0] ? realm : u.host, safe_realm, sizeof(safe_realm));
    html_safe(url, safe_url, sizeof(safe_url));
    html_safe(u.host, safe_host, sizeof(safe_host));
    snprintf(page, sizeof(page),
             "<html><head><title>Log in to %s</title></head><body>"
             "<h2>Log in to %s</h2>"
             "<p>&quot;%s&quot; needs a name and password.</p>%s"
             "<form action=\"about:login\" method=get><input type=hidden name=url value=\"%s\">"
             "<table><tr><td>Name:</td><td><input name=user size=30></td></tr>"
             "<tr><td>Password:</td><td><input type=password name=pass size=30></td></tr>"
             "<tr><td></td><td><input type=submit value=\"Log In\"></td></tr></table></form>"
             "<p>Walkabout keeps them until you quit and sends them only to %s.%s</p>"
             "</body></html>",
             safe_host, safe_host, safe_realm,
             http_has_login(u.host) ? "<p><b>That name or password wasn't accepted. Try again.</b></p>" : "",
             safe_url, safe_host,
             strcmp(u.scheme, "https") == 0 ? ""
             : " This is a plain http:// page, so they travel unprotected: anyone on the way could read them.");
    return page;
}

/* Go > History: this window's pages, newest first, the current one marked. */
static const char *history_page(void)
{
    static char *page;
    static long cap;
    long n = 0;
    int i;
    char safe[URL_MAX * 2];
    long need = 600 + (long)hist_count * (URL_MAX * 4 + 80);
    if (need > cap) {
        char *np = realloc(page, (size_t)need);
        if (!np)
            return "<p>Not enough memory to show the history.</p>";
        page = np;
        cap = need;
    }
    n += sprintf(page + n, "<html><head><title>History</title></head><body><h2>History</h2>"
                           "<p>The pages visited in this window, newest first. Back and Forward "
                           "move through this list.</p><ol>");
    for (i = hist_count - 1; i >= 0; i--) {
        if (strncmp(history[i], "about:history", 13) == 0)
            continue;
        html_safe(history[i], safe, sizeof(safe));
        n += sprintf(page + n, "<li>%s<a href=\"%s\">%s</a>%s", i == hist_pos ? "<b>" : "", safe, safe,
                     i == hist_pos ? "</b> (you were here)" : "");
    }
    sprintf(page + n, "</ol>%s</body></html>", hist_count ? "" : "<p>None yet.</p>");
    return page;
}

static const char *builtin_page(const char *url)
{
    if (strcmp(url, "about:home") == 0 || strcmp(url, "about:") == 0)
        return
            "<title>Welcome to Walkabout</title>"
            "<h1>Welcome to Walkabout</h1>"
            "<p>A web browser for <b>AmigaOS 3.2</b>, built for PiStorm and Emu68 machines.</p>"
            "<p>This version renders HTML: headings, paragraphs, <b>bold</b>, <i>italic</i>, "
            "<tt>fixed width</tt>, lists, rules, tables and links you can click. "
            "Pictures load after the text. Secure <tt>https://</tt> pages need AmiSSL 6 (free on Aminet), "
            "or a secure proxy (Options &gt; Network Preferences).</p>"
            "<p>Type an address in the Location bar and press Return, or try one of these "
            "sites made for vintage computers:</p>"
            "<ul>"
            "<li><a href=\"http://frogfind.com/\">FrogFind</a> - web search, simplified for vintage browsers"
            "<li><a href=\"http://68k.news/\">68k.news</a> - news headlines, simplified for vintage browsers"
            "<li><a href=\"http://aminet.net/\">Aminet</a> - the Amiga software archive"
            "</ul>"
            "<hr>"
            "<p>See <a href=\"about:new\">What's New</a> or <a href=\"about:help\">Help</a>.</p>";
    if (strcmp(url, "about:new") == 0)
        return
            "<title>What's New</title>"
            "<h1>What's New in Walkabout</h1>"
            "<h3>0.11</h3><ul>"
            "<li>Text first: a page's text appears straight away, with room kept for each picture "
            "(its size read from its first bytes), and the pictures fill in as they arrive"
            "<li>Animated GIFs play (Options &gt; Animate Images turns this off)"
            "<li>Downloads run in their own small window, so you can go on browsing; its close "
            "gadget cancels"
            "<li>Page layout: pictures and tables that float left or right with text beside them, "
            "CSS <tt>float</tt> and <tt>clear</tt>, flexbox rows, lists without bullets, attribute "
            "selectors, and inline frames shown as a link to their page"
            "<li>Select text by dragging, then Edit &gt; Copy; Edit &gt; Select All"
            "<li>File &gt; New Window, and Go &gt; History... to go back to any page of this session"
            "<li>Pages behind a password ask for it; forms can upload files"
            "<li>Connections to a site are kept open and reused. Network Preferences sets how "
            "many at once (1-4): fewer leaves more time for a slower Amiga"
            "<li>An ARexx port (WALKABOUT.1, .2 for a second copy): OPEN, GETURL, GETTITLE, BACK, "
            "FORWARD, HOME, RELOAD, STOP, NEWWINDOW, TOFRONT, QUIT"
            "<li>Drop a file's icon on the window to show it; <tt>file:</tt> addresses work"
            "<li>A secure page whose certificate can't be checked can be opened anyway, after asking"
            "<li>The Directory menu is gone; What's New and the help page are in the Help menu"
            "</ul>"
            "<h3>0.10</h3><ul>"
            "<li>Secure <tt>https://</tt> pages, with AmiSSL 6 installed: certificates are checked, and the status line says when a page came over a secure connection"
            "<li>Compressed (gzip) pages, so most sites arrive faster"
            "<li>Pages in other character sets: Central European, Cyrillic, Greek, Turkish, Baltic, "
            "KOI8, IBM PC and Mac. Letters the Amiga's fonts lack are shown readably: without "
            "accents, Cyrillic and Greek in Latin letters, &quot;...&quot; for an ellipsis, EUR for "
            "the euro sign, and box lines from - | +"
            "</ul>"
            "<h3>0.9</h3><ul>"
            "<li><tt>gopher://</tt> menus, text, pictures, searches and downloads"
            "<li>Helpers: choose what happens to each kind of file - let Walkabout show it, save "
            "it, or open it in another program (Options &gt; General Preferences &gt; Helpers)"
            "</ul>"
            "<h3>0.8</h3><ul>"
            "<li>Downloads: files Walkabout can't show are saved to disk as they arrive, "
            "with a file requester (Options &gt; General Preferences &gt; Apps sets the folder). "
            "Shift-click a link to save it instead of opening it; File &gt; Save As saves the page"
            "<li>Pictures on their own (a link straight to a GIF, JPEG or PNG) are shown"
            "<li>Image maps: pictures whose parts go to different places, worked out by "
            "Walkabout or (ismap) by the server"
            "<li><tt>ftp://</tt> addresses: directory listings and files, anonymously or with "
            "user:password@"
            "<li><tt>mailto:</tt> links start your mail program. Choose it the first time you "
            "click one, with Options &gt; Choose Mail Program, or on the Apps tab; File &gt; "
            "Send Mail starts it with no address"
            "<li>View &gt; Frame Source shows the HTML of the frame you last clicked in"
            "<li>Stop now works while a page is loading"
            "</ul>"
            "<h3>0.7</h3><ul>"
            "<li>Style sheets: linked sheets, <tt>&lt;style&gt;</tt> and <tt>style=</tt> set colours, "
            "backgrounds, fonts, sizes, alignment, widths and hidden parts of the page "
            "(Options &gt; General Preferences &gt; Colours turns them off)"
            "<li>Frames: a frameset page shows its frames together, side by side or one above "
            "another, and a link with a target opens in its own frame"
            "<li>Cookies, so sites can keep you signed in; kept in PROGDIR:Cookies.txt "
            "(Network Preferences: accept, only from the site you're on, or never)"
            "<li>Pages that refresh or move on by themselves (<tt>&lt;meta http-equiv=refresh&gt;</tt>)"
            "</ul>"
            "<h3>0.6</h3><ul>"
            "<li>Forms: text and password fields, check boxes, radio buttons, pop-up menus "
            "(some let you choose several), text areas that wrap, and buttons, including picture "
            "buttons. Forms are sent with GET or POST, so search sites such as FrogFind work"
            "<li>Real tables: columns sized to fit, borders, spans, cell colours and tables "
            "inside tables"
            "<li>Bookmarks: Bookmarks &gt; Add Bookmark, and View Bookmarks to sort or remove them"
            "<li>Find text on the page (Edit &gt; Find or the Find button)"
            "<li>A new logo: a W with meteors behind it"
            "</ul>"
            "<h3>0.5</h3><ul>"
            "<li>A memory and disk cache, as in Netscape: Back and Forward are instant, and pages "
            "and pictures aren't downloaded again unless they changed (Options &gt; General "
            "Preferences &gt; Cache)"
            "<li>Print the page (File &gt; Print or the Print button) on the printer chosen in "
            "Prefs/Printer"
            "</ul>"
            "<h3>0.4</h3><ul>"
            "<li>Preferences, like Netscape's: toolbar as pictures, text or both; start page and "
            "home page; underlined links; fonts and sizes; text, background, link and followed-link "
            "colours; always use my colours; auto load images; HTTP and secure proxies"
            "<li>Settings are kept in ENV:Walkabout.prefs (Use) and ENVARC: (Save)"
            "<li>Helvetica is the default font: much easier to read than Times on Amiga screens"
            "<li>Links you have followed this session show in their own colour"
            "<li><tt>https://</tt> pages through a secure proxy such as WebOne or Squid (AmiSSL came in 0.10)"
            "</ul>"
            "<h3>0.3</h3><ul>"
            "<li>Pictures: GIF, JPEG, PNG and anything else your datatypes understand, "
            "loaded after the page text, with transparency and scaling"
            "<li>Links on pictures get a border; missing pictures show their description"
            "<li>The window stays usable while loading: scroll, or click a link to go there at once"
            "<li>Options menu: Show Toolbar Text (off by default) and Auto Load Images; "
            "the Images button loads pictures by hand"
            "</ul>"
            "<h3>0.2</h3><ul>"
            "<li>HTML rendering with Times and Courier fonts: headings, paragraphs, bold, "
            "italic, underline, lists, definition lists, block quotes, preformatted text, "
            "rules, centring, colours, simple tables, image and form placeholders"
            "<li>Clickable links; the status bar shows where a link goes"
            "<li>Toolbar icons, and a Directory menu in place of the directory buttons"
            "<li>View &gt; Document Source shows the page as received"
            "<li>Windows-1252 pages show their quotes and dashes properly"
            "</ul>"
            "<h3>0.1</h3><ul>"
            "<li>First version: window, Location bar, toolbar, animated logo"
            "<li><tt>http://</tt> loading with redirects, progress meter and Stop"
            "<li>Back, Forward, Home and Reload"
            "</ul>";
    if (strcmp(url, "about:help") == 0)
        return
            "<title>Help</title>"
            "<h1>Walkabout Help</h1>"
            "<dl>"
            "<dt><b>Location bar</b><dd>Type an address and press Return."
            "<dt><b>Links</b><dd>Click a link to follow it. While the pointer is over a link "
            "the status bar shows where it goes."
            "<dt><b>Back / Forward</b><dd>Move through the pages you have visited."
            "<dt><b>Home</b><dd>Return to the start page."
            "<dt><b>Reload</b><dd>Load the current page again."
            "<dt><b>Stop</b><dd>Cancel a page that is loading (Ctrl-C also works)."
            "<dt><b>Images</b><dd>Load the page's pictures, if Options &gt; Auto Load Images is off "
            "or some failed."
            "<dt><b>Find</b><dd>Edit &gt; Find (Right Amiga-F) or the Find button looks for words "
            "on the page. Press Find again, or Edit &gt; Find Again (Right Amiga-G), for the next one."
            "<dt><b>Forms</b><dd>Click a text field to type in it; the cursor goes where you click. "
            "Tab moves to the next field and Esc leaves it; the up and down keys move through a "
            "text area. Return sends the form, or click its button. Click a pop-up menu to choose "
            "from its list; where several can be chosen, each click ticks or unticks one, and a "
            "click outside the list closes it."
            "<dt><b>Bookmarks</b><dd>Bookmarks &gt; Add Bookmark (Right Amiga-D) keeps the page in the "
            "Bookmarks menu. View Bookmarks (Right Amiga-B) lists them so you can reorder or remove "
            "them. They are kept in PROGDIR:Bookmarks.html, in Netscape's bookmark file format."
            "<dt><b>Frames</b><dd>A page in frames shows each frame in its own box, all in one "
            "scrolling page. A link in a frame opens in that frame or the one it names; the "
            "Location bar keeps the frameset's address, and Back returns to the frameset as it "
            "first appeared."
            "<dt><b>Saving files</b><dd>Files Walkabout can't show, such as archives, are "
            "saved: a file requester asks where, starting in the folder set on the Apps tab of "
            "General Preferences. Shift-click any link to save what it points to, and File &gt; "
            "Save As (Right Amiga-S) saves the page you are looking at. Stop cancels a download "
            "and removes the unfinished file."
            "<dt><b>FTP</b><dd><tt>ftp://</tt> addresses show directories as lists of links; "
            "files open or are saved like any other. Addresses starting with ftp. need no "
            "<tt>ftp://</tt>. Log in with <tt>ftp://user:password@host/</tt>; otherwise "
            "Walkabout logs in anonymously."
            "<dt><b>Helpers</b><dd>The Helpers tab of General Preferences says what to do with "
            "each kind of file, found by its extension (such as <tt>mod</tt>) or its type (such as "
            "<tt>audio/x-mod</tt>, or <tt>audio/*</tt> for any sound). A file for a program is "
            "saved in T: and the program started with it, %s standing for the file. Tracker "
            "modules have their own entry: point it at your player."
            "<dt><b>Gopher</b><dd><tt>gopher://</tt> menus are shown as lists marked [DIR], "
            "[TXT], [IMG], [BIN] and so on. Text and pictures open, other files are saved, "
            "and [ ? ] items ask what to search for. Addresses starting with gopher. need no "
            "<tt>gopher://</tt>."
            "<dt><b>Mail links</b><dd>The first time you click a <tt>mailto:</tt> link, "
            "Walkabout asks which mail program to use (Options &gt; Choose Mail Program "
            "changes it). YAM and SimpleMail are set up for you; for others, %s in the "
            "Apps tab's Mail program setting stands for the address. File &gt; Send Mail "
            "starts the mail program on its own."
            "<dt><b>Cookies</b><dd>Sites can store cookies to keep you signed in. Those meant to "
            "last are kept in PROGDIR:Cookies.txt when Walkabout quits. Network Preferences sets "
            "which are accepted and removes them all."
            "<dt><b>View &gt; Document Source</b><dd>Show the HTML of the page. On a page with "
            "frames, View &gt; Frame Source shows the HTML of the frame you last clicked in."
            "<dt><b>Options &gt; General Preferences</b><dd>Toolbar style, home page, fonts, colours "
            "and images. Use tries the settings; Save keeps them after a reboot."
            "<dt><b>File &gt; Print</b><dd>Print the page on the printer chosen in Prefs/Printer, "
            "black on white, over as many sheets as it needs."
            "<dt><b>Cache</b><dd>Pages and pictures are kept in memory and on disk. Reload checks "
            "with the server for a newer copy; the Cache tab in General Preferences sets the sizes "
            "and clears it."
            "<dt><b>Options &gt; Network Preferences</b><dd>Proxies. Walkabout opens <tt>https://</tt> "
            "pages itself when AmiSSL 6 is installed; a secure proxy, if you set one, is used instead "
            "(handy on machines without AmiSSL)."
            "<dt><b>Downloads</b><dd>A file you save is fetched in its own small window, so you can "
            "go on browsing. Its close gadget cancels it. (Files behind a password, and the replies "
            "to forms, are still saved in the browser window.)"
            "<dt><b>Animated pictures</b><dd>Animated GIFs play. Options &gt; Animate Images turns "
            "this off, to save time on a slower Amiga (from the next page loaded)."
            "<dt><b>Copying text</b><dd>Drag over words with the mouse to select them (or "
            "Edit &gt; Select All), then Edit &gt; Copy (Amiga-C) puts them on the clipboard."
            "<dt><b>Files on this Amiga</b><dd>Drop an icon on the window, or type an address "
            "such as <tt>file:///Work:Docs/</tt>, to open a file or show a drawer."
            "<dt><b>ARexx</b><dd>Each window has a port, WALKABOUT.1 for the first, WALKABOUT.2 "
            "for the next. Commands: OPEN <i>address</i>, GETURL, GETTITLE (with OPTIONS RESULTS), "
            "BACK, FORWARD, HOME, RELOAD, STOP, NEWWINDOW, TOFRONT and QUIT. For example: "
            "<tt>rx \"ADDRESS WALKABOUT.1; OPEN 'aminet.net'\"</tt>"
            "<dt><b>File &gt; New Window</b><dd>Another Walkabout window on the same page; each "
            "window has its own Back and Forward. <b>Go &gt; History</b> lists this window's pages."
            "<dt><b>Sending files</b><dd>A form with a Choose File... button can send a file: "
            "click it, pick the file, then send the form."
            "<dt><b>Password pages</b><dd>A site that asks for a name and password (HTTP "
            "authentication) shows a login page. Walkabout keeps what you type until you quit and "
            "sends it only to that site."
            "<dt><b>Secure pages</b><dd>With AmiSSL, Walkabout checks each secure site's certificate "
            "against AmiSSL's list of authorities and the site's name. If the check fails (an expired, "
            "self-signed or wrong certificate) the page isn't opened, and the error page says why. "
            "When a page came over a secure connection, the status line says so. For a site "
            "you trust whose certificate fails (an old home server, say), you can choose Open "
            "Anyway; the status line then warns that the certificate isn't trusted. Walkabout "
            "remembers the choice until you quit."
            "</dl>"
            "<p>Keys in the page: cursor up and down scroll, Space pages down, "
            "Backspace pages up.</p>"
            "<p>Walkabout needs a running TCP/IP stack such as Roadshow.</p>";
    if (strncmp(url, "about:bookmarks", 15) == 0 && (url[15] == '\0' || url[15] == '?'))
        return bookmarks_page(url);
    if (strcmp(url, "about:blank") == 0)
        return "";
    if (strcmp(url, "about:history") == 0)
        return history_page();
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Showing a page                                                      */

/* An address on frame 'frame's page, made absolute (see html.h). */
static void frame_resolve(void *ctx, const char *base, int frame, const char *ref, char *out, int outlen)
{
    Url b, bb, u;
    const char *own = frame >= 0 && frame < nframes ? frames[frame].url : current_url;
    (void)ctx;
    if (url_parse(own, &b) != 0) {
        snprintf(out, (size_t)outlen, "%s", ref);
        return;
    }
    if (base && *base && url_resolve(&b, base, &bb) == 0)
        b = bb;                          /* the page's <base href> */
    if (!*ref)
        snprintf(out, (size_t)outlen, "%s", own);
    else if (strncmp(ref, "about:", 6) != 0 && url_resolve(&b, ref, &u) == 0)
        url_format(&u, out, outlen);
    else
        snprintf(out, (size_t)outlen, "%s", ref);
}

static void build_page(void)
{
    Doc *doc;
    if (!source)
        return;
    if (show_frame_source && nframes > 0) {
        int k = last_frame;
        if (k < 0 || k >= nframes || !frames[k].src) {
            /* not clicked in one yet: the frame with the most in it */
            int j;
            for (k = 0, j = 1; j < nframes; j++)
                if (frames[j].len > frames[k].len)
                    k = j;
        }
        doc_set_charset(frames[k].charset);
        doc = doc_from_text(frames[k].src ? frames[k].src : "", frames[k].src ? frames[k].len : 0);
        if (doc)
            snprintf(doc->title, sizeof(doc->title), "Source of %s", frames[k].url);
        set_status("Frame source: %s", frames[k].url);
    } else if (source_is_html && !show_source) {
        int vw = win ? win->Width - win->BorderLeft - win->BorderRight - 40 : 640;
        doc_set_charset(source_charset);
        doc = doc_from_html_css(source, source_len, page_css, page_css_len,
                                prefs.use_css ? (vw > 200 ? vw : 640) : 0);
        if (doc && nframes > 0 && doc_frame_count(doc) > 0) {
            /* a frameset page: its frames' pages, together */
            Doc *docs[MAX_FRAMES], *both;
            int k;
            for (k = 0; k < nframes; k++) {
                const FrameSrc *f = &frames[k];
                doc_set_charset(f->charset);
                docs[k] = !f->src ? NULL
                          : f->html ? doc_from_html_css(f->src, f->len, f->css, f->css_len,
                                                        prefs.use_css ? (vw > 200 ? vw : 640) : 0)
                                    : doc_from_text(f->src, f->len);
            }
            both = doc_compose_frames(doc, docs, nframes, frame_resolve, NULL);
            for (k = 0; k < nframes; k++)
                doc_free(docs[k]);
            if (both) {
                doc_free(doc);
                doc = both;
            }
        }
    } else {
        doc_set_charset(source_charset);
        doc = doc_from_text(source, source_len);
    }
    doc_set_charset(TEXT_AUTO);
    page_set_doc(&page, doc);
    sel_first = sel_last = sel_anchor = -1;   /* a new page: nothing selected */
    selecting = FALSE;
    mark_visited_links();
    refresh_page();
}

/* Keep a copy of the received page and display it. */
static void show_content(const char *text, long len, BOOL is_html)
{
    page_is_error = FALSE;
    char *copy = malloc((size_t)len + 1);
    if (!copy)
        return;
    memcpy(copy, text, (size_t)len);
    copy[len] = '\0';
    free(source);
    source = copy;
    source_len = len;
    source_is_html = is_html;
    source_charset = next_charset;
    next_charset = TEXT_AUTO;
    /* the sheets fetched for this page (none for built-in and error pages) */
    free(page_css);
    page_css = next_css;
    page_css_len = next_css_len;
    next_css = NULL;
    next_css_len = 0;
    /* and its frames' pages, if it is a frameset page */
    {
        int k;
        for (k = 0; k < nframes; k++) {
            free(frames[k].src);
            free(frames[k].css);
        }
        if (next_nframes > 0) {
            FrameSrc *t = frames;          /* the new page's frames become these */
            frames = next_frames;
            next_frames = t;
            memset(next_frames, 0, MAX_FRAMES * sizeof(FrameSrc));
        } else {
            free(frames);                  /* no frames: give the tables back */
            free(next_frames);
            frames = next_frames = NULL;
        }
        nframes = next_nframes;
        last_frame = -1;
        if (!nframes && show_frame_source) {
            show_frame_source = FALSE;
            set_menu_check(MID_FRAMESOURCE, FALSE);
        }
        set_menu_enabled(MID_FRAMESOURCE, nframes > 0);
        next_nframes = 0;
    }
    build_page();
}

static BOOL looks_like_html(const HttpResponse *resp)
{
    char ct[100];
    const char *p;
    if (http_header(resp, "Content-Type", ct, sizeof(ct)) == 0) {
        char *c;
        for (c = ct; *c; c++)
            *c = (char)tolower((unsigned char)*c);
        if (strstr(ct, "html"))
            return TRUE;
        if (strncmp(ct, "text/", 5) == 0)
            return FALSE;
    }
    /* No (or unusual) type: sniff. */
    for (p = resp->body; *p && isspace((unsigned char)*p); p++)
        ;
    return *p == '<';
}

static BOOL is_text_type(const HttpResponse *resp, char *type, int typelen)
{
    char *c;
    if (http_header(resp, "Content-Type", type, typelen) != 0) {
        type[0] = '\0';
        return TRUE;
    }
    for (c = type; *c; c++)
        *c = (char)tolower((unsigned char)*c);
    return strncmp(type, "text/", 5) == 0 || strstr(type, "html") || strstr(type, "xml") ||
           strstr(type, "json") || strstr(type, "javascript");
}

/* ------------------------------------------------------------------ */
/* Loading                                                             */

/* While downloading, keep the pulser moving and watch for Stop. Other
   input is ignored until the page has loaded. */
/* Handle window input during a long job. The window stays usable:
   scrolling, hovering and resizing work at once; following a link or going
   Back stops the job first. Returns non-zero to stop. */
static int poll_input(void)
{
    ULONG result;
    UWORD code;
    while ((result = RA_HandleInput(win_obj, &code)) != WMHI_LASTMSG)
        handle_input(result, code);
    if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) {
        SetSignal(0, SIGBREAKF_CTRL_C);
        stop_requested = TRUE;
    }
    return stop_requested;
}

static int load_progress(void *ud, long got, long total)
{
    char tmp[80];

    (void)ud;
    draw_pulse(TRUE);

    if (total > 0) {
        snprintf(tmp, sizeof(tmp), "%s: Received %ld of %ld KB", progress_label, (got + 1023) / 1024, (total + 1023) / 1024);
        set_progress(got >= total ? 100 : got * 100 / total);
    } else {
        snprintf(tmp, sizeof(tmp), "%s: Received %ld KB", progress_label, (got + 1023) / 1024);
    }
    show_status(tmp);
    return poll_input();
}

/* While printing: progress, and the Stop button. */
static int print_progress(void *ud, long done, long total, int sheet)
{
    char tmp[80];
    (void)ud;
    draw_pulse(TRUE);
    snprintf(tmp, sizeof(tmp), "Printing sheet %d (%ld%%)...", sheet, done * 100 / total);
    show_status(tmp);
    set_progress(done * 100 / total);
    return poll_input();
}

/* ------------------------------------------------------------------ */
/* Find                                                                */

static char find_text[201];
static BOOL find_case;
static long find_pos = -1;              /* stream position of the shown match */

static void open_find(void)
{
    const char *why = NULL;
    if (findwin_open(win->WScreen, find_text, find_case, &why) != 0)
        set_status("%s", why);
}

/* Find the next match after the one shown, or from the top of the view. */
static void find_next(void)
{
    struct IBox box;
    DocMatch m;
    long from, top;
    BOOL wrapped = FALSE;

    if (!page.doc || !page_ok || !gadget_box(page_gad, &box))
        return;
    if (!find_text[0]) {
        open_find();
        return;
    }
    if (page.hl_first >= 0 && find_pos >= 0) {
        from = find_pos + 1;
    } else {
        long f = layout_first_visible(&page.layout, page.top);
        from = f < page.layout.nfrags ? doc_find_pos(page.doc, page.layout.frags[f].item) : 0;
    }
    if (!doc_find(page.doc, find_text, find_case, from, &m)) {
        if (from == 0 || !doc_find(page.doc, find_text, find_case, 0, &m)) {
            page_set_highlight(&page, -1, -1);
            find_pos = -1;
            refresh_page();
            set_status("\"%s\" was not found.", find_text);
            return;
        }
        wrapped = TRUE;
    }
    find_pos = m.pos;
    page_set_highlight(&page, m.first, m.last);
    top = page_item_top(&page, m.first);
    if (top >= 0 && (top < page.top || top + 24 > page.top + box.Height)) {
        page_scroll_to(&page, top - box.Height / 3, box.Height);
        SetGadgetAttrs((struct Gadget *)scroll_gad, win, NULL, SCROLLER_Top, page.top, TAG_END);
    }
    refresh_page();
    set_status(wrapped ? "Found (search started again from the top)." : "Found.", NULL);
}

static void print_document(void)
{
    struct IBox box;
    static char err[200];
    int rc;

    if (loading || !page.doc || !gadget_box(page_gad, &box))
        return;
    loading = TRUE;
    stop_requested = FALSE;
    update_nav_buttons();
    set_busy(TRUE);
    set_status("Printing...", NULL);
    page_layout(&page, box.Width);
    rc = print_page(&page, win->WScreen, box.Width, print_progress, NULL, err, sizeof(err));
    loading = FALSE;
    set_busy(FALSE);
    pulse.frame = 0;
    draw_pulse(FALSE);
    if (quit_requested)
        return;
    set_progress(0);
    if (rc == 0)
        set_status("Document: Printed.", NULL);
    else if (rc > 0)
        set_status("Printing stopped.", NULL);
    else
        set_status("%s", err);
    update_nav_buttons();
}

static void history_push(const char *url)
{
    int i;
    char *copy;

    if (hist_pos >= 0 && strcmp(history[hist_pos], url) == 0)
        return;
    copy = strdup(url);
    if (!copy)
        return;
    for (i = hist_pos + 1; i < hist_count; i++)
        free(history[i]);
    hist_count = hist_pos + 1;
    if (hist_count == HISTORY_MAX) {
        free(history[0]);
        memmove(history, history + 1, (HISTORY_MAX - 1) * sizeof(char *));
        hist_count--;
    }
    history[hist_count++] = copy;
    hist_pos = hist_count - 1;
}

static void error_page(const char *message)
{
    char html[600];
    snprintf(html, sizeof(html), "<title>Error</title><h2>Can't open this page</h2><p>%s</p>", message);
    show_content(html, (long)strlen(html), TRUE);
    page_is_error = TRUE;
}

/* A copy of a cached reply that http_free() can free. */
static int from_cache(const CacheEntry *e, HttpResponse *resp, char *final_url, int final_len)
{
    char *d = malloc((size_t)(e->hdr_len + e->body_len + 2));
    if (!d)
        return -1;
    memcpy(d, e->headers, (size_t)e->hdr_len + 1);
    memcpy(d + e->hdr_len + 1, e->body, (size_t)e->body_len + 1);
    memset(resp, 0, sizeof(*resp));
    resp->data = resp->headers = d;
    resp->body = d + e->hdr_len + 1;
    resp->body_len = e->body_len;
    resp->status = e->status;
    snprintf(final_url, (size_t)final_len, "%s", e->final_url);
    return 0;
}

/* http_get through the cache. *cached says whether the copy came from it. */
static int fetch(const char *url, int mode, HttpResponse *resp,
                 char *final_url, int final_len, char *err, int errlen, BOOL *cached);

#define MAX_SHEETS     8
#define MAX_CSS_TOTAL  (1024L * 1024)

static BOOL ci_starts(const char *s, const char *w)
{
    while (*w && tolower((unsigned char)*s) == *w) {
        s++;
        w++;
    }
    return *w == '\0';
}

/* Add sheet text to next_css, after the sheets it @imports (one level). */
static void add_sheet(const char *text, long len, const char *sheet_url, int mode, int depth);

static void fetch_sheet(const char *url, int mode, int depth)
{
    static char final_url[URL_MAX], err[200];
    HttpResponse resp;
    BOOL cached;
    if (stop_requested || quit_requested || next_css_len > MAX_CSS_TOTAL)
        return;
    set_status("Loading style sheet %s...", url);
    if (fetch(url, mode == FETCH_RELOAD ? FETCH_RELOAD : FETCH_NORMAL, &resp, final_url, sizeof(final_url),
              err, sizeof(err), &cached) != 0)
        return;
    if (resp.status < 400 && resp.body_len > 0)
        add_sheet(resp.body, resp.body_len, final_url[0] ? final_url : url, mode, depth);
    http_free(&resp);
}

static void add_sheet(const char *text, long len, const char *sheet_url, int mode, int depth)
{
    const char *s = text, *end = text + len;
    char *grown;
    Url base, u;
    BOOL have_base = url_parse(sheet_url, &base) == 0;

    /* @import rules come before all others */
    while (depth < 1 && have_base) {
        char ref[URL_MAX];
        const char *q, *e;
        int n;
        while (s < end && (isspace((unsigned char)*s) || *s == ';'))
            s++;
        if (end - s > 8 && ci_starts(s, "@charset")) {
            while (s < end && *s != ';')
                s++;
            continue;
        }
        if (end - s < 8 || !ci_starts(s, "@import"))
            break;
        s += 7;
        while (s < end && isspace((unsigned char)*s))
            s++;
        if (end - s > 4 && ci_starts(s, "url("))
            s += 4;
        while (s < end && (isspace((unsigned char)*s) || *s == '"' || *s == '\''))
            s++;
        q = s;
        while (s < end && *s != '"' && *s != '\'' && *s != ')' && !isspace((unsigned char)*s) && *s != ';')
            s++;
        n = (int)(s - q) < (int)sizeof(ref) - 1 ? (int)(s - q) : (int)sizeof(ref) - 1;
        memcpy(ref, q, (size_t)n);
        ref[n] = '\0';
        e = s;
        while (e < end && *e != ';')
            e++;
        {
            /* a media list after the address: only screen or all */
            char media[64];
            int ml = (int)(e - s) < 63 ? (int)(e - s) : 63, k;
            memcpy(media, s, (size_t)ml);
            media[ml] = '\0';
            for (k = 0; media[k]; k++)
                media[k] = (char)tolower((unsigned char)media[k]);
            if (ref[0] && (!strpbrk(media, "abcdefghijklmnopqrstuvwxyz") || strstr(media, "screen") ||
                           strstr(media, "all")) &&
                url_resolve(&base, ref, &u) == 0) {
                char abs[URL_MAX];
                url_format(&u, abs, sizeof(abs));
                fetch_sheet(abs, mode, depth + 1);
            }
        }
        s = e < end ? e + 1 : end;
    }
    if (next_css_len + len > MAX_CSS_TOTAL)
        return;
    grown = realloc(next_css, (size_t)(next_css_len + len + 2));
    if (!grown)
        return;
    next_css = grown;
    memcpy(next_css + next_css_len, text, (size_t)len);
    next_css_len += len;
    next_css[next_css_len++] = '\n';
    next_css[next_css_len] = '\0';
}

static void fetch_stylesheets(const char *html, long len, const char *page_url, int mode);
static void refresh_cancel(void);

static BOOL save_end(int rc, HttpResponse *resp, const char *err);
static void save_begin(BOOL force);
static int body_kind(const char *url, const char *headers, char *disp, int displen);
static BOOL run_async(const char *cmd);
static void open_buffer(const char *url, const char *disp, const char *data, long len);
static void launch_helper(int h, const char *path);
static void temp_path(const char *name, char *out, int outlen);
static void save_buffer(const char *url, const char *disp, const char *data, long len, const char *title);
enum { KIND_TEXT, KIND_IMAGE, KIND_SAVE, KIND_OPEN };
static int body_helper = -1;                /* KIND_OPEN: which helper */

/* Fetch one frame's page (and its style sheets) into f. Returns as
   fetch() does; on an error the frame shows the message. With may_save,
   a file that can't be shown is saved instead, and 2 is returned with f
   untouched. */
static int fetch_frame(FrameSrc *f, const char *url, int mode, BOOL may_save)
{
    static char final_url[URL_MAX], err[300];
    HttpResponse resp;
    BOOL cached;
    char type[100];
    int rc;

    set_status("Loading frame %s...", url);
    http_set_page_host(NULL);
    final_url[0] = '\0';
    if (may_save) {
        BOOL force = save_next;
        save_next = FALSE;
        save_begin(force);
        rc = fetch(url, mode, &resp, final_url, sizeof(final_url), err, sizeof(err), &cached);
        if (save_end(rc, &resp, err))
            return 2;
        if (rc == 0) {
            char disp[300];
            int kind = body_kind(final_url[0] ? final_url : url, resp.headers, disp, sizeof(disp));
            if (force || kind == KIND_SAVE || kind == KIND_OPEN) {
                if (!force && kind == KIND_OPEN)
                    open_buffer(final_url[0] ? final_url : url, disp, resp.body, resp.body_len);
                else
                    save_buffer(final_url[0] ? final_url : url, disp, resp.body, resp.body_len,
                                force ? "Save Link As" : "Save File As");
                http_free(&resp);
                return 2;
            }
        }
    } else {
        rc = fetch(url, mode, &resp, final_url, sizeof(final_url), err, sizeof(err), &cached);
    }
    if (rc > 0)
        return rc;
    free(f->src);
    free(f->css);
    memset(f, 0, sizeof(*f));
    snprintf(f->url, sizeof(f->url), "%s", url);
    if (rc == 0) {
        if (final_url[0])
            snprintf(f->url, sizeof(f->url), "%s", final_url);
        visited_add(f->url);
        if (!is_text_type(&resp, type, sizeof(type)) && strncmp(type, "image/", 6) == 0 && DataTypesBase &&
            (f->src = malloc(URL_MAX * 3 + 200))) {
            picture_html(f->url, f->src, URL_MAX * 3 + 200);
            f->len = (long)strlen(f->src);
            f->html = TRUE;
        } else if (is_text_type(&resp, type, sizeof(type)) && (f->src = malloc((size_t)resp.body_len + 1))) {
            memcpy(f->src, resp.body, (size_t)resp.body_len);
            f->src[resp.body_len] = '\0';
            f->len = resp.body_len;
            f->html = looks_like_html(&resp);
            f->charset = resp_charset(&resp);
            if (f->html && prefs.use_css) {
                fetch_stylesheets(resp.body, resp.body_len, f->url, mode);
                f->css = next_css;
                f->css_len = next_css_len;
                next_css = NULL;
                next_css_len = 0;
            }
        } else {
            snprintf(err, sizeof(err), "This frame holds a %s file, which Walkabout can't show yet.", type);
            rc = -1;
        }
        http_free(&resp);
    }
    if (rc < 0 && !f->src) {
        char html[400];
        snprintf(html, sizeof(html), "<p><b>Can't open this frame.</b><br>%s</p>", err);
        if ((f->src = malloc(strlen(html) + 1))) {
            strcpy(f->src, html);
            f->len = (long)strlen(html);
            f->html = TRUE;
        }
    }
    return 0;
}

/* A frameset page has arrived: fetch its frames' pages into next_frames. */
static void fetch_frames(const char *html, long len, const char *page_url, int mode)
{
    Doc *probe;
    Url base, u;
    int n, k;
    const char *p, *end = html + len;

    /* only pages that mention <frameset are read twice */
    for (p = html; p + 9 < end; p++)
        if (*p == '<' && (p[1] | 32) == 'f' && ci_starts(p + 1, "frameset"))
            break;
    if (p + 9 >= end || url_parse(page_url, &base) != 0)
        return;
    probe = doc_from_html_css(html, len, NULL, 0, 0);
    n = probe ? doc_frame_count(probe) : 0;
    if (n > MAX_FRAMES)
        n = MAX_FRAMES;
    if (n > 0 && !frames_alloc())
        n = 0;
    loading = TRUE;
    update_nav_buttons();
    for (k = 0; k < n && !quit_requested; k++) {
        const char *src = doc_frame_src(probe, k);
        char abs[URL_MAX];
        if (!*src || url_resolve(&base, src, &u) != 0) {
            snprintf(next_frames[k].url, sizeof(next_frames[k].url), "%s", page_url);
            continue;                    /* an empty frame */
        }
        url_format(&u, abs, sizeof(abs));
        if (stop_requested || fetch_frame(&next_frames[k], abs, mode == FETCH_RELOAD ? FETCH_RELOAD : FETCH_NORMAL, FALSE) > 0)
            snprintf(next_frames[k].url, sizeof(next_frames[k].url), "%s", abs);
    }
    next_nframes = n;
    loading = FALSE;
    doc_free(probe);
}

/* A link or form whose target is frame k: load it there. */
static void load_frame(int k, const char *url, int mode)
{
    int rc;
    if (k < 0 || k >= nframes) {
        go(url, TRUE, mode);
        return;
    }
    refresh_cancel();
    loading = TRUE;
    stop_requested = FALSE;
    update_nav_buttons();
    set_busy(TRUE);
    set_progress(0);
    draw_pulse(TRUE);
    last_frame = k;
    rc = fetch_frame(&frames[k], url, mode, TRUE);
    loading = FALSE;
    set_busy(FALSE);
    pulse.frame = 0;
    draw_pulse(FALSE);
    if (quit_requested)
        return;
    if (rc == 2) {
        update_nav_buttons();
        return;                          /* saved: the frame stays */
    }
    if (rc > 0) {
        set_status("Transfer interrupted.", NULL);
        set_progress(0);
        update_nav_buttons();
        return;
    }
    build_page();
    set_status("Document: Done.", NULL);
    set_progress(100);
    update_nav_buttons();
    if (prefs.auto_images)
        load_images();
}

/* Fetch the style sheets an HTML page links to, into next_css. */
static void fetch_stylesheets(const char *html, long len, const char *page_url, int mode)
{
    static char hrefs[MAX_SHEETS][512];
    int n = html_find_stylesheets(html, len, hrefs, MAX_SHEETS), i;
    Url base, u;
    free(next_css);
    next_css = NULL;
    next_css_len = 0;
    if (!n || url_parse(page_url, &base) != 0)
        return;
    http_set_page_host(base.host);
    loading = TRUE;
    update_nav_buttons();
    for (i = 0; i < n && !stop_requested && !quit_requested; i++) {
        char abs[URL_MAX];
        if (url_resolve(&base, hrefs[i], &u) != 0)
            continue;
        url_format(&u, abs, sizeof(abs));
        fetch_sheet(abs, mode, 0);
    }
    loading = FALSE;
}

static int fetch(const char *url, int mode, HttpResponse *resp,
                 char *final_url, int final_len, char *err, int errlen, BOOL *cached)
{
    /* local files are always read afresh, never cached */
    BOOL local = strncmp(url, "file:", 5) == 0;
    CacheEntry *e = mode == FETCH_POST || local ? NULL : cache_lookup(url);
    int rc;

    *cached = FALSE;
    if (mode == FETCH_POST) {
        http_set_post(post_data, !post_data ? 0 : post_data_len >= 0 ? post_data_len : (long)strlen(post_data));
        http_set_post_type(post_multipart ? forms_multipart_type() : NULL);
    }
    if (e) {
        BOOL check = mode == FETCH_RELOAD ||
                     (mode == FETCH_NORMAL && (prefs.verify == VERIFY_EVERY ||
                                               (prefs.verify == VERIFY_ONCE && !e->verified)));
        char lm[64], etag[128];
        if (!check && from_cache(e, resp, final_url, final_len) == 0) {
            *cached = TRUE;
            return 0;
        }
        lm[0] = etag[0] = '\0';
        cache_header(e->headers, "Last-Modified", lm, sizeof(lm));
        cache_header(e->headers, "ETag", etag, sizeof(etag));
        if (lm[0] || etag[0])
            http_set_validators(lm, etag);
    }

    rc = http_get(url, resp, final_url, final_len, err, errlen, load_progress, NULL);
    if (rc != 0) {
        /* a certificate that failed: the user may open the site anyway */
        char host[128];
        if (tls_cert_problem(host, sizeof(host)) && !tls_declined(host)) {
            static char q[700];
            char wrapped[400];
            {
                /* wrap the reason at about 60 characters, so the requester fits */
                int i = 0, o = 0, col = 0, lastsp = -1;
                for (; err[i] && o < (int)sizeof(wrapped) - 1; i++) {
                    wrapped[o] = err[i];
                    if (err[i] == ' ')
                        lastsp = o;
                    o++;
                    if (++col > 60 && lastsp >= 0) {
                        wrapped[lastsp] = '\n';
                        col = o - lastsp - 1;
                        lastsp = -1;
                    }
                }
                wrapped[o] = '\0';
            }
            snprintf(q, sizeof(q), "%s\n\nOpen %s anyway? Only do this for a site you trust:\n"
                     "someone may be listening in or pretending to be it.\n"
                     "Walkabout remembers your answer until you quit.", wrapped, host);
            if (ask(q, "Open Anyway|Cancel") == 1) {
                tls_allow(host);
                rc = http_get(url, resp, final_url, final_len, err, errlen, load_progress, NULL);
            } else {
                tls_decline(host);
            }
        }
        if (rc != 0)
            return rc;
    }
    if (resp->status == 304) {
        /* Not modified: the cached copy is still good. */
        e = cache_lookup(url);
        if (e) {
            http_free(resp);
            e->verified = TRUE;
            *cached = TRUE;
            return from_cache(e, resp, final_url, final_len) == 0 ? 0 :
                   (snprintf(err, (size_t)errlen, "Out of memory."), -1);
        }
    }
    if (resp->status == 200 && mode != FETCH_POST && !local && !resp->streamed && cache_storable(resp->headers))
        cache_store(url, final_url[0] ? final_url : url, 200, resp->headers,
                    (long)strlen(resp->headers), resp->body, resp->body_len);
    return 0;
}

/* ---- Refresh: <meta http-equiv=refresh> and the Refresh header ---- */

static struct MsgPort *timer_port;
static struct timerequest *timer_req;
static BOOL timer_open, timer_busy;
static char refresh_target[URL_MAX];
static char http_refresh[URL_MAX];       /* the last reply's Refresh header */

static void timer_setup(void)
{
    if (!(timer_port = CreateMsgPort()))
        return;
    timer_req = (struct timerequest *)CreateIORequest(timer_port, sizeof(struct timerequest));
    if (timer_req && OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)timer_req, 0) == 0)
        timer_open = TRUE;
}

static void refresh_cancel(void)
{
    if (timer_busy) {
        AbortIO((struct IORequest *)timer_req);
        WaitIO((struct IORequest *)timer_req);
        timer_busy = FALSE;
    }
}

static void timer_cleanup(void)
{
    refresh_cancel();
    if (timer_open)
        CloseDevice((struct IORequest *)timer_req);
    if (timer_req)
        DeleteIORequest((struct IORequest *)timer_req);
    if (timer_port)
        DeleteMsgPort(timer_port);
}

static ULONG timer_sigmask(void)
{
    return timer_port ? 1UL << timer_port->mp_SigBit : 0;
}

/* ---- Animated GIFs: a timer for the next frame due ---- */

static struct MsgPort *anim_port;
static struct timerequest *anim_req;
static BOOL anim_open, anim_busy;
static long anim_wait;                   /* ms the request in flight waits */

static void anim_setup(void)
{
    if (!(anim_port = CreateMsgPort()))
        return;
    anim_req = (struct timerequest *)CreateIORequest(anim_port, sizeof(struct timerequest));
    if (anim_req && OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)anim_req, 0) == 0)
        anim_open = TRUE;
}

static void anim_stop(void)
{
    if (anim_busy) {
        AbortIO((struct IORequest *)anim_req);
        WaitIO((struct IORequest *)anim_req);
        anim_busy = FALSE;
    }
}

static void anim_cleanup(void)
{
    anim_stop();
    if (anim_open)
        CloseDevice((struct IORequest *)anim_req);
    if (anim_req)
        DeleteIORequest((struct IORequest *)anim_req);
    if (anim_port)
        DeleteMsgPort(anim_port);
}

static ULONG anim_sigmask(void)
{
    return anim_port ? 1UL << anim_port->mp_SigBit : 0;
}

/* (Re)start the wait for the next frame on this page, if any. */
static void anim_kick(void)
{
    long ms;
    anim_stop();
    if (!anim_open || !page_ok || !page.doc || !prefs.animate || show_source)
        return;
    ms = page_animate(&page, 0, NULL, 0, NULL);
    if (ms < 0)
        return;
    if (ms < 20)
        ms = 20;                          /* a 68k has better things to do */
    anim_wait = ms;
    anim_req->tr_node.io_Command = TR_ADDREQUEST;
    anim_req->tr_time.tv_secs = (ULONG)(ms / 1000);
    anim_req->tr_time.tv_micro = (ULONG)(ms % 1000) * 1000;
    SendIO((struct IORequest *)anim_req);
    anim_busy = TRUE;
}

/* The timer went off: show the frames now due, and wait for the next. */
static void anim_tick(void)
{
    static int changed[64];
    int n = 0, k;
    struct IBox box;
    if (!anim_busy || !CheckIO((struct IORequest *)anim_req))
        return;
    WaitIO((struct IORequest *)anim_req);
    anim_busy = FALSE;
    if (!prefs.animate || loading)
        return;
    page_animate(&page, anim_wait, changed, 64, &n);
    if (n && win && gadget_box(page_gad, &box))
        for (k = 0; k < n; k++)
            page_draw_image(&page, win, &box, changed[k]);
    anim_kick();
}

/* After a page has loaded: start its refresh, if it has one. */
static void refresh_start(int mode)
{
    int secs = -1;
    char where[URL_MAX];
    where[0] = '\0';
    if (page.doc && page.doc->refresh_secs >= 0) {
        secs = page.doc->refresh_secs;
        if (page.doc->refresh_url >= 0)
            snprintf(where, sizeof(where), "%s", doc_str(page.doc, page.doc->refresh_url));
    } else if (http_refresh[0] && html_parse_refresh(http_refresh, &secs, where, sizeof(where)) != 0) {
        secs = -1;
    }
    /* Coming Back to a page that sends you straight on would trap you */
    if (secs < 0 || !timer_open || (secs == 0 && mode == FETCH_HISTORY) || page_is_error)
        return;
    if (!where[0] || !resolve_href(where, refresh_target, sizeof(refresh_target)))
        snprintf(refresh_target, sizeof(refresh_target), "%s", current_url);
    timer_req->tr_node.io_Command = TR_ADDREQUEST;
    timer_req->tr_time.tv_secs = (ULONG)(secs > 86400 ? 86400 : secs);
    timer_req->tr_time.tv_micro = secs == 0 ? 50000 : 0;
    SendIO((struct IORequest *)timer_req);
    timer_busy = TRUE;
}

static void refresh_due(void)
{
    if (!timer_busy || !CheckIO((struct IORequest *)timer_req))
        return;
    WaitIO((struct IORequest *)timer_req);
    timer_busy = FALSE;
    if (strcmp(refresh_target, current_url) == 0)
        navigate_mode(refresh_target, FALSE, FETCH_RELOAD);
    else
        navigate(refresh_target, TRUE);
}

/* ------------------------------------------------------------------ */
/* Saving files                                                        */


/* A requester with one line of text (no % codes taken from it). */
static LONG ask(const char *text, const char *gadgets)
{
    struct EasyStruct es = { sizeof(struct EasyStruct), 0, (STRPTR)"Walkabout", (STRPTR)"%s", (STRPTR)gadgets };
    return EasyRequest(win, &es, NULL, (ULONG)text);
}

/* What to do with a reply that has these headers. */
static int body_kind(const char *url, const char *headers, char *disp, int displen)
{
    char type[100], name[110], *c;
    int h;
    disp[0] = type[0] = '\0';
    body_helper = -1;
    cache_header(headers, "Content-Disposition", disp, displen);
    cache_header(headers, "Content-Type", type, sizeof(type));
    /* the Helpers table first */
    suggest_filename(url, disp[0] ? disp : NULL, name, sizeof(name));
    h = helper_match(prefs.helpers, prefs.nhelpers, type, name);
    if (h >= 0 && prefs.helpers[h].action == HELP_SAVE)
        return KIND_SAVE;
    if (h >= 0 && prefs.helpers[h].action == HELP_OPEN) {
        body_helper = h;
        return KIND_OPEN;
    }
    if (disposition_is_attachment(disp))
        return KIND_SAVE;
    if (!type[0])
        return KIND_TEXT;
    for (c = type; *c; c++)
        *c = (char)tolower((unsigned char)*c);
    if (strncmp(type, "image/", 6) == 0 && DataTypesBase)
        return KIND_IMAGE;
    if (strncmp(type, "text/", 5) == 0 || strstr(type, "html") || strstr(type, "xml") ||
        strstr(type, "json") || strstr(type, "javascript"))
        return KIND_TEXT;
    return KIND_SAVE;
}

/* Ask where to save; 'name' is offered. FALSE if cancelled. */
static BOOL ask_save_path(const char *title, const char *name, char *path, int pathlen)
{
    struct FileRequester *fr;
    BOOL ok = FALSE;
    if (!save_drawer[0])
        snprintf(save_drawer, sizeof(save_drawer), "%s", prefs.download_dir);
    fr = AllocAslRequestTags(ASL_FileRequest,
                             ASLFR_Window, (ULONG)win,
                             ASLFR_SleepWindow, TRUE,
                             ASLFR_TitleText, (ULONG)title,
                             ASLFR_InitialDrawer, (ULONG)save_drawer,
                             ASLFR_InitialFile, (ULONG)name,
                             ASLFR_DoSaveMode, TRUE,
                             ASLFR_RejectIcons, TRUE,
                             TAG_END);
    if (!fr) {
        ask("The file requester (asl.library) couldn't be opened.", "OK");
        return FALSE;
    }
    if (AslRequestTags(fr, TAG_END) && fr->fr_File && fr->fr_File[0]) {
        snprintf(save_drawer, sizeof(save_drawer), "%s", (const char *)fr->fr_Drawer);
        snprintf(path, (size_t)pathlen, "%s", (const char *)fr->fr_Drawer);
        ok = AddPart((STRPTR)path, fr->fr_File, (ULONG)pathlen) != 0;
    }
    FreeAslRequest(fr);
    if (ok) {
        BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
        if (lock) {
            char msg[600];
            UnLock(lock);
            snprintf(msg, sizeof(msg), "%s already exists.\nReplace it?", path);
            ok = ask(msg, "Replace|Cancel") == 1;
        }
    }
    return ok;
}

static void say_saved(const char *path, long bytes)
{
    char msg[600];
    if (bytes < 10240)
        snprintf(msg, sizeof(msg), "Saved %s (%ld bytes).", path, bytes);
    else
        snprintf(msg, sizeof(msg), "Saved %s (%ld KB).", path, (bytes + 512) / 1024);
    set_status("%s", msg);
}

/* Write what is in memory to a file the user chooses. */
static void save_buffer(const char *url, const char *disp, const char *data, long len, const char *title)
{
    char name[110], path[512];
    BPTR fh;
    suggest_filename(url, disp && disp[0] ? disp : NULL, name, sizeof(name));
    if (!ask_save_path(title, name, path, sizeof(path))) {
        set_status("Not saved.", NULL);
        return;
    }
    fh = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (!fh) {
        char msg[600];
        snprintf(msg, sizeof(msg), "Walkabout couldn't create %s.", path);
        ask(msg, "OK");
        return;
    }
    if (Write(fh, (APTR)data, len) != len) {
        Close(fh);
        DeleteFile((CONST_STRPTR)path);
        ask("The file couldn't be written. Is the disk full?", "OK");
        return;
    }
    Close(fh);
    say_saved(path, len);
}

/* s for inside quotes on a command line: each * doubled. */
static void dos_quote(char *out, int outlen, const char *s)
{
    int o = 0;
    for (; *s && o < outlen - 2; s++) {
        if (*s == '*')
            out[o++] = '*';
        out[o++] = *s;
    }
    out[o] = '\0';
}

/* Downloads go straight to disk as they arrive. */
typedef struct {
    HttpSink base;
    BOOL force;                         /* save whatever it is */
    BPTR fh;
    char path[512];
    int helper;                         /* >= 0: open it with this helper */
    BOOL background;                    /* handed to a download process */
} SaveSink;
static SaveSink save_sink;
static BOOL save_is_post;               /* the fetch being saved is a form's POST */

static int save_want(HttpSink *s, const char *url, const char *headers)
{
    SaveSink *ss = (SaveSink *)s;
    char disp[300], name[110];
    int kind = body_kind(url, headers, disp, sizeof(disp));
    if (kind != KIND_SAVE && kind != KIND_OPEN && !ss->force)
        return 0;
    suggest_filename(url, disp[0] ? disp : NULL, name, sizeof(name));
    if (kind == KIND_OPEN && !ss->force) {
        ss->helper = body_helper;       /* to T: without asking, then opened */
        temp_path(name, ss->path, sizeof(ss->path));
    } else if (!ask_save_path(ss->force ? "Save Link As" : "Save File As", name, ss->path, sizeof(ss->path))) {
        return -1;
    }
    if (kind != KIND_OPEN && program_path[0] && !strchr(url, '"') && !strchr(ss->path, '"') &&
        strncmp(url, "file:", 5) != 0 && !save_is_post) {
        /* Saved in the background by another Walkabout process, so
           browsing can go on. (A page behind a password stays here:
           the login isn't passed on.) */
        static Url u;
        if (url_parse(url, &u) != 0 || !http_has_login(u.host)) {
            static char cmd[3 * URL_MAX];
            char qu[2 * URL_MAX], qp[1100];
            /* inside quotes, * is AmigaDOS's escape character: ** is one */
            dos_quote(qu, sizeof(qu), url);
            dos_quote(qp, sizeof(qp), ss->path);
            snprintf(cmd, sizeof(cmd), "\"%s\" DOWNLOAD \"%s\" \"%s\"", program_path, qu, qp);
            if (run_async(cmd)) {
                ss->background = TRUE;
                return -1;              /* this fetch stops; that one starts */
            }
        }
    }
    ss->fh = Open((CONST_STRPTR)ss->path, MODE_NEWFILE);
    if (!ss->fh) {
        char msg[600];
        snprintf(msg, sizeof(msg), "Walkabout couldn't create %s.", ss->path);
        ask(msg, "OK");
        return -1;
    }
    set_status("Saving %s...", ss->path);
    snprintf(progress_label, sizeof(progress_label), "Saving %.31s", FilePart((STRPTR)ss->path));
    return 1;
}

static int save_write(HttpSink *s, const char *data, long len)
{
    SaveSink *ss = (SaveSink *)s;
    return Write(ss->fh, (APTR)data, len) != len;
}

/* Offer the next fetch to the sink. */
static void save_begin(BOOL force)
{
    memset(&save_sink, 0, sizeof(save_sink));
    save_sink.base.want = save_want;
    save_sink.base.write = save_write;
    save_sink.force = force;
    save_sink.helper = -1;
    save_is_post = post_data != NULL;
    http_set_sink(&save_sink.base);
}

/* After the fetch: TRUE if it was a download (finished or not), which
   leaves the page as it was. */
static BOOL save_end(int rc, HttpResponse *resp, const char *err)
{
    http_set_sink(NULL);
    snprintf(progress_label, sizeof(progress_label), "Document");
    if (save_sink.background) {
        if (rc == 0)
            http_free(resp);
        set_status("Saving %s in its own window; you can go on browsing.", save_sink.path);
        set_progress(0);
        return TRUE;
    }
    if (!save_sink.fh)
        return FALSE;
    Close(save_sink.fh);
    save_sink.fh = 0;
    if (rc == 0 && resp->streamed) {
        if (save_sink.helper >= 0)
            launch_helper(save_sink.helper, save_sink.path);
        else
            say_saved(save_sink.path, save_sink.base.written);
        http_free(resp);
        set_progress(100);
    } else {
        DeleteFile((CONST_STRPTR)save_sink.path);
        if (rc == 0)
            http_free(resp);
        set_status(rc > 0 ? "Download stopped; the unfinished file was removed." : "Download failed: %s", err);
        set_progress(0);
    }
    return TRUE;
}

/* Where a file for a helper goes: T: (or RAM: without it). */
static void temp_path(const char *name, char *out, int outlen)
{
    BPTR l = Lock((CONST_STRPTR)"T:", ACCESS_READ);
    snprintf(out, (size_t)outlen, "%s", l ? "T:" : "RAM:");
    if (l)
        UnLock(l);
    AddPart((STRPTR)out, (CONST_STRPTR)name, (ULONG)outlen);
}

/* Start helper h on a saved file. */
static void launch_helper(int h, const char *path)
{
    char cmd[HELPER_PROG_MAX + 600], msg[HELPER_PROG_MAX + 700];
    if (h < 0 || h >= prefs.nhelpers)
        return;
    if (helper_command(prefs.helpers[h].program, path, cmd, sizeof(cmd)) == 0 && run_async(cmd)) {
        char what[HELPER_PROG_MAX + 140];
        snprintf(what, sizeof(what), "Opened %.100s with %s.", (const char *)FilePart((STRPTR)path),
                 prefs.helpers[h].program);
        set_status("%s", what);
        return;
    }
    snprintf(msg, sizeof(msg), "The helper program couldn't be started:\n%s\n\n"
             "The file is in %s.\n(Options > General Preferences > Helpers)", prefs.helpers[h].program, path);
    ask(msg, "OK");
}

/* A file already in memory (from the cache, say) for a helper. */
static void open_buffer(const char *url, const char *disp, const char *data, long len)
{
    char name[110], path[512];
    BPTR fh;
    int h = body_helper;
    suggest_filename(url, disp && disp[0] ? disp : NULL, name, sizeof(name));
    temp_path(name, path, sizeof(path));
    fh = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (!fh || Write(fh, (APTR)data, len) != len) {
        if (fh) {
            Close(fh);
            DeleteFile((CONST_STRPTR)path);
        }
        set_status("Walkabout couldn't write %s.", path);
        return;
    }
    Close(fh);
    launch_helper(h, path);
}

/* File > Save As: the page as received. */
static void save_page(void)
{
    if (!source || loading) {
        DisplayBeep(win ? win->WScreen : NULL);
        return;
    }
    save_buffer(current_url, NULL, source, source_len, "Save Page As");
}

/* ------------------------------------------------------------------ */
/* mailto: links                                                       */

/* Put text on the clipboard (unit 0) as IFF FTXT. */
static BOOL clip_write(const char *text)
{
    struct MsgPort *port = CreateMsgPort();
    struct IOClipReq *io = port ? (struct IOClipReq *)CreateIORequest(port, sizeof(struct IOClipReq)) : NULL;
    BOOL ok = FALSE;
    if (io && OpenDevice((CONST_STRPTR)"clipboard.device", 0, (struct IORequest *)io, 0) == 0) {
        ULONG len = (ULONG)strlen(text), pad = len & 1;
        ULONG hdr[5];
        hdr[0] = MAKE_ID('F', 'O', 'R', 'M');
        hdr[1] = 4 + 8 + len + pad;
        hdr[2] = MAKE_ID('F', 'T', 'X', 'T');
        hdr[3] = MAKE_ID('C', 'H', 'R', 'S');
        hdr[4] = len;
        io->io_Offset = 0;
        io->io_Error = 0;
        io->io_ClipID = 0;
        io->io_Command = CMD_WRITE;
        io->io_Data = (STRPTR)hdr;
        io->io_Length = sizeof(hdr);
        DoIO((struct IORequest *)io);
        io->io_Data = (STRPTR)text;
        io->io_Length = len;
        DoIO((struct IORequest *)io);
        if (pad) {
            io->io_Data = (STRPTR)"";
            io->io_Length = 1;
            DoIO((struct IORequest *)io);
        }
        io->io_Command = CMD_UPDATE;
        DoIO((struct IORequest *)io);
        ok = io->io_Error == 0;
        CloseDevice((struct IORequest *)io);
    }
    if (io)
        DeleteIORequest((struct IORequest *)io);
    if (port)
        DeleteMsgPort(port);
    return ok;
}

/* Ask for the mail program and keep it (ENVARC: too). */
static BOOL choose_mail_program(void)
{
    char prog[PREFS_URL_MAX];
    Prefs np;
    if (!pick_mail_program(win, prog, sizeof(prog)))
        return FALSE;
    np = prefs;
    snprintf(np.mail_program, sizeof(np.mail_program), "%s", prog);
    apply_prefs(&np, TRUE);
    set_status("Mail program: %s", prog);
    return TRUE;
}

/* Start a command in the background, with no window. */

/* File > New Window: another Walkabout, on this page. */
static void new_window(void)
{
    char cmd[URL_MAX + 600];
    const char *u = current_url[0] && !page_is_error ? current_url : prefs.home;
    if (!program_path[0] || strchr(u, '"')) {
        set_status("A new window couldn't be opened.", NULL);
        return;
    }
    snprintf(cmd, sizeof(cmd), "\"%s\" \"%s\"", program_path, strncmp(u, "about:", 6) == 0 ? prefs.home : u);
    if (!run_async(cmd))
        set_status("A new window couldn't be opened.", NULL);
}

static BOOL run_async(const char *cmd)
{
    BPTR nil = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    if (nil && SystemTags((CONST_STRPTR)cmd, SYS_Input, (ULONG)nil, SYS_Output, 0, SYS_Asynch, TRUE,
                          NP_StackSize, 16384, TAG_END) != -1)
        return TRUE;                    /* nil is closed when it finishes */
    if (nil)
        Close(nil);
    return FALSE;
}

/* File > Send Mail: the mail program, with no address. */
static void send_mail(void)
{
    char cmd[PREFS_URL_MAX + 8], msg[PREFS_URL_MAX + 80];
    if (!prefs.mail_program[0] &&
        (ask("No mail program has been chosen yet.\nChoose one now?", "Choose...|Cancel") != 1 ||
         !choose_mail_program()))
        return;
    mail_command_plain(prefs.mail_program, cmd, sizeof(cmd));
    if (run_async(cmd)) {
        set_status("Starting the mail program.", NULL);
    } else {
        snprintf(msg, sizeof(msg), "The mail program couldn't be started:\n%s", cmd);
        ask(msg, "OK");
    }
}

static void open_mailto(const char *url)
{
    char addr[256], cmd[PREFS_URL_MAX + 600], msg[700];
    if (mailto_address(url, addr, sizeof(addr)) != 0) {
        snprintf(msg, sizeof(msg), "This mail link has an address Walkabout won't pass on:\n%s", addr[0] ? addr : url);
        ask(msg, "OK");
        return;
    }
    if (prefs.mail_program[0]) {
        if (mail_command(prefs.mail_program, url, addr, cmd, sizeof(cmd)) == 0 && run_async(cmd)) {
            set_status("Writing mail to %s.", addr);
            return;
        }
        snprintf(msg, sizeof(msg), "The mail program couldn't be started:\n%s", prefs.mail_program);
        ask(msg, "OK");
        return;
    }
    snprintf(msg, sizeof(msg), "Send mail to %s\n\nWhich program should Walkabout use to write mail?\n"
             "(You can change it later in Options > General Preferences > Apps.)", addr);
    switch (ask(msg, "Choose Mail Program...|Copy Address|Cancel")) {
    case 1:
        if (choose_mail_program())
            open_mailto(url);
        break;
    case 2:
        if (clip_write(addr))
            set_status("Copied %s to the clipboard.", addr);
        break;
    }
}

static void show_picture_page(const char *url)
{
    static char html[URL_MAX * 2 + 200 + URL_MAX];
    picture_html(url, html, sizeof(html));
    show_content(html, (long)strlen(html), TRUE);
}

static void go(const char *typed, BOOL add_history, int mode)
{
    static char url[URL_MAX];
    const char *builtin;

    refresh_cancel();
    http_refresh[0] = '\0';

    snprintf(url, sizeof(url), "%s", typed);
    while (url[0] == ' ')
        memmove(url, url + 1, strlen(url));
    if (!url[0])
        return;
    if (ci_starts(url, "mailto:")) {
        save_next = FALSE;
        open_mailto(url);
        return;
    }

    if (strncmp(url, "about:login?", 12) == 0) {
        /* the login form: keep the name and password, then the page again */
        static char user[100], pass[100], target[URL_MAX];
        Url u;
        query_field(url + 12, "url", target, sizeof(target));
        query_field(url + 12, "user", user, sizeof(user));
        query_field(url + 12, "pass", pass, sizeof(pass));
        if (url_parse(target, &u) != 0)
            return;
        http_set_login(u.host, user, pass);
        memset(pass, 0, sizeof(pass));
        memset(url, 0, sizeof(url));
        snprintf(url, sizeof(url), "%s", target);
        typed = target;                  /* the login address (with the password) is never kept */
        add_history = FALSE;
    }

    builtin = builtin_page(url);
    if (builtin && strncmp(url, "about:bookmarks?", 16) == 0) {
        url[15] = '\0';                  /* the edit is done; don't keep it in history */
        add_history = add_history && strcmp(current_url, "about:bookmarks") != 0;
    }
    if (builtin) {
        snprintf(current_url, sizeof(current_url), "%s", url);
        visited_add(url);
        show_content(builtin, (long)strlen(builtin), TRUE);
        set_status("Document: Done.", NULL);
        set_progress(0);
    } else {
        HttpResponse resp;
        static char final_url[URL_MAX], err[300];
        int rc;
        BOOL cached;

        page_mode = mode == FETCH_POST ? FETCH_NORMAL : mode;
        loading = TRUE;
        stop_requested = FALSE;
        update_nav_buttons();
        set_busy(TRUE);
        set_status("Connecting to %s...", url);
        set_progress(0);
        draw_pulse(TRUE);

        final_url[0] = '\0';
        http_set_page_host(NULL);            /* a page: its own cookies */
        {
            BOOL force = save_next;
            save_next = FALSE;
            save_begin(force);
            rc = fetch(url, mode, &resp, final_url, sizeof(final_url), err, sizeof(err), &cached);
            if (save_end(rc, &resp, err)) {
                loading = FALSE;
                set_busy(FALSE);
                pulse.frame = 0;
                draw_pulse(FALSE);
                update_nav_buttons();
                return;                      /* a download: the page stays */
            }
            if (rc == 0 && !quit_requested) {
                char disp[300];
                int kind = body_kind(final_url[0] ? final_url : url, resp.headers, disp, sizeof(disp));
                if (!force && kind == KIND_OPEN) {
                    loading = FALSE;
                    set_busy(FALSE);
                    pulse.frame = 0;
                    draw_pulse(FALSE);
                    open_buffer(final_url[0] ? final_url : url, disp, resp.body, resp.body_len);
                    http_free(&resp);
                    update_nav_buttons();
                    return;
                }
                if (force || kind == KIND_SAVE) {
                    /* it came from the cache, or Shift-click on a page */
                    loading = FALSE;
                    set_busy(FALSE);
                    pulse.frame = 0;
                    draw_pulse(FALSE);
                    save_buffer(final_url[0] ? final_url : url, disp, resp.body, resp.body_len,
                                force ? "Save Link As" : "Save File As");
                    http_free(&resp);
                    update_nav_buttons();
                    return;
                }
            }
        }

        loading = FALSE;
        set_busy(FALSE);
        pulse.frame = 0;
        draw_pulse(FALSE);

        if (quit_requested) {
            if (rc == 0)
                http_free(&resp);
            return;
        }
        if (final_url[0])
            snprintf(url, sizeof(url), "%s", final_url);

        if (rc == 0) {
            char type[100], wa[200];
            const char *lp;
            if (resp.status == 401 && http_header(&resp, "WWW-Authenticate", wa, sizeof(wa)) == 0 &&
                ci_starts(wa, "basic") && (lp = login_page(url, wa)) != NULL) {
                /* a password site: ask (the address stays, so Reload asks again) */
                http_free(&resp);
                snprintf(current_url, sizeof(current_url), "%s", url);
                show_content(lp, (long)strlen(lp), TRUE);
                if (url_gad && win)
                    SetGadgetAttrs((struct Gadget *)url_gad, win, NULL, STRINGA_TextVal, current_url, TAG_END);
                set_status("Document: This page needs a name and password.", NULL);
                set_progress(0);
                update_nav_buttons();
                return;
            }
            /* The base for relative links must be known before rendering. */
            snprintf(current_url, sizeof(current_url), "%s", url);
            visited_add(typed);
            visited_add(url);
            if (http_header(&resp, "Refresh", http_refresh, sizeof(http_refresh)) != 0)
                http_refresh[0] = '\0';
            if (!is_text_type(&resp, type, sizeof(type)) && strncmp(type, "image/", 6) == 0 && DataTypesBase) {
                show_picture_page(url);
            } else if (is_text_type(&resp, type, sizeof(type))) {
                /* forms send UTF-8 unless the page is in a one-byte set */
                next_charset = resp_charset(&resp);
                {
                    int cs = next_charset != TEXT_AUTO ? next_charset
                             : looks_like_html(&resp) ? text_meta_charset(resp.body, resp.body_len) : TEXT_AUTO;
                    page_utf8 = cs == TEXT_AUTO || cs == TEXT_UTF8;
                }
                if (looks_like_html(&resp)) {
                    fetch_frames(resp.body, resp.body_len, url, mode);
                    if (prefs.use_css && !next_nframes)
                        fetch_stylesheets(resp.body, resp.body_len, url, mode);
                    stop_requested = FALSE;      /* Stop skips the sheets and frames, not the page */
                }
                show_content(resp.body, resp.body_len, looks_like_html(&resp));
            } else {
                char msg[200];
                snprintf(msg, sizeof(msg), "This is a %s file (%ld bytes), which Walkabout can't show yet.",
                         type, resp.body_len);
                error_page(msg);
            }
            if (resp.status >= 400) {
                char st[16];
                snprintf(st, sizeof(st), "%d", resp.status);
                set_status("Document: The server replied with error %s.", st);
            } else {
                snprintf(page_security, sizeof(page_security), "%s",
                         strncmp(url, "https://", 8) == 0 ? http_security() : "");
                done_status();
            }
            set_progress(100);
            http_free(&resp);
        } else if (rc > 0) {
            set_status("Transfer interrupted.", NULL);
            set_progress(0);
            update_nav_buttons();
            return;                       /* keep the old page */
        } else {
            error_page(err);
            set_status("Document: %s", err);
            set_progress(0);
        }
    }

    snprintf(current_url, sizeof(current_url), "%s", url);
    set_title(page.doc && page.doc->title[0] ? page.doc->title : url);
    SetGadgetAttrs((struct Gadget *)url_gad, win, NULL, STRINGA_TextVal, current_url, TAG_END);
    if (add_history)
        history_push(current_url);
    update_nav_buttons();
    if (prefs.auto_images)
        load_images();
    if (!quit_requested && pending.kind != NAV_URL && pending.kind != NAV_HISTORY)
        refresh_start(mode);
}

static void go_history(int delta)
{
    int pos = hist_pos + delta;
    if (pos < 0 || pos >= hist_count)
        return;
    hist_pos = pos;
    go(history[pos], FALSE, FETCH_HISTORY);
}

static void go_location_bar(void)
{
    STRPTR text = NULL;
    GetAttr(STRINGA_TextVal, url_gad, (ULONG *)&text);
    if (text)
        navigate((const char *)text, TRUE);
}

static void ismap_suffix(char *out, int outlen);

static void follow_link(int link)
{
    char url[URL_MAX], where[24];
    int k;
    if (!resolve_link(link, url, sizeof(url)))
        return;
    ismap_suffix(where, sizeof(where));
    if (strlen(url) + strlen(where) < sizeof(url))
        strcat(url, where);
    k = target_frame(doc_link_target(page.doc, link));
    if (k >= 0)
        navigate_frame(k, url, FETCH_NORMAL);
    else
        navigate(url, TRUE);
}

/* ------------------------------------------------------------------ */
/* Images: fetched one after another once the page text is showing     */

/* Before the pictures themselves: ask for the first few KB of each one
   whose size the page doesn't give, read its size from that, and lay the
   page out once with every box at its final size. Then the text doesn't
   move as the pictures arrive. A server that sends the whole picture
   anyway (no Range support) has its picture shown at once. */
static void size_images(void)
{
    static char url[URL_MAX], final_url[URL_MAX], err[300];
    int n = page_image_count(&page), i, j, todo = 0, done = 0, w, h;
    char **seen;

    for (i = 0; i < n; i++)
        todo += page_image_needs_size(&page, i);
    if (!todo || !(seen = calloc((size_t)n, sizeof(char *))))
        return;
    for (i = 0; i < n && !stop_requested && !quit_requested; i++) {
        const char *src;
        HttpResponse resp;
        BOOL cached;
        int rc;

        if (!page_image_needs_size(&page, i))
            continue;
        done++;
        src = doc_image_src(page.doc, i);
        if (!src || !resolve_href(src, url, sizeof(url)) ||
            (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0))
            continue;                         /* local and ftp pictures just load */
        for (j = 0; j < i; j++)
            if (seen[j] && strcmp(seen[j], url) == 0)
                break;
        if (j < i)
            continue;                         /* the same picture again: sized below */
        seen[i] = strdup(url);
        snprintf(progress_label, sizeof(progress_label), "Sizing image %d of %d", done, todo);
        show_status(progress_label);
        http_set_range(IMGSIZE_PROBE);
        rc = fetch(url, page_mode, &resp, final_url, sizeof(final_url), err, sizeof(err), &cached);
        if (rc > 0)
            break;                            /* Stop */
        if (rc == 0) {
            if (resp.status == 200 && resp.body_len > 0)
                page_image_decode(&page, i, resp.body, resp.body_len);   /* the whole picture */
            else if (resp.status == 206 && image_dims(resp.body, resp.body_len, &w, &h))
                page_image_set_size(&page, i, w, h);
            http_free(&resp);
        }
    }
    /* repeats of a picture take the size found for its first use */
    for (i = 0; i < n; i++) {
        if (!page_image_needs_size(&page, i))
            continue;
        if (doc_image_src(page.doc, i) && resolve_href(doc_image_src(page.doc, i), url, sizeof(url)))
            for (j = 0; j < i; j++)
                if (seen[j] && strcmp(seen[j], url) == 0 && page.images[j].kw > 0) {
                    page_image_set_size(&page, i, page.images[j].kw, page.images[j].kh);
                    break;
                }
    }
    for (i = 0; i < n; i++)
        free(seen[i]);
    free(seen);
    if (page.stale)
        refresh_page();
}

static void load_images(void)
{
    static char url[URL_MAX], final_url[URL_MAX], err[300];
    int n = page_image_count(&page), total = page_images_pending(&page);
    int done = 0, i, j;
    BOOL interrupted = FALSE;
    char **urls;
    struct IBox box;

    if (!total || !SocketBase || !DataTypesBase || loading)
        return;
    urls = calloc((size_t)n, sizeof(char *));
    if (!urls)
        return;
    {
        /* pictures from other sites may be kept from cookies (prefs) */
        static Url pu;
        http_set_page_host(url_parse(current_url, &pu) == 0 ? pu.host : NULL);
    }

    loading = loading_images = TRUE;
    stop_requested = FALSE;
    update_nav_buttons();
    size_images();
    total = page_images_pending(&page);       /* some may have arrived whole */

    for (i = 0; i < n && !stop_requested && !quit_requested; i++) {
        const char *src;

        if (page_image_state(&page, i) != IMG_PENDING)
            continue;
        done++;
        src = doc_image_src(page.doc, i);
        if (!src || !resolve_href(src, url, sizeof(url)) ||
            (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0 &&
             strncmp(url, "ftp://", 6) != 0 && strncmp(url, "gopher://", 9) != 0 &&
             strncmp(url, "file://", 7) != 0)) {
            page_image_failed(&page, i);      /* data: and others aren't supported yet */
            continue;
        }
        urls[i] = strdup(url);
        for (j = 0; j < i; j++)
            if (urls[j] && strcmp(urls[j], url) == 0)
                break;

        if (j < i) {
            /* The same picture again (spacers, bullets): reuse it. */
            if (page_image_state(&page, j) == IMG_LOADED)
                page_image_share(&page, i, j);
            else
                page_image_failed(&page, i);
        } else if (page_image_state(&page, i) == IMG_LOADED) {
            /* already decoded while sizing (the server sent all of it) */
        } else {
            HttpResponse resp;
            int rc;

            snprintf(progress_label, sizeof(progress_label), "Image %d of %d", done, total);
            show_status(progress_label);
            BOOL cached;
            rc = fetch(url, page_mode, &resp, final_url, sizeof(final_url), err, sizeof(err), &cached);
            if (rc == 0) {
                if (resp.status < 400 && resp.body_len > 0)
                    page_image_decode(&page, i, resp.body, resp.body_len);
                else
                    page_image_failed(&page, i);
                http_free(&resp);
            } else if (rc > 0) {
                interrupted = TRUE;           /* stays pending for the Images button */
                break;
            } else {
                page_image_failed(&page, i);
            }
        }

        if (page.stale)
            refresh_page();                   /* its size changed the layout */
        else if (page_image_state(&page, i) == IMG_LOADED && gadget_box(page_gad, &box))
            page_draw_image(&page, win, &box, i);
        set_progress((long)done * 100 / total);
    }

    for (i = 0; i < n; i++)
        free(urls[i]);
    free(urls);

    loading = loading_images = FALSE;
    anim_kick();                          /* animated GIFs start playing */
    snprintf(progress_label, sizeof(progress_label), "Document");
    pulse.frame = 0;
    draw_pulse(FALSE);
    if (!quit_requested) {
        if (interrupted || stop_requested)
            set_status("Transfer interrupted.", NULL);
        else
            done_status();
        set_progress(0);
        update_nav_buttons();
    }
}

/* Rebuild the page from the saved source (View > Document Source). */
static void rebuild(void)
{
    build_page();
    update_nav_buttons();
    if (prefs.auto_images && !show_source)
        load_images();
}

/* Run navigation that was asked for while loading. */
static void process_pending(void)
{
    static char url[URL_MAX];
    while (pending.kind != NAV_NONE && !quit_requested) {
        int kind = pending.kind;
        pending.kind = NAV_NONE;
        switch (kind) {
        case NAV_URL:
            snprintf(url, sizeof(url), "%s", pending.url);
            if (pending.frame >= 0)
                load_frame(pending.frame, url, pending.mode);
            else
                go(url, pending.add_history, pending.mode);
            break;
        case NAV_HISTORY:
            go_history(pending.delta);
            break;
        case NAV_REBUILD:
            rebuild();
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Mouse over the page                                                 */

static int link_under_pointer(void)
{
    struct IBox box;
    if (!page_ok || !gadget_box(page_gad, &box))
        return -1;
    return page_link_at(&page, &box, win->MouseX, win->MouseY);
}

/* Over an ismap picture: "?x,y" for where the pointer is, else "". */
static void ismap_suffix(char *out, int outlen)
{
    struct IBox box;
    int x, y;
    out[0] = '\0';
    if (page_ok && gadget_box(page_gad, &box) && page_ismap_point(&page, &box, win->MouseX, win->MouseY, &x, &y))
        snprintf(out, (size_t)outlen, "?%d,%d", x, y);
}

/* ---- Selecting text: drag over words, then Edit > Copy ---- */


static void set_selection(long a, long b)
{
    long f = a < b ? a : b, l = a < b ? b : a;
    if (f == sel_first && l == sel_last)
        return;
    sel_first = f;
    sel_last = l;
    page_set_highlight(&page, f, l);
    refresh_page();
}

static void clear_selection(void)
{
    if (sel_first >= 0) {
        sel_first = sel_last = -1;
        page_set_highlight(&page, -1, -1);
        refresh_page();
    }
}

/* The selected words as text: spaces between words, line breaks at
   breaks and block edges. */
static void copy_selection(void)
{
    const Doc *d = page.doc;
    long i, n = 0, cap;
    char *t;
    if (!d || sel_first < 0) {
        set_status("Select some text first: drag over it with the mouse.", NULL);
        return;
    }
    for (cap = 16, i = sel_first; i <= sel_last && i < d->nitems; i++)
        cap += (long)d->items[i].len + 2;
    if (!(t = malloc((size_t)cap))) {
        set_status("Not enough memory to copy.", NULL);
        return;
    }
    for (i = sel_first; i <= sel_last && i < d->nitems; i++) {
        const DocItem *it = &d->items[i];
        if (it->type == IT_TEXT) {
            if (it->space && n > 0 && t[n - 1] != '\n')
                t[n++] = ' ';
            memcpy(t + n, doc_text(d, it), (size_t)it->len);
            n += (long)it->len;
        } else if ((it->type == IT_BREAK || it->type == IT_BLOCK) && n > 0 && t[n - 1] != '\n') {
            t[n++] = '\n';
        }
    }
    t[n] = '\0';
    if (clip_write(t))
        set_status("Copied the selected text to the clipboard.", NULL);
    else
        set_status("The clipboard couldn't be opened.", NULL);
    free(t);
}

static long item_under_pointer(void)
{
    struct IBox box;
    if (!page_ok || !page.doc || !gadget_box(page_gad, &box))
        return -1;
    return page_item_at(&page, &box, win->MouseX, win->MouseY);
}

static void mouse_moved(void)
{
    if (selecting) {
        long it = item_under_pointer();
        if (it >= 0)
            set_selection(sel_anchor, it);
        return;
    }
    {
    int link = link_under_pointer();
    char where[24];
    ismap_suffix(where, sizeof(where));
    if (link == hover_link && !where[0])
        return;
    hover_link = link;
    if (link >= 0) {
        char url[URL_MAX];
        if (resolve_link(link, url, sizeof(url))) {
            if (strlen(url) + strlen(where) < sizeof(url))
                strcat(url, where);
            show_status(url);
        }
    } else {
        show_status(idle_status);
    }
    }
}

/* ------------------------------------------------------------------ */
/* Live scrolling: the scroller sends IDCMPUPDATE messages while dragged */

static ULONG idcmp_hook_func(struct Hook *hook __asm("a0"),
                             Object *obj __asm("a2"),
                             struct IntuiMessage *msg __asm("a1"))
{
    (void)hook;
    (void)obj;
    if (msg->Class == IDCMP_MOUSEBUTTONS)
        last_qualifier = msg->Qualifier;
    if (msg->Class == IDCMP_IDCMPUPDATE) {
        struct TagItem *tags = (struct TagItem *)msg->IAddress;
        if (GetTagData(GA_ID, 0, tags) == GID_SCROLL)
            scroll_page((long)GetTagData(SCROLLER_Top, (ULONG)page.top, tags), FALSE);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Window                                                              */

/* A toolbar picture, with or without its label. */
static Object *make_tool_image(unsigned i)
{
    return NewObject(icons_class(), NULL,
                     ICONA_Which, prefs.toolbar == TB_TEXT ? -1 : tools[i].icon,
                     ICONA_Label, prefs.toolbar == TB_PICTURES ? NULL : tools[i].label,
                     ICONA_Font, label_font,
                     TAG_END);
}

/* Show toolbar as Pictures / Text / both: swap the button images and let
   the window work out its new layout. */
static void rebuild_toolbar(void)
{
    unsigned i;
    for (i = 0; i < NTOOLS; i++) {
        Object *img = make_tool_image(i), *old = tool_img[i];
        if (!img)
            continue;
        SetGadgetAttrs((struct Gadget *)tool_gad[i], win, NULL, BUTTON_RenderImage, img, TAG_END);
        tool_img[i] = img;
        if (old)
            DisposeObject(old);
    }
    DoMethod(win_obj, WM_RETHINK);
    refresh_page();
    draw_pulse(FALSE);
}

/* ---- ARexx port, and icons dropped on the window ---- */

struct RxsLib *RexxSysBase;
static struct MsgPort *rexx_port, *app_port;
static char rexx_name[20];
static int instance = 1;                 /* WALKABOUT.1, .2... */

static void ports_open(void)
{
    RexxSysBase = (struct RxsLib *)OpenLibrary((CONST_STRPTR)"rexxsyslib.library", 36);
    app_port = CreateMsgPort();
    if (!(rexx_port = CreateMsgPort()))
        return;
    Forbid();
    for (instance = 1; instance < 99; instance++) {
        snprintf(rexx_name, sizeof(rexx_name), "WALKABOUT.%d", instance);
        if (!FindPort((CONST_STRPTR)rexx_name))
            break;
    }
    rexx_port->mp_Node.ln_Name = rexx_name;
    rexx_port->mp_Node.ln_Pri = 0;
    AddPort(rexx_port);
    Permit();
}

static void ports_close(void)
{
    struct Message *m;
    if (rexx_port) {
        RemPort(rexx_port);
        while ((m = GetMsg(rexx_port)) != NULL) {
            ((struct RexxMsg *)m)->rm_Result1 = RC_FATAL;
            ReplyMsg(m);
        }
        DeleteMsgPort(rexx_port);
        rexx_port = NULL;
    }
    if (app_port) {
        while ((m = GetMsg(app_port)) != NULL)
            ReplyMsg(m);
        DeleteMsgPort(app_port);
        app_port = NULL;
    }
    if (RexxSysBase)
        CloseLibrary((struct Library *)RexxSysBase);
    RexxSysBase = NULL;
}

static ULONG ports_sigmask(void)
{
    return (rexx_port ? 1UL << rexx_port->mp_SigBit : 0) | (app_port ? 1UL << app_port->mp_SigBit : 0);
}

/* Handle ARexx commands. Commands that load something are done after the
   reply, so the script isn't kept waiting while a page loads:
     OPEN url (or OPENURL, GOTO)   load url        GETURL     the address
     GETTITLE   the page's title   BACK FORWARD HOME RELOAD STOP
     NEWWINDOW  another window     TOFRONT    window to front
     QUIT */
static void rexx_handle(void)
{
    struct RexxMsg *rm;
    while (rexx_port && (rm = (struct RexxMsg *)GetMsg(rexx_port)) != NULL) {
        static char cmd[URL_MAX + 20], arg[URL_MAX + 20];
        const char *result = NULL, *p = (const char *)rm->rm_Args[0];
        int i = 0, act = 0;
        long rc = RC_OK;
        while (p && *p == ' ')
            p++;
        while (p && *p && *p != ' ' && i < 30) {
            char c = *p++;
            cmd[i++] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
        }
        cmd[i] = '\0';
        while (p && *p == ' ')
            p++;
        snprintf(arg, sizeof(arg), "%s", p ? p : "");
        i = (int)strlen(arg);
        while (i > 0 && (arg[i - 1] == ' ' || arg[i - 1] == '"' || arg[i - 1] == '\''))
            arg[--i] = '\0';
        if (arg[0] == '"' || arg[0] == '\'')
            memmove(arg, arg + 1, strlen(arg));
        if (!strcmp(cmd, "OPEN") || !strcmp(cmd, "OPENURL") || !strcmp(cmd, "GOTO"))
            act = arg[0] ? 1 : (rc = RC_ERROR, 0);
        else if (!strcmp(cmd, "GETURL"))
            result = current_url;
        else if (!strcmp(cmd, "GETTITLE"))
            result = page.doc ? page.doc->title : "";
        else if (!strcmp(cmd, "BACK"))
            act = 2;
        else if (!strcmp(cmd, "FORWARD"))
            act = 3;
        else if (!strcmp(cmd, "HOME"))
            act = 4;
        else if (!strcmp(cmd, "RELOAD"))
            act = 5;
        else if (!strcmp(cmd, "STOP"))
            stop_requested = TRUE;
        else if (!strcmp(cmd, "NEWWINDOW"))
            new_window();
        else if (!strcmp(cmd, "TOFRONT")) {
            if (win) {
                ScreenToFront(win->WScreen);
                WindowToFront(win);
                ActivateWindow(win);
            }
        } else if (!strcmp(cmd, "QUIT"))
            quit_requested = stop_requested = TRUE;
        else
            rc = RC_ERROR;                   /* unknown command */
        rm->rm_Result1 = rc;
        rm->rm_Result2 = 0;
        if (rc == RC_OK && result && (rm->rm_Action & RXFF_RESULT) && RexxSysBase)
            rm->rm_Result2 = (LONG)CreateArgstring((CONST_STRPTR)result, (ULONG)strlen(result));
        ReplyMsg((struct Message *)rm);
        switch (act) {
        case 1: navigate(arg, TRUE); break;
        case 2: go_history(-1); break;
        case 3: go_history(1); break;
        case 4: navigate(prefs.home, TRUE); break;
        case 5: navigate_mode(current_url, FALSE, FETCH_RELOAD); break;
        }
    }
}

/* An icon dropped on the window: open that file (or drawer). */
static void app_handle(void)
{
    struct AppMessage *am;
    while (app_port && (am = (struct AppMessage *)GetMsg(app_port)) != NULL) {
        static char path[512], url[URL_MAX];
        url[0] = '\0';
        if (am->am_NumArgs > 0 && am->am_ArgList[0].wa_Lock &&
            NameFromLock(am->am_ArgList[0].wa_Lock, (STRPTR)path, sizeof(path)) &&
            (!am->am_ArgList[0].wa_Name || !am->am_ArgList[0].wa_Name[0] ||
             AddPart((STRPTR)path, am->am_ArgList[0].wa_Name, sizeof(path))))
            snprintf(url, sizeof(url), "file:///%s", path);
        ReplyMsg((struct Message *)am);
        if (url[0])
            navigate(url, TRUE);
    }
}

static Object *make_window(struct Screen *scr)
{
    Object *toolbar;
    unsigned i;
    LONG width = 680, height = 470;

    label_font = scr->RastPort.Font;

    /* Fit the Workbench screen (e.g. 640x256 PAL or 640x512 interlaced). */
    if (width > scr->Width)
        width = scr->Width;
    if (height > scr->Height - scr->BarHeight - 1)
        height = scr->Height - scr->BarHeight - 1;

    toolbar = HLayoutObject,
        LAYOUT_EvenSize, TRUE,
        LAYOUT_SpaceInner, FALSE,
    End;
    for (i = 0; toolbar && i < NTOOLS; i++) {
        tool_img[i] = make_tool_image(i);
        tool_gad[i] = ButtonObject,
            GA_ID, tools[i].id,
            GA_RelVerify, TRUE,
            GA_Disabled, tools[i].disabled,
            BUTTON_RenderImage, tool_img[i],
        End;
        SetAttrs(toolbar, LAYOUT_AddChild, tool_gad[i], TAG_END);
    }

    return WindowObject,
        WA_Title, "Walkabout",
        WA_ScreenTitle, "Walkabout " VERSION_STR,
        WA_PubScreen, scr,
        WA_Activate, TRUE,
        WA_DragBar, TRUE,
        WA_CloseGadget, TRUE,
        WA_DepthGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SmartRefresh, TRUE,
        WA_ReportMouse, TRUE,
        WA_Width, width,
        WA_Height, height,
        WA_IDCMP, IDCMP_RAWKEY | IDCMP_MOUSEMOVE | IDCMP_MOUSEBUTTONS,
        /* a second copy (New Window) a little down and right of the first */
        WA_Left, 24 * (instance - 1),
        WA_Top, (scr->BarHeight + 1) + 24 * (instance - 1),
        instance > 1 ? TAG_IGNORE : WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_AppPort, app_port,
        app_port ? WINDOW_AppWindow : TAG_IGNORE, TRUE,
        WINDOW_MenuStrip, menu_strip,
        WINDOW_IDCMPHook, &idcmp_hook,
        WINDOW_IDCMPHookBits, IDCMP_IDCMPUPDATE | IDCMP_MOUSEBUTTONS,
        WINDOW_ParentGroup, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, TRUE,

            /* Top area: toolbar and Location bar, the pulser on the right */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, VLayoutObject,
                    LAYOUT_AddChild, toolbar,
                    CHILD_WeightedWidth, 0,
                    LAYOUT_AddChild, url_gad = StringObject,
                        GA_ID, GID_URL,
                        GA_RelVerify, TRUE,
                        GA_TabCycle, TRUE,
                        STRINGA_MaxChars, URL_MAX - 1,
                        STRINGA_TextVal, "",
                    End,
                    CHILD_Label, LabelObject, LABEL_Text, "_Location:", End,
                End,
                LAYOUT_AddChild, pulse_gad = SpaceObject,
                    GA_ID, GID_PULSE,
                    SPACE_MinWidth, PULSE_SIZE + 8,
                    SPACE_MinHeight, PULSE_SIZE + 8,
                End,
                CHILD_WeightedWidth, 0,
            End,
            CHILD_WeightedHeight, 0,

            /* The page */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_SpaceInner, FALSE,
                LAYOUT_BevelStyle, BVS_FIELD,
                LAYOUT_AddChild, page_gad = SpaceObject,
                    GA_ID, GID_PAGE,
                    SPACE_MinWidth, 200,
                    SPACE_MinHeight, 100,
                End,
                LAYOUT_AddChild, scroll_gad = ScrollerObject,
                    GA_ID, GID_SCROLL,
                    GA_RelVerify, TRUE,
                    SCROLLER_Orientation, SORIENT_VERT,
                    SCROLLER_Arrows, TRUE,
                    SCROLLER_ArrowDelta, LINE_STEP,
                    ICA_TARGET, ICTARGET_IDCMP,
                End,
                CHILD_WeightedWidth, 0,
            End,

            /* Status bar */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, status_gad = ButtonObject,
                    GA_ID, GID_STATUS,
                    GA_ReadOnly, TRUE,
                    GA_Text, status_buf[0],
                    BUTTON_Justification, BCJ_LEFT,
                    BUTTON_BevelStyle, BVS_FIELD,
                End,
                LAYOUT_AddChild, fuel_gad = FuelGaugeObject,
                    GA_ID, GID_FUEL,
                    FUELGAUGE_Min, 0,
                    FUELGAUGE_Max, 100,
                    FUELGAUGE_Level, 0,
                    FUELGAUGE_Percent, FALSE,
                    FUELGAUGE_Ticks, 0,
                End,
                CHILD_WeightedWidth, 0,
                CHILD_MinWidth, 100,
            End,
            CHILD_WeightedHeight, 0,
        End,
    End;
}

/* Raw key codes: window.class reports keys raw, before any keymap. */
#define KEY_SPACE     0x40
#define KEY_BACKSPACE 0x41
#define KEY_UP        0x4C
#define KEY_DOWN      0x4D

/* ------------------------------------------------------------------ */
/* Forms                                                               */

static int   pressed_control = -1;      /* button under a mouse press */

static void redraw_control(int ci)
{
    struct IBox box;
    long f = page_control_frag(&page, ci);
    if (f >= 0 && page_ok && gadget_box(page_gad, &box))
        page_draw_frag(&page, win, &box, f);
}

static void set_focus(int ci)
{
    int old = page.forms.focus;
    if (old == ci)
        return;
    page.forms.focus = ci;
    if (old >= 0)
        redraw_control(old);
    if (ci >= 0)
        redraw_control(ci);
}

static BOOL is_text_control(int ci)
{
    int t;
    if (!page.doc || ci < 0 || ci >= page.doc->ncontrols)
        return FALSE;
    t = page.doc->controls[ci].type;
    return t == FC_TEXT || t == FC_PASSWORD || t == FC_TEXTAREA;
}

/* Tab: the next text field on the page (or the first one). */
static void focus_next(void)
{
    int n = page.forms.n, i, ci;
    for (i = 1; i <= n; i++) {
        ci = (page.forms.focus + i + n) % n;
        if (page.forms.focus < 0)
            ci = i - 1;
        if (is_text_control(ci) && page_control_frag(&page, ci) >= 0) {
            set_focus(ci);
            return;
        }
    }
}

static void submit_form(int form, int submitter)
{
    static char action[URL_MAX], target[URL_MAX];
    const Doc *doc = page.doc;
    const char *href;
    char *data;

    if (!doc || form < 0 || form >= doc->nforms)
        return;                         /* a control outside any form */
    {
        static char ferr[300];
        long dlen = -1;
        BOOL multi = doc->forms[form].post && doc->forms[form].multipart;
        if (multi) {
            set_status("Reading the files to send...", NULL);
            data = forms_encode_multipart(&page.forms, doc, form, submitter, page_utf8, &dlen, ferr, sizeof(ferr));
        } else {
            data = forms_encode(&page.forms, doc, form, submitter, page_utf8);
            snprintf(ferr, sizeof(ferr), "Not enough memory to send the form.");
        }
        if (!data) {
            set_status("%s", ferr);
            return;
        }
        if (doc->forms[form].post) {
            post_data_len = dlen;
            post_multipart = multi;
        }
    }
    href = doc_str(doc, doc->forms[form].action);
    if (!href[0])
        snprintf(action, sizeof(action), "%s", current_url);
    else if (!resolve_href(href, action, sizeof(action))) {
        free(data);
        set_status("The form's address isn't valid.", NULL);
        return;
    }
    {
        int k = target_frame(doc_str(doc, doc->forms[form].target));
        if (forms_target(doc, form, action, data, target, sizeof(target))) {
            free(post_data);
            post_data = data;           /* kept until the next POST */
            if (k >= 0)
                navigate_frame(k, target, FETCH_POST);
            else
                navigate_mode(target, TRUE, FETCH_POST);
        } else {
            free(data);
            if (k >= 0)
                navigate_frame(k, target, FETCH_NORMAL);
            else
                navigate(target, TRUE);
        }
    }
}

/* A popup list under a select control; returns the chosen option or -1. */
static int popup_list(int ci, long frag)
{
    const Doc *doc = page.doc;
    const DocControl *c = &doc->controls[ci];
    struct Screen *scr = win->WScreen;
    struct TextFont *tf = scr->RastPort.Font;
    struct Window *pw;
    struct IBox box;
    const Frag *f = &page.layout.frags[frag];
    int lh, rows, w, h, x, y, k, first, hot, result = -1;
    BOOL done = FALSE;
    UWORD *pens = page.dri->dri_Pens;

    if (c->nopts <= 0 || !gadget_box(page_gad, &box))
        return -1;
    lh = tf->tf_YSize + 2;
    w = f->w;
    for (k = 0; k < c->nopts; k++) {
        const char *t = doc_str(doc, doc->options[c->opt_first + k].text);
        int tw = TextLength(&scr->RastPort, (STRPTR)t, (UWORD)strlen(t)) + 12 + (c->multiple ? 14 : 0);
        if (tw > w)
            w = tw;
    }
    if (w > scr->Width)
        w = scr->Width;
    rows = c->nopts;
    if (rows * lh + 4 > scr->Height)
        rows = (scr->Height - 4) / lh;
    h = rows * lh + 4;
    x = win->LeftEdge + box.Left + f->x;
    y = win->TopEdge + box.Top + (int)(f->top - page.top) + f->height;
    if (x + w > scr->Width)
        x = scr->Width - w;
    if (y + h > scr->Height)
        y = win->TopEdge + box.Top + (int)(f->top - page.top) - h;   /* above it instead */
    if (y < 0)
        y = 0;
    if (x < 0)
        x = 0;

    hot = page.forms.f[ci].selected;
    first = hot - rows / 2;
    if (first > c->nopts - rows)
        first = c->nopts - rows;
    if (first < 0)
        first = 0;

    pw = OpenWindowTags(NULL,
                        WA_Left, x, WA_Top, y, WA_Width, w, WA_Height, h,
                        WA_CustomScreen, (ULONG)scr,
                        WA_Borderless, TRUE, WA_Activate, TRUE, WA_RMBTrap, TRUE,
                        WA_ReportMouse, TRUE, WA_SmartRefresh, TRUE,
                        WA_IDCMP, IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW |
                                  IDCMP_RAWKEY | IDCMP_VANILLAKEY,
                        TAG_END);
    if (!pw)
        return -1;
    SetFont(pw->RPort, tf);

    while (!done) {
        struct IntuiMessage *im;
        /* draw */
        SetAPen(pw->RPort, pens[BACKGROUNDPEN]);
        RectFill(pw->RPort, 1, 1, w - 2, h - 2);
        SetAPen(pw->RPort, pens[SHINEPEN]);
        Move(pw->RPort, 0, h - 1);
        Draw(pw->RPort, 0, 0);
        Draw(pw->RPort, w - 1, 0);
        SetAPen(pw->RPort, pens[SHADOWPEN]);
        Draw(pw->RPort, w - 1, h - 1);
        Draw(pw->RPort, 1, h - 1);
        for (k = 0; k < rows; k++) {
            int o = first + k, ty = 2 + k * lh;
            const char *t = doc_str(doc, doc->options[c->opt_first + o].text);
            if (o == hot) {
                SetAPen(pw->RPort, pens[FILLPEN]);
                RectFill(pw->RPort, 2, ty, w - 3, ty + lh - 1);
            }
            SetAPen(pw->RPort, o == hot ? pens[FILLTEXTPEN] : pens[TEXTPEN]);
            if (c->multiple) {
                /* a tick in front of the options that are on */
                if (page.forms.f[ci].opts && page.forms.f[ci].opts[o]) {
                    int by = ty + lh / 2, j;
                    for (j = 0; j < 2; j++) {
                        Move(pw->RPort, 4, by - 1 + j);
                        Draw(pw->RPort, 7, by + 2 + j);
                        Draw(pw->RPort, 12, by - 3 + j);
                    }
                }
                Move(pw->RPort, 20, ty + 1 + tf->tf_Baseline);
            } else {
                Move(pw->RPort, 6, ty + 1 + tf->tf_Baseline);
            }
            Text(pw->RPort, (STRPTR)t, (UWORD)strlen(t));
        }
        if (first > 0 || first + rows < c->nopts) {
            /* more above or below: small marks at the right */
            SetAPen(pw->RPort, pens[TEXTPEN]);
            if (first > 0)
                RectFill(pw->RPort, w - 6, 3, w - 4, 4);
            if (first + rows < c->nopts)
                RectFill(pw->RPort, w - 6, h - 5, w - 4, h - 4);
        }

        WaitPort(pw->UserPort);
        while ((im = (struct IntuiMessage *)GetMsg(pw->UserPort)) != NULL) {
            ULONG cls = im->Class;
            UWORD code = im->Code;
            int my = im->MouseY, mx = im->MouseX;
            ReplyMsg((struct Message *)im);
            switch (cls) {
            case IDCMP_MOUSEMOVE:
                if (mx >= 0 && mx < w) {
                    if (my < 2 && first > 0)
                        first--;                /* pointer above: scroll up */
                    else if (my >= h - 2 && first + rows < c->nopts)
                        first++;
                    if (my >= 2 && my < h - 2)
                        hot = first + (my - 2) / lh;
                }
                break;
            case IDCMP_MOUSEBUTTONS:
                if (code == SELECTUP || code == SELECTDOWN) {
                    if (mx >= 0 && mx < w && my >= 2 && my < h - 2) {
                        if (code == SELECTUP) {
                            result = first + (my - 2) / lh;
                            if (c->multiple && result < c->nopts) {
                                /* stays open: each click turns one on or off */
                                forms_toggle_option(&page.forms, doc, ci, result);
                                result = -1;
                            } else {
                                done = TRUE;
                            }
                        }
                    } else if (code == SELECTDOWN) {
                        done = TRUE;            /* a click outside: no change */
                    }
                }
                break;
            case IDCMP_INACTIVEWINDOW:
                done = TRUE;
                break;
            case IDCMP_RAWKEY:
                if (code == 0x4C && hot > 0) hot--;
                if (code == 0x4D && hot < c->nopts - 1) hot++;
                if (hot < first) first = hot;
                if (hot >= first + rows) first = hot - rows + 1;
                break;
            case IDCMP_VANILLAKEY:
                if (code == 13 && !c->multiple) {
                    result = hot;
                    done = TRUE;
                } else if (code == ' ' && c->multiple) {
                    forms_toggle_option(&page.forms, doc, ci, hot);
                } else if (code == 13 || code == 27) {
                    done = TRUE;
                }
                break;
            }
        }
    }
    CloseWindow(pw);
    if (result >= c->nopts)
        result = -1;
    return result;
}

/* A mouse press on the page: form controls react, and a click anywhere
   else takes the focus out of a text field. Returns TRUE if a control
   took it. */
static BOOL control_press(void)
{
    struct IBox box;
    long frag;
    int ci;
    const DocControl *c;

    pressed_control = -1;
    if (!page_ok || !page.doc || !gadget_box(page_gad, &box))
        return FALSE;
    ci = page_control_at(&page, &box, win->MouseX, win->MouseY, &frag);
    if (ci < 0) {
        set_focus(-1);
        return FALSE;
    }
    c = &page.doc->controls[ci];
    switch (c->type) {
    case FC_TEXT:
    case FC_PASSWORD:
    case FC_TEXTAREA:
        page.forms.f[ci].cursor = page_field_point(&page, &box, frag, win->MouseX, win->MouseY);
        set_focus(ci);
        redraw_control(ci);
        break;
    case FC_CHECKBOX:
    case FC_RADIO:
        set_focus(-1);
        forms_click(&page.forms, page.doc, ci);
        if (c->type == FC_RADIO) {
            int k;
            for (k = 0; k < page.forms.n; k++)
                if (page.doc->controls[k].type == FC_RADIO && page.doc->controls[k].form == c->form)
                    redraw_control(k);
        } else {
            redraw_control(ci);
        }
        break;
    case FC_SELECT: {
        int chosen;
        set_focus(-1);
        chosen = popup_list(ci, frag);
        if (chosen >= 0)
            page.forms.f[ci].selected = (short)chosen;
        if (chosen >= 0 || c->multiple)
            redraw_control(ci);
        break;
    }
    case FC_FILE: {
        /* choose the file to send */
        static char drawer[256], path[512];
        struct FileRequester *fr;
        set_focus(-1);
        fr = AllocAslRequestTags(ASL_FileRequest, ASLFR_Window, (ULONG)win, ASLFR_SleepWindow, TRUE,
                                 ASLFR_TitleText, (ULONG)"Choose a file to send",
                                 ASLFR_InitialDrawer, (ULONG)drawer, ASLFR_RejectIcons, TRUE, TAG_END);
        if (fr) {
            if (AslRequestTags(fr, TAG_END) && fr->fr_File && fr->fr_File[0]) {
                snprintf(drawer, sizeof(drawer), "%s", (const char *)fr->fr_Drawer);
                snprintf(path, sizeof(path), "%s", (const char *)fr->fr_Drawer);
                if (AddPart((STRPTR)path, fr->fr_File, sizeof(path)))
                    forms_set_file(&page.forms, ci, path);
                redraw_control(ci);
            }
            FreeAslRequest(fr);
        }
        break;
    }
    default:                            /* buttons act when let go over them */
        set_focus(-1);
        pressed_control = ci;
        if (c->image) {
            int cx, cy;
            page_picture_point(&page, &box, frag, win->MouseX, win->MouseY, &cx, &cy);
            page.forms.f[ci].click_x = (short)cx;
            page.forms.f[ci].click_y = (short)cy;
        }
        break;
    }
    return TRUE;
}

static void control_release(void)
{
    struct IBox box;
    long frag;
    int ci, form;
    if (pressed_control < 0 || !page.doc || !gadget_box(page_gad, &box))
        return;
    ci = page_control_at(&page, &box, win->MouseX, win->MouseY, &frag);
    if (ci == pressed_control) {
        form = page.doc->controls[ci].form;
        if (page.doc->controls[ci].type == FC_SUBMIT) {
            submit_form(form, ci);
        } else if (page.doc->controls[ci].type == FC_RESET && form >= 0) {
            int k;
            forms_reset(&page.forms, page.doc, form);
            for (k = 0; k < page.forms.n; k++)
                if (page.doc->controls[k].form == form)
                    redraw_control(k);
        }
    }
    pressed_control = -1;
}

/* A typed character (VANILLAKEY). Returns TRUE if a text field took it. */
static BOOL control_char(UWORD c)
{
    int ci = page.forms.focus, r, key;
    if (ci < 0 || !page.doc)
        return FALSE;
    if (c == 27) {                      /* Esc: out of the field */
        set_focus(-1);
        return TRUE;
    }
    if (c == 9) {
        focus_next();
        return TRUE;
    }
    key = c == 13 ? FK_RETURN : c == 8 ? FK_BACKSPACE : c == 127 ? FK_DELETE : c;
    r = forms_key(&page.forms, page.doc, key);
    if (r == FORMS_CHANGED)
        redraw_control(ci);
    else if (r == FORMS_SUBMIT)
        submit_form(page.doc->controls[ci].form, -1);
    return TRUE;
}

/* Cursor keys for the focused field. */
static BOOL control_rawkey(UWORD code)
{
    int ci = page.forms.focus, key;
    if (ci < 0 || !page.doc)
        return FALSE;
    if (code == 0x4F) key = FK_LEFT;
    else if (code == 0x4E) key = FK_RIGHT;
    else if ((code == 0x4C || code == 0x4D) && page.doc->controls[ci].type == FC_TEXTAREA)
        key = code == 0x4C ? FK_UP : FK_DOWN;
    else return FALSE;
    if (forms_key(&page.forms, page.doc, key) == FORMS_CHANGED)
        redraw_control(ci);
    return TRUE;
}

static void handle_key(UWORD code)
{
    struct IBox box;
    long pagestep;

    if (!gadget_box(page_gad, &box))
        return;
    pagestep = box.Height - LINE_STEP;
    if (pagestep < LINE_STEP)
        pagestep = LINE_STEP;

    if (control_rawkey(code))
        return;
    switch (code) {
    case KEY_UP:        scroll_page(page.top - LINE_STEP, TRUE); break;
    case KEY_DOWN:      scroll_page(page.top + LINE_STEP, TRUE); break;
    case KEY_SPACE:     scroll_page(page.top + pagestep, TRUE); break;
    case KEY_BACKSPACE: scroll_page(page.top - pagestep, TRUE); break;
    }
}

/* "Open": put the cursor in the Location field. */
static void activate_location(void)
{
    ActivateGadget((struct Gadget *)url_gad, win, NULL);
}

/* Tick or untick a menu item. */
static void set_menu_enabled(ULONG id, BOOL on)
{
    struct Menu *m;
    struct MenuItem *it;
    if (!win || !win->MenuStrip)
        return;
    for (m = win->MenuStrip; m; m = m->NextMenu)
        for (it = m->FirstItem; it; it = it->NextItem)
            if ((ULONG)GTMENUITEM_USERDATA(it) == id) {
                struct Menu *strip = win->MenuStrip;
                if (!(it->Flags & ITEMENABLED) == !on)
                    return;
                ClearMenuStrip(win);
                if (on)
                    it->Flags |= ITEMENABLED;
                else
                    it->Flags &= ~ITEMENABLED;
                ResetMenuStrip(win, strip);   /* ClearMenuStrip forgot it */
                return;
            }
}

static void set_menu_check(ULONG id, BOOL on)
{
    struct Menu *m;
    struct MenuItem *it;
    if (!win || !win->MenuStrip)
        return;
    for (m = win->MenuStrip; m; m = m->NextMenu)
        for (it = m->FirstItem; it; it = it->NextItem)
            if ((ULONG)GTMENUITEM_USERDATA(it) == id) {
                struct Menu *strip = win->MenuStrip;
                ClearMenuStrip(win);
                if (on)
                    it->Flags |= CHECKED;
                else
                    it->Flags &= ~CHECKED;
                ResetMenuStrip(win, strip);   /* ClearMenuStrip forgot it */
                return;
            }
}

static void open_prefs(int tab)
{
    const char *why = NULL;
    if (prefswin_open(win->WScreen, &prefs, tab, &why) != 0)
        set_status("%s", why);
}

/* New settings from the Preferences window. */
static void apply_prefs(const Prefs *np, BOOL save)
{
    Prefs old = prefs;
    prefs = *np;
    if (!store_prefs(save) && save)
        set_status("Couldn't save the settings to ENVARC:.", NULL);
    set_menu_check(MID_AUTOIMG, prefs.auto_images);
    set_menu_check(MID_ANIMATE, prefs.animate);
    cache_setup(prefs.mem_cache_kb, prefs.disk_cache_kb, home_path(prefs.cache_dir));
    http_use_cookies(&cookie_jar, prefs.cookies);
    if (old.toolbar != prefs.toolbar)
        rebuild_toolbar();
    page_prefs_changed(&page);
    if (old.use_css != prefs.use_css)
        build_page();                    /* parsed again, with or without CSS */
    if (strcmp(old.download_dir, prefs.download_dir) != 0)
        save_drawer[0] = '\0';          /* offer the new folder next time */
    refresh_page();
    update_nav_buttons();
}

static void handle_menu(UWORD code)
{
    while (code != MENUNULL && win) {
        struct MenuItem *item = ItemAddress(win->MenuStrip, code);
        ULONG id;
        if (!item)
            break;
        id = (ULONG)GTMENUITEM_USERDATA(item);
        switch (id) {
        case MID_OPEN:    activate_location(); break;
        case MID_SAVEAS:  save_page(); break;
        case MID_SENDMAIL: send_mail(); break;
        case MID_NEWWIN:  new_window(); break;
        case MID_COPY:    copy_selection(); break;
        case MID_SELALL:
            if (page.doc && page.doc->nitems > 0) {
                sel_anchor = 0;
                set_selection(0, page.doc->nitems - 1);
            }
            break;
        case MID_HISTORY: navigate("about:history", TRUE); break;
        case MID_CHOOSEMAIL: choose_mail_program(); break;
        case MID_PRINT:   print_document(); break;
        case MID_FIND:    open_find(); break;
        case MID_FINDNEXT: find_next(); break;
        case MID_ADDBM:   add_bookmark(); break;
        case MID_VIEWBM:  navigate("about:bookmarks", TRUE); break;
        case MID_RELOAD:  navigate_mode(current_url, FALSE, FETCH_RELOAD); break;
        case MID_QUIT:    quit_requested = TRUE; stop_requested = TRUE; break;
        case MID_FRAMESOURCE:
            show_frame_source = (item->Flags & CHECKED) != 0;
            if (show_frame_source && show_source) {
                show_source = FALSE;
                set_menu_check(MID_SOURCE, FALSE);
            }
            if (loading_images) {
                pending.kind = NAV_REBUILD;
                stop_requested = TRUE;
            } else if (!loading) {
                rebuild();
            }
            break;
        case MID_SOURCE:
            show_source = (item->Flags & CHECKED) != 0;
            if (show_source && show_frame_source) {
                show_frame_source = FALSE;
                set_menu_check(MID_FRAMESOURCE, FALSE);
            }
            if (loading_images) {
                pending.kind = NAV_REBUILD;   /* stop the images first */
                stop_requested = TRUE;
            } else if (!loading) {
                rebuild();
            }                                 /* (a page still loading will use the new setting) */
            break;
        case MID_BACK:    navigate_history(-1); break;
        case MID_FORWARD: navigate_history(1); break;
        case MID_HOME:    navigate(prefs.home, TRUE); break;
        case MID_ABOUT:   navigate("about:new", TRUE); break;
        case MID_AUTOIMG: prefs.auto_images = (item->Flags & CHECKED) != 0; break;
        case MID_ANIMATE:
            prefs.animate = (item->Flags & CHECKED) != 0;
            if (prefs.animate)
                set_status("Animated pictures play on pages loaded from now on.", NULL);
            anim_kick();                  /* stops them when off */
            break;
        case MID_PREFS:    open_prefs(PTAB_APPEARANCE); break;
        case MID_NETPREFS: open_prefs(PTAB_NETWORK); break;
        case MID_SAVEOPTS:
            set_status(store_prefs(TRUE) ? "Options saved." : "Couldn't save the options to ENVARC:.", NULL);
            break;
        default:
            if (id == MID_HELPPAGE)
                navigate("about:help", TRUE);
            else if (id == MID_WHATSNEW)
                navigate("about:new", TRUE);
            else if (id >= MID_BM && id < MID_BM + (ULONG)bookmarks.n)
                navigate(bookmarks.items[id - MID_BM].url, TRUE);
            break;
        }
        code = item->NextSelect;
    }
}

/* One input event, from the main loop or while loading. */
static void handle_input(ULONG result, UWORD code)
{
    switch (result & WMHI_CLASSMASK) {
    case WMHI_CLOSEWINDOW:
        quit_requested = TRUE;
        stop_requested = TRUE;
        break;

    case WMHI_GADGETUP:
        switch (result & WMHI_GADGETMASK) {
        case GID_URL:
            if (code != 9 && code != 0x5F)       /* not Tab or Help */
                go_location_bar();
            break;
        case GID_BACK:    navigate_history(-1); break;
        case GID_FORWARD: navigate_history(1); break;
        case GID_HOME:    navigate(prefs.home, TRUE); break;
        case GID_RELOAD:  navigate_mode(current_url, FALSE, FETCH_RELOAD); break;
        case GID_OPEN:    activate_location(); break;
        case GID_PRINT:   print_document(); break;
        case GID_FIND:    open_find(); break;
        case GID_STOP:    stop_requested = TRUE; break;
        case GID_IMAGES:
            if (!loading) {
                page_images_reset_failed(&page);
                load_images();
            }
            break;
        case GID_SCROLL: {
            ULONG top = 0;
            GetAttr(SCROLLER_Top, scroll_gad, &top);
            scroll_page((long)top, FALSE);
            break;
        }
        }
        break;

    case WMHI_MOUSEMOVE:
        mouse_moved();
        break;

    case WMHI_MOUSEBUTTONS:
        if (code == SELECTDOWN) {
            if (nframes > 0 && page.doc && !show_frame_source) {
                struct IBox box;
                long item = page_ok && gadget_box(page_gad, &box)
                            ? page_item_at(&page, &box, win->MouseX, win->MouseY) : -1;
                int k = item >= 0 ? doc_frame_of_item(page.doc, item) : -1;
                if (k >= 0)
                    last_frame = k;
            }
            pressed_link = control_press() ? -1 : link_under_pointer();
            if (pressed_link < 0 && pressed_control < 0) {
                /* on plain text: start selecting from this word */
                clear_selection();
                sel_anchor = item_under_pointer();
                selecting = sel_anchor >= 0;
            }
        } else if (code == SELECTUP && selecting) {
            long it = item_under_pointer();
            if (it >= 0 && it != sel_anchor)
                set_selection(sel_anchor, it);    /* where the drag ended */
            selecting = FALSE;
            if (sel_first >= 0)
                set_status("Edit > Copy (Amiga-C) copies the selected text.", NULL);
        } else if (code == SELECTUP) {
            int link = link_under_pointer();
            control_release();
            if (link >= 0 && link == pressed_link) {
                /* Shift-click: save what the link points to */
                save_next = (last_qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
                follow_link(link);
            }
            pressed_link = -1;
        }
        break;

    case WMHI_MENUPICK:
        handle_menu(code);
        break;

    case WMHI_RAWKEY: {
        /* window.class gives raw codes; the keymap turns them into
           characters (cursor keys and such give none, or a sequence) */
        UWORD raw = code & WMHI_KEYMASK;
        struct InputEvent *ie = NULL;
        char buf[8];
        LONG n = 0;
        if (!(raw & 0x80) && KeymapBase) {
            GetAttr(WINDOW_InputEvent, win_obj, (ULONG *)&ie);
            if (ie) {
                struct InputEvent one = *ie;
                one.ie_NextEvent = NULL;
                n = MapRawKey(&one, (STRPTR)buf, sizeof(buf), NULL);
            }
        }
        if (n == 1) {
            UBYTE c = (UBYTE)buf[0];
            if (control_char(c))
                break;
            if (c == ' ')
                handle_key(KEY_SPACE);
            else if (c == 8)
                handle_key(KEY_BACKSPACE);
            else if (c == 9)
                focus_next();
        } else {
            handle_key(raw);
        }
        break;
    }

    case WMHI_NEWSIZE:
        refresh_page();
        draw_pulse(FALSE);
        break;
    }
}

static void event_loop(void)
{
    ULONG sigmask = 0, sigs, result;
    UWORD code;

    GetAttr(WINDOW_SigMask, win_obj, &sigmask);

    while (!quit_requested) {
        ULONG psig = prefswin_sigmask(), fsig = findwin_sigmask(), tsig = timer_sigmask(), xsig = ports_sigmask();
        ULONG asig = anim_sigmask();
        sigs = Wait(sigmask | psig | fsig | tsig | xsig | asig | SIGBREAKF_CTRL_C);
        if (asig && (sigs & asig))
            anim_tick();
        if (sigs & SIGBREAKF_CTRL_C)
            break;
        if (sigs & xsig) {
            rexx_handle();
            app_handle();
        }
        if (tsig && (sigs & tsig)) {
            refresh_due();
            process_pending();
        }

        if (fsig && (sigs & fsig)) {
            char old_text[sizeof(find_text)];
            BOOL old_case = find_case;
            strcpy(old_text, find_text);
            if (findwin_handle(find_text, sizeof(find_text), &find_case) == FW_FIND) {
                if (strcmp(old_text, find_text) != 0 || old_case != find_case) {
                    find_pos = -1;            /* new search: from the view */
                    page_set_highlight(&page, -1, -1);
                }
                find_next();
            }
        }
        if (psig && (sigs & psig)) {
            Prefs np;
            switch (prefswin_handle(&np)) {
            case PW_SAVE: apply_prefs(&np, TRUE); break;
            case PW_USE:  apply_prefs(&np, FALSE); break;
            }
        }

        while (!quit_requested && (result = RA_HandleInput(win_obj, &code)) != WMHI_LASTMSG) {
            handle_input(result, code);
            process_pending();
        }
    }
}

/* ------------------------------------------------------------------ */

static struct Library *open_class(const char *name, ULONG version)
{
    struct Library *lib = OpenLibrary((CONST_STRPTR)name, version);
    if (!lib)
        printf("Walkabout needs %s version %lu or newer (part of AmigaOS 3.2).\n", name, (unsigned long)version);
    return lib;
}

static BOOL open_libs(void)
{
    if (!(WindowBase    = open_class("window.class", 44))) return FALSE;
    if (!(LayoutBase    = open_class("gadgets/layout.gadget", 44))) return FALSE;
    if (!(ButtonBase    = open_class("gadgets/button.gadget", 44))) return FALSE;
    if (!(StringBase    = open_class("gadgets/string.gadget", 44))) return FALSE;
    if (!(SpaceBase     = open_class("gadgets/space.gadget", 44))) return FALSE;
    if (!(ScrollerBase  = open_class("gadgets/scroller.gadget", 44))) return FALSE;
    if (!(FuelGaugeBase = open_class("gadgets/fuelgauge.gadget", 44))) return FALSE;
    if (!(LabelBase     = open_class("images/label.image", 44))) return FALSE;
    /* Optional: without diskfont the screen font is used for everything;
       without a TCP/IP stack only the built-in pages work. */
    DiskfontBase = OpenLibrary((CONST_STRPTR)"diskfont.library", 39);
    DataTypesBase = OpenLibrary((CONST_STRPTR)"datatypes.library", 39);   /* images */
    SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4);
    return TRUE;
}

static void close_libs(void)
{
    http_close_idle();
    tls_cleanup();
    ports_close();                  /* before the TCP/IP stack goes */
    if (SocketBase)    CloseLibrary(SocketBase);
    if (DataTypesBase) CloseLibrary(DataTypesBase);
    if (DiskfontBase)  CloseLibrary(DiskfontBase);
    if (LabelBase)     CloseLibrary(LabelBase);
    if (FuelGaugeBase) CloseLibrary(FuelGaugeBase);
    if (ScrollerBase)  CloseLibrary(ScrollerBase);
    if (SpaceBase)     CloseLibrary(SpaceBase);
    if (StringBase)    CloseLibrary(StringBase);
    if (ButtonBase)    CloseLibrary(ButtonBase);
    if (LayoutBase)    CloseLibrary(LayoutBase);
    if (WindowBase)    CloseLibrary(WindowBase);
}

static void free_tool_images(void)
{
    unsigned t;
    for (t = 0; t < NTOOLS; t++)
        if (tool_img[t]) {
            DisposeObject(tool_img[t]);     /* buttons don't free render images */
            tool_img[t] = NULL;
        }
}

/* ---- Download mode: "Walkabout DOWNLOAD url file", started by the
   browser to save a file while you go on browsing ---- */

typedef struct {
    HttpSink base;
    BPTR fh;
} FileSink;

static struct Window *dl_win;
static char dl_name[64];

static int dl_want(HttpSink *s, const char *url, const char *headers)
{
    (void)s; (void)url; (void)headers;
    return 1;                            /* whatever it is */
}

static int dl_write(HttpSink *s, const char *data, long len)
{
    return Write(((FileSink *)s)->fh, (APTR)data, len) != len;
}

static void dl_show(long got, long total, const char *what)
{
    struct RastPort *rp;
    char line[120];
    int w, x0, y0, bw;
    if (!dl_win)
        return;
    x0 = dl_win->BorderLeft + 8;
    y0 = dl_win->BorderTop + 4;
    bw = dl_win->Width - dl_win->BorderLeft - dl_win->BorderRight - 16;
    rp = dl_win->RPort;
    if (what)
        snprintf(line, sizeof(line), "%s", what);
    else if (total > 0)
        snprintf(line, sizeof(line), "%s: %ld of %ld KB", dl_name, (got + 1023) / 1024, (total + 1023) / 1024);
    else
        snprintf(line, sizeof(line), "%s: %ld KB", dl_name, (got + 1023) / 1024);
    SetAPen(rp, 0);
    RectFill(rp, x0, y0, x0 + bw, y0 + rp->TxHeight + 1);
    SetAPen(rp, 1);
    Move(rp, x0, y0 + rp->TxBaseline + 1);
    Text(rp, (STRPTR)line, (UWORD)strlen(line));
    y0 += rp->TxHeight + 6;
    SetAPen(rp, 1);
    Move(rp, x0, y0); Draw(rp, x0 + bw, y0); Draw(rp, x0 + bw, y0 + 10);
    Draw(rp, x0, y0 + 10); Draw(rp, x0, y0);
    w = total > 0 ? (int)((double)got * (bw - 2) / total) : 0;
    if (w > bw - 2)
        w = bw - 2;
    SetAPen(rp, 3);
    if (w > 0)
        RectFill(rp, x0 + 1, y0 + 1, x0 + w, y0 + 9);
    SetAPen(rp, 0);
    if (w < bw - 2)
        RectFill(rp, x0 + 1 + (w > 0 ? w : 0), y0 + 1, x0 + bw - 1, y0 + 9);
}

/* Progress, and the close gadget as Cancel. */
static int dl_progress(void *ud, long got, long total)
{
    struct IntuiMessage *m;
    int stop = 0;
    (void)ud;
    while (dl_win && (m = (struct IntuiMessage *)GetMsg(dl_win->UserPort)) != NULL) {
        if (m->Class == IDCMP_CLOSEWINDOW)
            stop = 1;
        ReplyMsg((struct Message *)m);
    }
    dl_show(got, total, NULL);
    return stop;
}

static int download_mode(const char *url, const char *path)
{
    static char final_url[URL_MAX], err[300];
    struct Screen *scr = LockPubScreen(NULL);
    HttpResponse resp;
    FileSink fs;
    int rc;

    snprintf(dl_name, sizeof(dl_name), "%.60s", FilePart((STRPTR)path));
    if (scr) {
        static char title[96];
        snprintf(title, sizeof(title), "Walkabout: saving %.60s", dl_name);
        dl_win = OpenWindowTags(NULL, WA_Title, (ULONG)title, WA_Width, 380,
                                WA_Height, scr->WBorTop + scr->Font->ta_YSize + 1 + scr->RastPort.TxHeight + 34,
                                WA_Left, (scr->Width - 380) / 2, WA_Top, scr->BarHeight + 40,
                                WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
                                WA_IDCMP, IDCMP_CLOSEWINDOW, WA_PubScreen, (ULONG)scr,
                                WA_NoCareRefresh, TRUE, WA_Activate, FALSE, TAG_END);
        UnlockPubScreen(NULL, scr);
    }
    memset(&fs, 0, sizeof(fs));
    if (!(fs.fh = Open((CONST_STRPTR)path, MODE_NEWFILE))) {
        if (dl_win) {
            dl_show(0, 0, "The file couldn't be created.");
            Delay(150);
        }
        rc = -1;
    } else {
        fs.base.want = dl_want;
        fs.base.write = dl_write;
        http_set_sink(&fs.base);
        dl_show(0, 0, NULL);
        rc = http_get(url, &resp, final_url, sizeof(final_url), err, sizeof(err), dl_progress, NULL);
        Close(fs.fh);
        if (rc == 0 && resp.status < 400) {
            char msg[120];
            snprintf(msg, sizeof(msg), "%s: saved, %ld KB.", dl_name, (fs.base.written + 1023) / 1024);
            dl_show(fs.base.written, fs.base.written, msg);
            http_free(&resp);
            Delay(100);                  /* long enough to read */
        } else {
            DeleteFile((CONST_STRPTR)path);
            if (rc == 0)
                http_free(&resp);
            if (dl_win) {
                char msg[160];
                snprintf(msg, sizeof(msg), rc > 0 ? "Cancelled; the unfinished file was removed." :
                         "Failed: %.120s", err);
                dl_show(0, 0, msg);
                Delay(rc > 0 ? 50 : 200);
            }
            rc = rc ? rc : -1;
        }
    }
    if (dl_win)
        CloseWindow(dl_win);
    dl_win = NULL;
    http_close_idle();
    tls_cleanup();
    return rc == 0 ? RETURN_OK : RETURN_WARN;
}

int main(int argc, char **argv)
{
    int i;
    struct Screen *scr;

    if (!open_libs()) {
        close_libs();
        return RETURN_FAIL;
    }
    {
        /* where this program is, so File > New Window can start it again */
        char name[256];
        name[0] = '\0';
        if (argc > 0)
            GetProgramName((STRPTR)name, sizeof(name));
        else if (argv && ((struct WBStartup *)argv)->sm_NumArgs > 0)
            snprintf(name, sizeof(name), "%s", (const char *)((struct WBStartup *)argv)->sm_ArgList[0].wa_Name);
        if (name[0] && NameFromLock(GetProgramDir(), (STRPTR)program_path, sizeof(program_path)) &&
            !AddPart((STRPTR)program_path, FilePart((STRPTR)name), sizeof(program_path)))
            program_path[0] = '\0';
        if (!name[0])
            program_path[0] = '\0';
    }

    idcmp_hook.h_Entry = (void *)idcmp_hook_func;
    timer_setup();
    anim_setup();

    load_prefs();
    http_use_prefs(&prefs);
    {
        /* the Amiga clock is local time; cookies expire in UTC */
        struct Library *LocaleBase = OpenLibrary((CONST_STRPTR)"locale.library", 38);
        if (LocaleBase) {
            struct Locale *loc = OpenLocale(NULL);
            if (loc) {
                http_set_gmt_offset(loc->loc_GMTOffset);
                CloseLocale(loc);
            }
            CloseLibrary(LocaleBase);
        }
    }
    load_cookies();
    http_use_cookies(&cookie_jar, prefs.cookies);
    if (argc == 4 && !strcmp(argv[1], "DOWNLOAD")) {
        int r = download_mode(argv[2], argv[3]);
        anim_cleanup();
        timer_cleanup();
        close_libs();
        return r;
    }
    cache_setup(prefs.mem_cache_kb, prefs.disk_cache_kb, home_path(prefs.cache_dir));
    {
        /* Start the Auto Load Images item ticked or not, from the settings. */
        struct NewMenu *nm;
        for (nm = menus; nm->nm_Type != NM_END; nm++)
            if ((ULONG)nm->nm_UserData == MID_AUTOIMG) {
                if (prefs.auto_images)
                    nm->nm_Flags |= CHECKED;
                else
                    nm->nm_Flags &= ~CHECKED;
            }
    }

    scr = LockPubScreen(NULL);
    if (!scr) {
        close_libs();
        return RETURN_FAIL;
    }
    load_bookmarks();
    visual_info = GetVisualInfo(scr, TAG_END);
    menu_strip = visual_info ? make_menus() : NULL;
    if (icons_init(scr) != 0) {
        printf("Walkabout could not set up its toolbar icons.\n");
        UnlockPubScreen(NULL, scr);
        close_libs();
        return RETURN_FAIL;
    }

    ports_open();
    win_obj = make_window(scr);
    if (!win_obj || !(win = (struct Window *)RA_OpenWindow(win_obj))) {
        printf("Walkabout could not open its window.\n");
        if (win_obj)
            DisposeObject(win_obj);
        free_tool_images();
        icons_free();
        UnlockPubScreen(NULL, scr);
        close_libs();
        return RETURN_FAIL;
    }
    UnlockPubScreen(NULL, scr);           /* the open window keeps the screen */

    dri = GetScreenDrawInfo(win->WScreen);
    page_ok = page_init(&page, win->WScreen, dri, &prefs) == 0;
    pulse_ok = pulse_init(&pulse, win->WScreen, PULSE_SIZE) == 0;
    draw_pulse(FALSE);

    go(argc > 1 ? argv[1] : prefs.start == START_BLANK ? "about:blank" : prefs.home, TRUE, FETCH_NORMAL);
    process_pending();
    if (!SocketBase)
        set_status("No TCP/IP stack found. Only built-in pages will work.", NULL);

    event_loop();

    if (pulse_ok)
        pulse_free(&pulse);
    if (page_ok)
        page_free(&page);
    if (dri)
        FreeScreenDrawInfo(win->WScreen, dri);
    DisposeObject(win_obj);               /* closes the window and frees the gadgets */
    if (menu_strip)
        FreeMenus(menu_strip);
    if (visual_info)
        FreeVisualInfo(visual_info);
    bm_free(&bookmarks);
    save_cookies();
    cookies_free(&cookie_jar);
    free(bm_page_text);
    free(post_data);
    free_tool_images();
    icons_free();
    findwin_close();
    prefswin_close();
    anim_stop();
    timer_cleanup();
    anim_cleanup();
    cache_shutdown();
    free(source);
    for (i = 0; i < nvisited; i++)
        free(visited[i]);
    for (i = 0; i < hist_count; i++)
        free(history[i]);
    close_libs();
    return RETURN_OK;
}
