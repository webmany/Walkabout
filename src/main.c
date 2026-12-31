/* BoingBrowse - a web browser for AmigaOS 3.2
 *
 * The window follows the layout of mid-90s browsers: a button toolbar, a
 * Location bar, a row of directory buttons, a throbber (here a spinning Boing
 * Ball) in the top-right, the page, and a status bar with a progress meter.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

#include "net.h"
#include "url.h"
#include "view.h"
#include "boing.h"

#define VERSION_STR "0.1"
static const char version_tag[] __attribute__((used)) = "$VER: BoingBrowse " VERSION_STR " (31.12.2026)";

/* Programs started with Run get the Shell's stack (often only 4 KB).
   libnix's startup code moves us onto a stack at least this big. */
unsigned long __stack = 65536;

#define HOME_URL   "about:home"
#define URL_MAX    2048
#define HISTORY_MAX 64
#define BOING_SIZE 40

/* Libraries we open ourselves. exec, dos, intuition, graphics and utility are
   opened automatically by libnix. */
struct Library *WindowBase, *LayoutBase, *ButtonBase, *StringBase, *SpaceBase,
               *ScrollerBase, *FuelGaugeBase, *LabelBase, *SocketBase;

enum {
    GID_BACK = 1, GID_FORWARD, GID_HOME, GID_RELOAD, GID_IMAGES, GID_OPEN,
    GID_PRINT, GID_FIND, GID_STOP,
    GID_URL, GID_BOING,
    GID_DIR_NEW, GID_DIR_AMINET, GID_DIR_NEWS, GID_DIR_SEARCH, GID_DIR_HELP,
    GID_PAGE, GID_SCROLL, GID_STATUS, GID_FUEL
};

enum { MID_OPEN = 1, MID_RELOAD, MID_QUIT, MID_BACK, MID_FORWARD, MID_HOME, MID_ABOUT };

static struct NewMenu menus[] = {
    { NM_TITLE, (STRPTR)"File",              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Open Location...",  (STRPTR)"L", 0, 0, (APTR)MID_OPEN },
    { NM_ITEM,  (STRPTR)"Reload",            (STRPTR)"R", 0, 0, (APTR)MID_RELOAD },
    { NM_ITEM,  NM_BARLABEL,                 NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Quit",              (STRPTR)"Q", 0, 0, (APTR)MID_QUIT },
    { NM_TITLE, (STRPTR)"Go",                NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Back",              (STRPTR)"[", 0, 0, (APTR)MID_BACK },
    { NM_ITEM,  (STRPTR)"Forward",           (STRPTR)"]", 0, 0, (APTR)MID_FORWARD },
    { NM_ITEM,  (STRPTR)"Home",              (STRPTR)"H", 0, 0, (APTR)MID_HOME },
    { NM_TITLE, (STRPTR)"Help",              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"About BoingBrowse...", NULL, 0, 0, (APTR)MID_ABOUT },
    { NM_END,   NULL, NULL, 0, 0, NULL }
};

/* Directory buttons: label and address. */
static const struct { const char *label; const char *url; } dir_buttons[] = {
    { "What's New?", "about:new" },
    { "Aminet",      "http://aminet.net/" },
    { "68k News",    "http://68k.news/" },
    { "Net Search",  "http://frogfind.com/" },
    { "Help",        "about:help" },
};

static Object *win_obj, *url_gad, *page_gad, *scroll_gad, *status_gad, *fuel_gad,
              *boing_gad, *back_gad, *fwd_gad, *stop_gad;
static struct Window *win;
static struct DrawInfo *dri;
static struct Hook idcmp_hook;

static View  view;
static Boing boing;
static BOOL  boing_ok;

static char *history[HISTORY_MAX];
static int   hist_count, hist_pos = -1;
static char  current_url[URL_MAX];

static char  status_buf[2][256];
static int   status_which;
static char  title_buf[300];

static BOOL  loading, stop_requested, quit_requested;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */

static UWORD pen(int which)
{
    return dri ? dri->dri_Pens[which] : (which == TEXTPEN ? 1 : 0);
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

static void set_status(const char *fmt, const char *arg)
{
    char *buf;
    status_which ^= 1;
    buf = status_buf[status_which];
    snprintf(buf, sizeof(status_buf[0]), fmt, arg ? arg : "");
    if (win)
        SetGadgetAttrs((struct Gadget *)status_gad, win, NULL, GA_Text, buf, TAG_END);
}

static void set_progress(long level)
{
    if (win)
        SetGadgetAttrs((struct Gadget *)fuel_gad, win, NULL, FUELGAUGE_Level, level, TAG_END);
}

static void set_title(const char *page)
{
    if (page && *page)
        snprintf(title_buf, sizeof(title_buf), "BoingBrowse - [%s]", page);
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

/* Re-wrap the page for the current size, update the scroller, redraw. */
static void refresh_page(BOOL relayout)
{
    struct IBox box;
    if (!gadget_box(page_gad, &box))
        return;
    if (relayout)
        view.wrap_width = 0;
    view_layout(&view, win->RPort, box.Width);
    view_scroll_to(&view, view.top, box.Height);
    SetGadgetAttrs((struct Gadget *)scroll_gad, win, NULL,
                   SCROLLER_Total, view.nlines,
                   SCROLLER_Visible, view_visible(&view, box.Height),
                   SCROLLER_Top, view.top,
                   TAG_END);
    view_draw(&view, win->RPort, &box, pen(TEXTPEN), pen(SHINEPEN));
}

static void scroll_page(long top, BOOL update_scroller)
{
    struct IBox box;
    if (!gadget_box(page_gad, &box))
        return;
    if (view_scroll_to(&view, top, box.Height)) {
        view_draw(&view, win->RPort, &box, pen(TEXTPEN), pen(SHINEPEN));
        if (update_scroller)
            SetGadgetAttrs((struct Gadget *)scroll_gad, win, NULL, SCROLLER_Top, view.top, TAG_END);
    }
}

static void update_nav_buttons(void)
{
    SetGadgetAttrs((struct Gadget *)back_gad, win, NULL, GA_Disabled, hist_pos <= 0, TAG_END);
    SetGadgetAttrs((struct Gadget *)fwd_gad, win, NULL, GA_Disabled, hist_pos >= hist_count - 1, TAG_END);
    SetGadgetAttrs((struct Gadget *)stop_gad, win, NULL, GA_Disabled, !loading, TAG_END);
}

/* ------------------------------------------------------------------ */
/* Built-in pages                                                      */

static const char *builtin_page(const char *url)
{
    if (strcmp(url, "about:home") == 0 || strcmp(url, "about:") == 0)
        return
            "Welcome to BoingBrowse " VERSION_STR "\n"
            "\n"
            "A web browser for AmigaOS 3.2, built for PiStorm/Emu68 machines.\n"
            "\n"
            "This early version loads pages over plain http:// and shows their HTML "
            "source. HTML rendering, images and secure https:// pages (through AmiSSL) "
            "are on the way.\n"
            "\n"
            "Type an address in the Location bar and press Return, or try one of the "
            "directory buttons above. Sites made for old computers work best for now:\n"
            "\n"
            "    http://frogfind.com/     search, simplified for vintage browsers\n"
            "    http://68k.news/         news, simplified for vintage browsers\n"
            "    http://aminet.net/       the Amiga software archive\n";
    if (strcmp(url, "about:new") == 0)
        return
            "What's New in BoingBrowse\n"
            "\n"
            "0.1\n"
            "  - First version: window, Location bar, toolbar, directory buttons\n"
            "  - Spinning Boing Ball while pages load\n"
            "  - http:// loading with redirects, progress meter and Stop\n"
            "  - Back, Forward, Home and Reload\n"
            "  - Shows the page source with word wrap and UTF-8 to Latin-1 conversion\n";
    if (strcmp(url, "about:help") == 0)
        return
            "BoingBrowse Help\n"
            "\n"
            "Location bar     type an address and press Return\n"
            "Back / Forward   move through the pages you have visited\n"
            "Home             return to the start page\n"
            "Reload           load the current page again\n"
            "Stop             cancel a page that is loading (Ctrl-C also works)\n"
            "\n"
            "Keys in the page: cursor up/down scroll, space pages down,\n"
            "backspace pages up.\n"
            "\n"
            "BoingBrowse needs a running TCP/IP stack such as Roadshow.\n";
    if (strcmp(url, "about:blank") == 0)
        return "";
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Loading                                                             */

/* While downloading, keep the Boing Ball spinning and watch for Stop. Other
   input is ignored until the page has loaded. */
static int load_progress(void *ud, long got, long total)
{
    ULONG result;
    UWORD code;
    char tmp[64];

    (void)ud;
    draw_boing(TRUE);

    if (total > 0) {
        snprintf(tmp, sizeof(tmp), "%ld of %ld KB", (got + 1023) / 1024, (total + 1023) / 1024);
        set_progress(got >= total ? 100 : got * 100 / total);
    } else {
        snprintf(tmp, sizeof(tmp), "%ld KB", (got + 1023) / 1024);
    }
    set_status("Document: Received %s", tmp);

    while ((result = RA_HandleInput(win_obj, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            quit_requested = TRUE;
            stop_requested = TRUE;
            break;
        case WMHI_GADGETUP:
            if ((result & WMHI_GADGETMASK) == GID_STOP)
                stop_requested = TRUE;
            break;
        }
    }
    if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) {
        SetSignal(0, SIGBREAKF_CTRL_C);
        stop_requested = TRUE;
    }
    return stop_requested;
}

static void show_text(const char *text, long len)
{
    view_set_text(&view, text, len);
    refresh_page(TRUE);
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
    /* Drop everything after the current position. */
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
        show_text(builtin, (long)strlen(builtin));
        set_title(strcmp(url, HOME_URL) == 0 ? "Welcome" : url);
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
            show_text(resp.body, resp.body_len);
            set_title(url);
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
            show_text(err, (long)strlen(err));
            set_title("Error");
            set_status("Document: %s", err);
            set_progress(0);
        }
    }

    snprintf(current_url, sizeof(current_url), "%s", url);
    SetGadgetAttrs((struct Gadget *)url_gad, win, NULL, STRINGA_TextVal, current_url, TAG_END);
    if (add_history)
        history_push(current_url);
    update_nav_buttons();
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
        go((const char *)text, TRUE);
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
            scroll_page((long)GetTagData(SCROLLER_Top, (ULONG)view.top, tags), FALSE);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Window                                                              */

static Object *tool_button(ULONG id, const char *label, BOOL disabled)
{
    return ButtonObject,
        GA_ID, id,
        GA_Text, label,
        GA_RelVerify, TRUE,
        GA_Disabled, disabled,
    End;
}

static Object *make_window(void)
{
    Object *toolbar, *dirbar;
    unsigned i;
    LONG width = 680, height = 470;
    struct Screen *scr;

    /* Fit the Workbench screen (e.g. 640x256 PAL or 640x512 interlaced). */
    if ((scr = LockPubScreen(NULL)) != NULL) {
        if (width > scr->Width)
            width = scr->Width;
        if (height > scr->Height - scr->BarHeight - 1)
            height = scr->Height - scr->BarHeight - 1;
        UnlockPubScreen(NULL, scr);
    }

    toolbar = HLayoutObject,
        LAYOUT_EvenSize, TRUE,
        LAYOUT_AddChild, back_gad = tool_button(GID_BACK, "Back", TRUE),
        LAYOUT_AddChild, fwd_gad = tool_button(GID_FORWARD, "Forward", TRUE),
        LAYOUT_AddChild, tool_button(GID_HOME, "Home", FALSE),
        LAYOUT_AddChild, tool_button(GID_RELOAD, "Reload", FALSE),
        LAYOUT_AddChild, tool_button(GID_IMAGES, "Images", TRUE),
        LAYOUT_AddChild, tool_button(GID_OPEN, "Open", FALSE),
        LAYOUT_AddChild, tool_button(GID_PRINT, "Print", TRUE),
        LAYOUT_AddChild, tool_button(GID_FIND, "Find", TRUE),
        LAYOUT_AddChild, stop_gad = tool_button(GID_STOP, "Stop", TRUE),
    End;

    dirbar = HLayoutObject, LAYOUT_EvenSize, TRUE, End;
    for (i = 0; dirbar && i < sizeof(dir_buttons) / sizeof(dir_buttons[0]); i++)
        SetAttrs(dirbar, LAYOUT_AddChild, tool_button(GID_DIR_NEW + i, dir_buttons[i].label, FALSE), TAG_END);

    return WindowObject,
        WA_Title, "BoingBrowse",
        WA_ScreenTitle, "BoingBrowse " VERSION_STR,
        WA_Activate, TRUE,
        WA_DragBar, TRUE,
        WA_CloseGadget, TRUE,
        WA_DepthGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SmartRefresh, TRUE,
        WA_Width, width,
        WA_Height, height,
        WA_IDCMP, IDCMP_RAWKEY | IDCMP_VANILLAKEY,
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_NewMenu, menus,
        WINDOW_IDCMPHook, &idcmp_hook,
        WINDOW_IDCMPHookBits, IDCMP_IDCMPUPDATE,
        WINDOW_ParentGroup, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, TRUE,

            /* Top area: toolbar, Location, directory buttons, Boing Ball */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, VLayoutObject,
                    LAYOUT_AddChild, toolbar,
                    LAYOUT_AddChild, url_gad = StringObject,
                        GA_ID, GID_URL,
                        GA_RelVerify, TRUE,
                        GA_TabCycle, TRUE,
                        STRINGA_MaxChars, URL_MAX - 1,
                        STRINGA_TextVal, HOME_URL,
                    End,
                    CHILD_Label, LabelObject, LABEL_Text, "_Location:", End,
                    LAYOUT_AddChild, dirbar,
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

static void handle_key(UWORD code, BOOL vanilla)
{
    struct IBox box;
    long page;

    if (!gadget_box(page_gad, &box))
        return;
    page = view_visible(&view, box.Height) - 1;
    if (page < 1)
        page = 1;

    if (vanilla) {
        if (code == ' ')
            scroll_page(view.top + page, TRUE);
        else if (code == 8)
            scroll_page(view.top - page, TRUE);
    } else {
        if (code == 0x4C)               /* cursor up */
            scroll_page(view.top - 1, TRUE);
        else if (code == 0x4D)          /* cursor down */
            scroll_page(view.top + 1, TRUE);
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
        if (!item)
            break;
        switch ((ULONG)GTMENUITEM_USERDATA(item)) {
        case MID_OPEN:    activate_location(); break;
        case MID_RELOAD:  go(current_url, FALSE); break;
        case MID_QUIT:    quit_requested = TRUE; break;
        case MID_BACK:    go_history(-1); break;
        case MID_FORWARD: go_history(1); break;
        case MID_HOME:    go(HOME_URL, TRUE); break;
        case MID_ABOUT:   go("about:new", TRUE); break;
        }
        code = item->NextSelect;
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
            switch (result & WMHI_CLASSMASK) {
            case WMHI_CLOSEWINDOW:
                quit_requested = TRUE;
                break;

            case WMHI_GADGETUP:
                switch (result & WMHI_GADGETMASK) {
                case GID_URL:
                    if (code != 9 && code != 0x5F)   /* not Tab or Help */
                        go_location_bar();
                    break;
                case GID_BACK:    go_history(-1); break;
                case GID_FORWARD: go_history(1); break;
                case GID_HOME:    go(HOME_URL, TRUE); break;
                case GID_RELOAD:  go(current_url, FALSE); break;
                case GID_OPEN:    activate_location(); break;
                case GID_SCROLL: {
                    ULONG top = 0;
                    GetAttr(SCROLLER_Top, scroll_gad, &top);
                    scroll_page((long)top, FALSE);
                    break;
                }
                default: {
                    ULONG id = result & WMHI_GADGETMASK;
                    if (id >= GID_DIR_NEW && id <= GID_DIR_HELP)
                        go(dir_buttons[id - GID_DIR_NEW].url, TRUE);
                    break;
                }
                }
                break;

            case WMHI_MENUPICK:
                handle_menu(code);
                break;

            case WMHI_RAWKEY:
                handle_key(code & WMHI_KEYMASK, FALSE);
                break;

            case WMHI_VANILLAKEY:
                handle_key(code & WMHI_KEYMASK, TRUE);
                break;

            case WMHI_NEWSIZE:
                refresh_page(TRUE);
                draw_boing(FALSE);
                break;
            }
        }
    }
}

/* ------------------------------------------------------------------ */

static struct Library *open_class(const char *name, ULONG version)
{
    struct Library *lib = OpenLibrary((CONST_STRPTR)name, version);
    if (!lib)
        printf("BoingBrowse needs %s version %lu or newer (part of AmigaOS 3.2).\n", name, version);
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
    /* Optional: without a TCP/IP stack only the built-in pages work. */
    SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4);
    return TRUE;
}

static void close_libs(void)
{
    if (SocketBase)    CloseLibrary(SocketBase);
    if (LabelBase)     CloseLibrary(LabelBase);
    if (FuelGaugeBase) CloseLibrary(FuelGaugeBase);
    if (ScrollerBase)  CloseLibrary(ScrollerBase);
    if (SpaceBase)     CloseLibrary(SpaceBase);
    if (StringBase)    CloseLibrary(StringBase);
    if (ButtonBase)    CloseLibrary(ButtonBase);
    if (LayoutBase)    CloseLibrary(LayoutBase);
    if (WindowBase)    CloseLibrary(WindowBase);
}

int main(int argc, char **argv)
{
    int i;

    if (!open_libs()) {
        close_libs();
        return RETURN_FAIL;
    }

    view_init(&view);
    idcmp_hook.h_Entry = (HOOKFUNC)idcmp_hook_func;

    win_obj = make_window();
    if (!win_obj) {
        printf("BoingBrowse could not create its window.\n");
        close_libs();
        return RETURN_FAIL;
    }

    win = (struct Window *)RA_OpenWindow(win_obj);
    if (!win) {
        printf("BoingBrowse could not open its window.\n");
        DisposeObject(win_obj);
        close_libs();
        return RETURN_FAIL;
    }

    dri = GetScreenDrawInfo(win->WScreen);
    boing_ok = boing_init(&boing, win->WScreen, BOING_SIZE, pen(BACKGROUNDPEN)) == 0;
    draw_boing(FALSE);

    go(argc > 1 ? argv[1] : HOME_URL, TRUE);
    if (!SocketBase)
        set_status("No TCP/IP stack found. Only built-in pages will work.", NULL);

    event_loop();

    if (boing_ok)
        boing_free(&boing);
    if (dri)
        FreeScreenDrawInfo(win->WScreen, dri);
    DisposeObject(win_obj);       /* closes the window and frees all gadgets */
    view_free(&view);
    for (i = 0; i < hist_count; i++)
        free(history[i]);
    close_libs();
    return RETURN_OK;
}
