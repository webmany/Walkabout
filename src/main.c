/* BoingBrowse - a web browser for AmigaOS 3.2
 *
 * The window follows the layout of mid-90s browsers: an icon toolbar, a
 * Location bar, a throbber (here a spinning Boing Ball) in the top-right,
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
#include "boing.h"
#include "icons.h"
#include "icons_data.h"

#define VERSION_STR "0.3"
static const char version_tag[] __attribute__((used)) = "$VER: BoingBrowse " VERSION_STR " (31.12.2026)";

/* Programs started with Run get the Shell's stack (often only 4 KB).
   libnix's startup code moves us onto a stack at least this big. */
unsigned long __stack = 65536;

#define HOME_URL    "about:home"
#define URL_MAX     2048
#define HISTORY_MAX 64
#define BOING_SIZE  40
#define LINE_STEP   16       /* pixels per cursor key / scroller arrow */

/* Libraries we open ourselves. exec, dos, intuition, graphics, layers and
   utility are opened automatically by libnix. */
struct Library *WindowBase, *LayoutBase, *ButtonBase, *StringBase, *SpaceBase,
               *ScrollerBase, *FuelGaugeBase, *LabelBase, *SocketBase, *DiskfontBase,
               *DataTypesBase;

enum {
    GID_BACK = 1, GID_FORWARD, GID_HOME, GID_RELOAD, GID_IMAGES, GID_OPEN,
    GID_PRINT, GID_FIND, GID_STOP,
    GID_URL, GID_BOING, GID_PAGE, GID_SCROLL, GID_STATUS, GID_FUEL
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

/* Directory menu: label and address. */
static const struct { const char *label; const char *url; } directory[] = {
    { "What's New?", "about:new" },
    { "Aminet",      "http://aminet.net/" },
    { "68k News",    "http://68k.news/" },
    { "Net Search",  "http://frogfind.com/" },
    { "Help",        "about:help" },
};
#define NDIR (sizeof(directory) / sizeof(directory[0]))

enum {
    MID_OPEN = 1, MID_RELOAD, MID_QUIT, MID_SOURCE, MID_BACK, MID_FORWARD, MID_HOME,
    MID_ABOUT, MID_AUTOIMG, MID_TOOLTEXT, MID_DIR = 100
};

static struct NewMenu menus[] = {
    { NM_TITLE, (STRPTR)"File",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Open Location...",     (STRPTR)"L", 0, 0, (APTR)MID_OPEN },
    { NM_ITEM,  NM_BARLABEL,                    NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Quit",                 (STRPTR)"Q", 0, 0, (APTR)MID_QUIT },
    { NM_TITLE, (STRPTR)"View",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Reload",               (STRPTR)"R", 0, 0, (APTR)MID_RELOAD },
    { NM_ITEM,  (STRPTR)"Document Source",      (STRPTR)"U", CHECKIT | MENUTOGGLE, 0, (APTR)MID_SOURCE },
    { NM_TITLE, (STRPTR)"Go",                   NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Back",                 (STRPTR)"[", 0, 0, (APTR)MID_BACK },
    { NM_ITEM,  (STRPTR)"Forward",              (STRPTR)"]", 0, 0, (APTR)MID_FORWARD },
    { NM_ITEM,  (STRPTR)"Home",                 (STRPTR)"H", 0, 0, (APTR)MID_HOME },
    { NM_TITLE, (STRPTR)"Options",              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Show Toolbar Text",    NULL, CHECKIT | MENUTOGGLE, 0, (APTR)MID_TOOLTEXT },
    { NM_ITEM,  (STRPTR)"Auto Load Images",     NULL, CHECKIT | MENUTOGGLE | CHECKED, 0, (APTR)MID_AUTOIMG },
    { NM_TITLE, (STRPTR)"Directory",            NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"What's New?",          NULL, 0, 0, (APTR)(MID_DIR + 0) },
    { NM_ITEM,  (STRPTR)"Aminet",               NULL, 0, 0, (APTR)(MID_DIR + 1) },
    { NM_ITEM,  (STRPTR)"68k News",             NULL, 0, 0, (APTR)(MID_DIR + 2) },
    { NM_ITEM,  (STRPTR)"Net Search",           NULL, 0, 0, (APTR)(MID_DIR + 3) },
    { NM_ITEM,  (STRPTR)"Help",                 NULL, 0, 0, (APTR)(MID_DIR + 4) },
    { NM_TITLE, (STRPTR)"Help",                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"About BoingBrowse...", NULL, 0, 0, (APTR)MID_ABOUT },
    { NM_END,   NULL, NULL, 0, 0, NULL }
};

static Object *win_obj, *url_gad, *page_gad, *scroll_gad, *status_gad, *fuel_gad, *boing_gad;
static Object *tool_gad[NTOOLS], *tool_img[NTOOLS];
static struct Window *win;
static struct DrawInfo *dri;
static struct Hook idcmp_hook;

static Page  page;
static BOOL  page_ok;
static Boing boing;
static BOOL  boing_ok;

static char *history[HISTORY_MAX];
static int   hist_count, hist_pos = -1;
static char  current_url[URL_MAX];

static char *source;            /* the current page as received */
static long  source_len;
static BOOL  source_is_html;
static BOOL  show_source;       /* View > Document Source */

static char  status_buf[2][300];
static int   status_which;
static char  idle_status[300];  /* what the status bar says when not hovering */
static int   hover_link = -1;
static int   pressed_link = -1;
static char  title_buf[300];

static BOOL  loading, stop_requested, quit_requested;
static BOOL  loading_images;
static BOOL  auto_images = TRUE;          /* Options > Auto Load Images */
static BOOL  toolbar_text = FALSE;        /* Options > Show Toolbar Text */
static struct TextFont *label_font;       /* screen font, for toolbar labels */
static char  progress_label[40] = "Document";

/* Navigation asked for while something is loading: loading stops, then this
   happens. */
enum { NAV_NONE, NAV_URL, NAV_HISTORY, NAV_REBUILD };
static struct { int kind; int delta; BOOL add_history; char url[URL_MAX]; } pending;

static void go(const char *typed, BOOL add_history);
static void go_history(int delta);
static void load_images(void);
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

static void set_progress(long level)
{
    if (win)
        SetGadgetAttrs((struct Gadget *)fuel_gad, win, NULL, FUELGAUGE_Level, level, TAG_END);
}

static void set_title(const char *page_title)
{
    if (page_title && *page_title)
        snprintf(title_buf, sizeof(title_buf), "BoingBrowse - [%s]", page_title);
    else
        snprintf(title_buf, sizeof(title_buf), "BoingBrowse");
    SetAttrs(win_obj, WA_Title, title_buf, TAG_END);
}

static void draw_boing(BOOL step)
{
    struct IBox box;
    if (!boing_ok || !gadget_box(boing_gad, &box))
        return;
    if (step)
        boing_step(&boing, win->RPort, box.Left, box.Top, box.Width, box.Height);
    else
        boing_draw(&boing, win->RPort, box.Left, box.Top, box.Width, box.Height);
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
    {
        int i, missing = 0;
        for (i = 0; i < page_image_count(&page); i++)
            if (page_image_state(&page, i) != IMG_LOADED)
                missing++;
        SetGadgetAttrs((struct Gadget *)tool(GID_IMAGES), win, NULL,
                       GA_Disabled, loading || !missing || !SocketBase || !DataTypesBase, TAG_END);
    }
}

/* Resolve an address found on the current page to an absolute one. */
static BOOL resolve_href(const char *href, char *out, int outlen)
{
    const char *base;
    Url b, u;

    if (strncmp(href, "about:", 6) == 0) {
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
static void navigate(const char *url, BOOL add_history)
{
    if (loading) {
        pending.kind = NAV_URL;
        pending.add_history = add_history;
        snprintf(pending.url, sizeof(pending.url), "%s", url);
        stop_requested = TRUE;
    } else {
        go(url, add_history);
    }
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

static const char *builtin_page(const char *url)
{
    if (strcmp(url, "about:home") == 0 || strcmp(url, "about:") == 0)
        return
            "<title>Welcome to BoingBrowse</title>"
            "<h1>Welcome to BoingBrowse</h1>"
            "<p>A web browser for <b>AmigaOS 3.2</b>, built for PiStorm and Emu68 machines.</p>"
            "<p>This version renders HTML: headings, paragraphs, <b>bold</b>, <i>italic</i>, "
            "<tt>fixed width</tt>, lists, rules, simple tables and links you can click. "
            "Pictures load after the text. Secure <tt>https://</tt> pages (through AmiSSL) are on the way.</p>"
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
            "<h1>What's New in BoingBrowse</h1>"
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
            "<li>First version: window, Location bar, toolbar, Boing Ball"
            "<li><tt>http://</tt> loading with redirects, progress meter and Stop"
            "<li>Back, Forward, Home and Reload"
            "</ul>";
    if (strcmp(url, "about:help") == 0)
        return
            "<title>Help</title>"
            "<h1>BoingBrowse Help</h1>"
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
            "<dt><b>View &gt; Document Source</b><dd>Show the HTML of the page."
            "<dt><b>Options &gt; Show Toolbar Text</b><dd>Put labels under the toolbar icons."
            "</dl>"
            "<p>Keys in the page: cursor up and down scroll, Space pages down, "
            "Backspace pages up.</p>"
            "<p>BoingBrowse needs a running TCP/IP stack such as Roadshow.</p>";
    if (strcmp(url, "about:blank") == 0)
        return "";
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Showing a page                                                      */

static void build_page(void)
{
    Doc *doc;
    if (!source)
        return;
    doc = (source_is_html && !show_source) ? doc_from_html(source, source_len)
                                           : doc_from_text(source, source_len);
    page_set_doc(&page, doc);
    refresh_page();
}

/* Keep a copy of the received page and display it. */
static void show_content(const char *text, long len, BOOL is_html)
{
    char *copy = malloc((size_t)len + 1);
    if (!copy)
        return;
    memcpy(copy, text, (size_t)len);
    copy[len] = '\0';
    free(source);
    source = copy;
    source_len = len;
    source_is_html = is_html;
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

/* While downloading, keep the Boing Ball spinning and watch for Stop. Other
   input is ignored until the page has loaded. */
static int load_progress(void *ud, long got, long total)
{
    ULONG result;
    UWORD code;
    char tmp[80];

    (void)ud;
    draw_boing(TRUE);

    if (total > 0) {
        snprintf(tmp, sizeof(tmp), "%s: Received %ld of %ld KB", progress_label, (got + 1023) / 1024, (total + 1023) / 1024);
        set_progress(got >= total ? 100 : got * 100 / total);
    } else {
        snprintf(tmp, sizeof(tmp), "%s: Received %ld KB", progress_label, (got + 1023) / 1024);
    }
    show_status(tmp);

    /* The window stays usable: scrolling, hovering and resizing work at
       once; following a link or going Back stops loading first. */
    while ((result = RA_HandleInput(win_obj, &code)) != WMHI_LASTMSG)
        handle_input(result, code);
    if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) {
        SetSignal(0, SIGBREAKF_CTRL_C);
        stop_requested = TRUE;
    }
    return stop_requested;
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
}

static void go(const char *typed, BOOL add_history)
{
    static char url[URL_MAX];
    const char *builtin;

    snprintf(url, sizeof(url), "%s", typed);
    while (url[0] == ' ')
        memmove(url, url + 1, strlen(url));
    if (!url[0])
        return;

    builtin = builtin_page(url);
    if (builtin) {
        snprintf(current_url, sizeof(current_url), "%s", url);
        show_content(builtin, (long)strlen(builtin), TRUE);
        set_status("Document: Done.", NULL);
        set_progress(0);
    } else {
        HttpResponse resp;
        static char final_url[URL_MAX], err[300];
        int rc;

        loading = TRUE;
        stop_requested = FALSE;
        update_nav_buttons();
        SetAttrs(win_obj, WA_BusyPointer, TRUE, TAG_END);
        set_status("Connecting to %s...", url);
        set_progress(0);
        draw_boing(TRUE);

        final_url[0] = '\0';
        rc = http_get(url, &resp, final_url, sizeof(final_url), err, sizeof(err),
                      load_progress, NULL);

        loading = FALSE;
        SetAttrs(win_obj, WA_BusyPointer, FALSE, TAG_END);
        boing.frame = 0;
        draw_boing(FALSE);

        if (quit_requested) {
            if (rc == 0)
                http_free(&resp);
            return;
        }
        if (final_url[0])
            snprintf(url, sizeof(url), "%s", final_url);

        if (rc == 0) {
            char type[100];
            /* The base for relative links must be known before rendering. */
            snprintf(current_url, sizeof(current_url), "%s", url);
            if (is_text_type(&resp, type, sizeof(type))) {
                show_content(resp.body, resp.body_len, looks_like_html(&resp));
            } else {
                char msg[200];
                snprintf(msg, sizeof(msg), "This is a %s file (%ld bytes), which BoingBrowse can't show yet.",
                         type, resp.body_len);
                error_page(msg);
            }
            if (resp.status >= 400) {
                char st[16];
                snprintf(st, sizeof(st), "%d", resp.status);
                set_status("Document: The server replied with error %s.", st);
            } else {
                set_status("Document: Done.", NULL);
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
    if (auto_images)
        load_images();
}

static void go_history(int delta)
{
    int pos = hist_pos + delta;
    if (pos < 0 || pos >= hist_count)
        return;
    hist_pos = pos;
    go(history[pos], FALSE);
}

static void go_location_bar(void)
{
    STRPTR text = NULL;
    GetAttr(STRINGA_TextVal, url_gad, (ULONG *)&text);
    if (text)
        navigate((const char *)text, TRUE);
}

static void follow_link(int link)
{
    char url[URL_MAX];
    if (resolve_link(link, url, sizeof(url)))
        navigate(url, TRUE);
}

/* ------------------------------------------------------------------ */
/* Images: fetched one after another once the page text is showing     */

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

    loading = loading_images = TRUE;
    stop_requested = FALSE;
    update_nav_buttons();

    for (i = 0; i < n && !stop_requested && !quit_requested; i++) {
        const char *src;

        if (page_image_state(&page, i) != IMG_PENDING)
            continue;
        done++;
        src = doc_image_src(page.doc, i);
        if (!src || !resolve_href(src, url, sizeof(url)) || strncmp(url, "http://", 7) != 0) {
            page_image_failed(&page, i);      /* https and data: aren't supported yet */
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
        } else {
            HttpResponse resp;
            int rc;

            snprintf(progress_label, sizeof(progress_label), "Image %d of %d", done, total);
            show_status(progress_label);
            rc = http_get(url, &resp, final_url, sizeof(final_url), err, sizeof(err),
                          load_progress, NULL);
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
    snprintf(progress_label, sizeof(progress_label), "Document");
    boing.frame = 0;
    draw_boing(FALSE);
    if (!quit_requested) {
        set_status(interrupted || stop_requested ? "Transfer interrupted." : "Document: Done.", NULL);
        set_progress(0);
        update_nav_buttons();
    }
}

/* Rebuild the page from the saved source (View > Document Source). */
static void rebuild(void)
{
    build_page();
    update_nav_buttons();
    if (auto_images && !show_source)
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
            go(url, pending.add_history);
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

static void mouse_moved(void)
{
    int link = link_under_pointer();
    if (link == hover_link)
        return;
    hover_link = link;
    if (link >= 0) {
        char url[URL_MAX];
        if (resolve_link(link, url, sizeof(url)))
            show_status(url);
    } else {
        show_status(idle_status);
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
                     ICONA_Which, tools[i].icon,
                     ICONA_Label, toolbar_text ? tools[i].label : NULL,
                     ICONA_Font, label_font,
                     TAG_END);
}

/* Options > Show Toolbar Text: swap the pictures and let the window
   work out its new layout. */
static void set_toolbar_text(BOOL on)
{
    unsigned i;
    if (on == toolbar_text)
        return;
    toolbar_text = on;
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
    draw_boing(FALSE);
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
        WA_Title, "BoingBrowse",
        WA_ScreenTitle, "BoingBrowse " VERSION_STR,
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
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_NewMenu, menus,
        WINDOW_IDCMPHook, &idcmp_hook,
        WINDOW_IDCMPHookBits, IDCMP_IDCMPUPDATE,
        WINDOW_ParentGroup, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, TRUE,

            /* Top area: toolbar and Location bar, Boing Ball on the right */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, VLayoutObject,
                    LAYOUT_AddChild, toolbar,
                    CHILD_WeightedWidth, 0,
                    LAYOUT_AddChild, url_gad = StringObject,
                        GA_ID, GID_URL,
                        GA_RelVerify, TRUE,
                        GA_TabCycle, TRUE,
                        STRINGA_MaxChars, URL_MAX - 1,
                        STRINGA_TextVal, HOME_URL,
                    End,
                    CHILD_Label, LabelObject, LABEL_Text, "_Location:", End,
                End,
                LAYOUT_AddChild, boing_gad = SpaceObject,
                    GA_ID, GID_BOING,
                    SPACE_MinWidth, BOING_SIZE + 8,
                    SPACE_MinHeight, BOING_SIZE + 8,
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

static void handle_key(UWORD code)
{
    struct IBox box;
    long pagestep;

    if (!gadget_box(page_gad, &box))
        return;
    pagestep = box.Height - LINE_STEP;
    if (pagestep < LINE_STEP)
        pagestep = LINE_STEP;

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
        case MID_RELOAD:  navigate(current_url, FALSE); break;
        case MID_QUIT:    quit_requested = TRUE; stop_requested = TRUE; break;
        case MID_SOURCE:
            show_source = (item->Flags & CHECKED) != 0;
            if (loading_images) {
                pending.kind = NAV_REBUILD;   /* stop the images first */
                stop_requested = TRUE;
            } else if (!loading) {
                rebuild();
            }                                 /* (a page still loading will use the new setting) */
            break;
        case MID_BACK:    navigate_history(-1); break;
        case MID_FORWARD: navigate_history(1); break;
        case MID_HOME:    navigate(HOME_URL, TRUE); break;
        case MID_ABOUT:   navigate("about:new", TRUE); break;
        case MID_AUTOIMG: auto_images = (item->Flags & CHECKED) != 0; break;
        case MID_TOOLTEXT:
            set_toolbar_text((item->Flags & CHECKED) != 0);
            break;
        default:
            if (id >= MID_DIR && id < MID_DIR + NDIR)
                navigate(directory[id - MID_DIR].url, TRUE);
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
        case GID_HOME:    navigate(HOME_URL, TRUE); break;
        case GID_RELOAD:  navigate(current_url, FALSE); break;
        case GID_OPEN:    activate_location(); break;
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
            pressed_link = link_under_pointer();
        } else if (code == SELECTUP) {
            int link = link_under_pointer();
            if (link >= 0 && link == pressed_link)
                follow_link(link);
            pressed_link = -1;
        }
        break;

    case WMHI_MENUPICK:
        handle_menu(code);
        break;

    case WMHI_RAWKEY:
        handle_key(code & WMHI_KEYMASK);
        break;

    case WMHI_NEWSIZE:
        refresh_page();
        draw_boing(FALSE);
        break;
    }
}

static void event_loop(void)
{
    ULONG sigmask = 0, sigs, result;
    UWORD code;

    GetAttr(WINDOW_SigMask, win_obj, &sigmask);

    while (!quit_requested) {
        sigs = Wait(sigmask | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C)
            break;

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
        printf("BoingBrowse needs %s version %lu or newer (part of AmigaOS 3.2).\n", name, (unsigned long)version);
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

int main(int argc, char **argv)
{
    int i;
    struct Screen *scr;

    if (!open_libs()) {
        close_libs();
        return RETURN_FAIL;
    }

    idcmp_hook.h_Entry = (void *)idcmp_hook_func;

    scr = LockPubScreen(NULL);
    if (!scr) {
        close_libs();
        return RETURN_FAIL;
    }
    if (icons_init(scr) != 0) {
        printf("BoingBrowse could not set up its toolbar icons.\n");
        UnlockPubScreen(NULL, scr);
        close_libs();
        return RETURN_FAIL;
    }

    win_obj = make_window(scr);
    if (!win_obj || !(win = (struct Window *)RA_OpenWindow(win_obj))) {
        printf("BoingBrowse could not open its window.\n");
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
    page_ok = page_init(&page, win->WScreen, dri) == 0;
    boing_ok = boing_init(&boing, win->WScreen, BOING_SIZE, dri->dri_Pens[BACKGROUNDPEN]) == 0;
    draw_boing(FALSE);

    go(argc > 1 ? argv[1] : HOME_URL, TRUE);
    process_pending();
    if (!SocketBase)
        set_status("No TCP/IP stack found. Only built-in pages will work.", NULL);

    event_loop();

    if (boing_ok)
        boing_free(&boing);
    if (page_ok)
        page_free(&page);
    if (dri)
        FreeScreenDrawInfo(win->WScreen, dri);
    DisposeObject(win_obj);               /* closes the window and frees the gadgets */
    free_tool_images();
    icons_free();
    free(source);
    for (i = 0; i < hist_count; i++)
        free(history[i]);
    close_libs();
    return RETURN_OK;
}
