#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <exec/lists.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <graphics/text.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/utility.h>

#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/button.h>
#include <gadgets/string.h>
#include <gadgets/space.h>
#include <gadgets/clicktab.h>
#include <gadgets/chooser.h>
#include <gadgets/checkbox.h>
#include <gadgets/getfont.h>
#include <gadgets/getcolor.h>
#include <gadgets/integer.h>
#include <gadgets/listbrowser.h>
#include <images/label.h>

#include <proto/window.h>
#include <proto/layout.h>
#include <proto/button.h>
#include <proto/string.h>
#include <proto/space.h>
#include <proto/clicktab.h>
#include <proto/chooser.h>
#include <proto/checkbox.h>
#include <proto/getfont.h>
#include <proto/getcolor.h>
#include <proto/integer.h>
#include <proto/listbrowser.h>
#include <proto/label.h>

#include <reaction/reaction_macros.h>
#include <clib/alib_protos.h>

#include "prefswin.h"
#include "cache.h"
#include "handoff.h"
#include <proto/asl.h>
#include <proto/dos.h>
#include <libraries/asl.h>

/* Gadget classes only this window uses; opened when it first opens. */
struct Library *ClickTabBase, *ChooserBase, *CheckBoxBase, *GetFontBase,
               *GetColorBase, *IntegerBase, *ListBrowserBase;

enum {
    G_TABS = 1, G_TOOLBAR, G_START, G_HOME, G_UNDERLINE,
    G_FONT, G_FIXED, G_USEBOLD, G_BOLD,
    G_TEXT, G_BG, G_LINK, G_FOLLOWED, G_MYCOLOURS,
    G_AUTOIMG, G_CSS,
    G_MEMCACHE, G_DISKCACHE, G_CACHEDIR, G_VERIFY, G_CLEARMEM, G_CLEARDISK,
    G_HTTP, G_HTTPPORT, G_SECURE, G_SECUREPORT, G_NOPROXY, G_CONNS, G_COOKIES, G_CLEARCOOKIES,
    G_DOWNLOADS, G_MAIL, G_MAILPICK,
    G_HLIST, G_HTYPE, G_HEXTS, G_HACTION, G_HPROG, G_HPICK, G_HNEW, G_HREMOVE,
    G_SAVE, G_USE, G_CANCEL, G_COUNT
};

static Object *win_obj, *gad[G_COUNT];
static struct Window *win;
static struct List tab_list;
static BOOL libs_ok;
static Prefs edit;                       /* settings being edited */
static struct TextAttr font_ta[3];
static char font_name[3][PREFS_NAME_MAX + 8];

static STRPTR toolbar_labels[] = { (STRPTR)"Pictures", (STRPTR)"Text", (STRPTR)"Pictures and Text", NULL };
static STRPTR start_labels[] = { (STRPTR)"Home page", (STRPTR)"Blank page", NULL };
static STRPTR verify_labels[] = { (STRPTR)"Once per session", (STRPTR)"Every time", (STRPTR)"Never", NULL };
static STRPTR cookie_labels[] = { (STRPTR)"Accept all cookies",
                                  (STRPTR)"Only from the site I'm visiting",
                                  (STRPTR)"Never accept cookies", NULL };

void forget_cookies(void);               /* main.c */
static const char *tab_names[] = { "Appearance", "Fonts", "Colours", "Images", "Apps", "Helpers", "Cache", "Network" };
#define NTABS 8

/* Helpers tab */
static STRPTR action_labels[] = { (STRPTR)"Let Walkabout handle it", (STRPTR)"Save it to disk",
                                  (STRPTR)"Open it with a program", NULL };
static struct ColumnInfo helper_cols[] = {
    { 30, (STRPTR)"Type", 0 }, { 25, (STRPTR)"Extensions", 0 }, { 45, (STRPTR)"Action", 0 }, { -1, NULL, 0 }
};
static struct List helper_list;
static int helper_sel = -1;

BOOL pick_mail_program(struct Window *w, char *out, int outlen)
{
    static char drawer[256] = "SYS:";
    char path[512];
    BOOL ok = FALSE;
    struct FileRequester *fr = AllocAslRequestTags(ASL_FileRequest,
        ASLFR_Window, (ULONG)w,
        ASLFR_SleepWindow, TRUE,
        ASLFR_TitleText, (ULONG)"Choose your mail program",
        ASLFR_PositiveText, (ULONG)"Choose",
        ASLFR_InitialDrawer, (ULONG)drawer,
        ASLFR_RejectIcons, TRUE,
        TAG_END);
    if (!fr)
        return FALSE;
    if (AslRequestTags(fr, TAG_END) && fr->fr_File && fr->fr_File[0]) {
        snprintf(drawer, sizeof(drawer), "%s", (const char *)fr->fr_Drawer);
        snprintf(path, sizeof(path), "%s", (const char *)fr->fr_Drawer);
        if (AddPart((STRPTR)path, fr->fr_File, sizeof(path))) {
            mail_command_for(path, out, outlen);
            ok = TRUE;
        }
    }
    FreeAslRequest(fr);
    return ok;
}

BOOL prefswin_open_classes(void)
{
    if (libs_ok)
        return TRUE;
    ClickTabBase = OpenLibrary((CONST_STRPTR)"gadgets/clicktab.gadget", 44);
    ChooserBase  = OpenLibrary((CONST_STRPTR)"gadgets/chooser.gadget", 45);
    CheckBoxBase = OpenLibrary((CONST_STRPTR)"gadgets/checkbox.gadget", 44);
    GetFontBase  = OpenLibrary((CONST_STRPTR)"gadgets/getfont.gadget", 44);
    GetColorBase = OpenLibrary((CONST_STRPTR)"gadgets/getcolor.gadget", 44);
    IntegerBase  = OpenLibrary((CONST_STRPTR)"gadgets/integer.gadget", 44);
    ListBrowserBase = OpenLibrary((CONST_STRPTR)"gadgets/listbrowser.gadget", 44);
    libs_ok = ClickTabBase && ChooserBase && CheckBoxBase && GetFontBase && GetColorBase && IntegerBase &&
              ListBrowserBase;
    return libs_ok;
}

/* Called from main.c's close_libs() via prefswin_close() at exit. */
static void close_libs(void)
{
    if (ListBrowserBase) CloseLibrary(ListBrowserBase);
    ListBrowserBase = NULL;
    if (IntegerBase)  CloseLibrary(IntegerBase);
    if (GetColorBase) CloseLibrary(GetColorBase);
    if (GetFontBase)  CloseLibrary(GetFontBase);
    if (CheckBoxBase) CloseLibrary(CheckBoxBase);
    if (ChooserBase)  CloseLibrary(ChooserBase);
    if (ClickTabBase) CloseLibrary(ClickTabBase);
    IntegerBase = GetColorBase = GetFontBase = CheckBoxBase = ChooserBase = ClickTabBase = NULL;
    libs_ok = FALSE;
}

static void free_tabs(void)
{
    struct Node *n;
    while ((n = RemHead(&tab_list)) != NULL)
        FreeClickTabNode(n);
}

static BOOL make_tabs(void)
{
    int i;
    NewList(&tab_list);
    for (i = 0; i < NTABS; i++) {
        struct Node *n = AllocClickTabNode(TNA_Text, (ULONG)tab_names[i], TNA_Number, (ULONG)i, TAG_END);
        if (!n) {
            free_tabs();
            return FALSE;
        }
        AddTail(&tab_list, n);
    }
    return TRUE;
}

/* "helvetica" -> "helvetica.font" in a TextAttr the getfont gadget shows. */
static struct TextAttr *font_attr(int which, const char *name, int size)
{
    int n = (int)strlen(name);
    if (n > 5 && strcmp(name + n - 5, ".font") == 0)
        snprintf(font_name[which], sizeof(font_name[which]), "%s", name);
    else
        snprintf(font_name[which], sizeof(font_name[which]), "%s.font", name);
    font_ta[which].ta_Name = (STRPTR)font_name[which];
    font_ta[which].ta_YSize = (UWORD)size;
    font_ta[which].ta_Style = 0;
    font_ta[which].ta_Flags = 0;
    return &font_ta[which];
}

static Object *label(const char *text)
{
    return LabelObject, LABEL_Text, (ULONG)text, End;
}

static Object *colour_button(int id, unsigned long rgb, const char *title, struct Screen *scr)
{
    return gad[id] = NewObject(GETCOLOR_GetClass(), NULL,
                               GA_ID, id,
                               GA_RelVerify, TRUE,
                               GETCOLOR_Screen, (ULONG)scr,
                               GETCOLOR_TitleText, (ULONG)title,
                               GETCOLOR_Color, rgb,
                               TAG_END);
}

static void free_helper_list(void)
{
    struct Node *n;
    while ((n = RemHead(&helper_list)) != NULL)
        FreeListBrowserNode(n);
}

/* The list's rows from edit.helpers. */
static void build_helper_list(void)
{
    int i;
    NewList(&helper_list);
    for (i = 0; i < edit.nhelpers; i++) {
        const Helper *h = &edit.helpers[i];
        char act[HELPER_PROG_MAX + 8];
        struct Node *n;
        if (h->action == HELP_OPEN)
            snprintf(act, sizeof(act), "Open: %s", h->program);
        else
            snprintf(act, sizeof(act), "%s", h->action == HELP_SAVE ? "Save" : "Walkabout");
        n = AllocListBrowserNode(3,
            LBNA_Column, 0, LBNCA_CopyText, TRUE, LBNCA_Text, (ULONG)(h->type[0] ? h->type : "-"),
            LBNA_Column, 1, LBNCA_CopyText, TRUE, LBNCA_Text, (ULONG)(h->exts[0] ? h->exts : "-"),
            LBNA_Column, 2, LBNCA_CopyText, TRUE, LBNCA_Text, (ULONG)act,
            TAG_END);
        if (n)
            AddTail(&helper_list, n);
    }
}

static void refresh_helper_list(void)
{
    SetGadgetAttrs((struct Gadget *)gad[G_HLIST], win, NULL, LISTBROWSER_Labels, ~0UL, TAG_END);
    free_helper_list();
    build_helper_list();
    SetGadgetAttrs((struct Gadget *)gad[G_HLIST], win, NULL, LISTBROWSER_Labels, (ULONG)&helper_list,
                   LISTBROWSER_Selected, (ULONG)(LONG)helper_sel, TAG_END);
}

/* Show the selected helper in the fields below the list. */
static void show_helper(void)
{
    static const Helper none;
    const Helper *h = helper_sel >= 0 ? &edit.helpers[helper_sel] : &none;
    BOOL off = helper_sel < 0;
    SetGadgetAttrs((struct Gadget *)gad[G_HTYPE], win, NULL, STRINGA_TextVal, (ULONG)h->type, GA_Disabled, off, TAG_END);
    SetGadgetAttrs((struct Gadget *)gad[G_HEXTS], win, NULL, STRINGA_TextVal, (ULONG)h->exts, GA_Disabled, off, TAG_END);
    SetGadgetAttrs((struct Gadget *)gad[G_HACTION], win, NULL, CHOOSER_Selected, (ULONG)h->action, GA_Disabled, off, TAG_END);
    SetGadgetAttrs((struct Gadget *)gad[G_HPROG], win, NULL, STRINGA_TextVal, (ULONG)h->program,
                   GA_Disabled, off || h->action != HELP_OPEN, TAG_END);
    SetGadgetAttrs((struct Gadget *)gad[G_HPICK], win, NULL, GA_Disabled, off || h->action != HELP_OPEN, TAG_END);
    SetGadgetAttrs((struct Gadget *)gad[G_HREMOVE], win, NULL, GA_Disabled, off, TAG_END);
}

static ULONG get(int id, ULONG attr);
static void copy_string(int id, char *out, int outlen);

/* Copy the fields back into the selected helper. */
static void store_helper(void)
{
    Helper *h;
    char *c;
    if (helper_sel < 0 || helper_sel >= edit.nhelpers)
        return;
    h = &edit.helpers[helper_sel];
    copy_string(G_HTYPE, h->type, sizeof(h->type));
    copy_string(G_HEXTS, h->exts, sizeof(h->exts));
    copy_string(G_HPROG, h->program, sizeof(h->program));
    h->action = (int)get(G_HACTION, CHOOSER_Selected);
    for (c = h->type; *c; c++) {
        if (*c >= 'A' && *c <= 'Z')
            *c += 'a' - 'A';
        if (*c == ';')
            *c = ' ';
    }
    for (c = h->exts; *c; c++) {
        if (*c >= 'A' && *c <= 'Z')
            *c += 'a' - 'A';
        if (*c == ',' || *c == '.' || *c == ';')
            *c = ' ';
    }
}

/* Pick any program; 'out' gets its path, quoted if it has spaces, then " %s". */
static BOOL pick_program(struct Window *w, char *out, int outlen)
{
    static char drawer[256] = "SYS:Utilities";
    char path[512];
    BOOL ok = FALSE;
    struct FileRequester *fr = AllocAslRequestTags(ASL_FileRequest,
        ASLFR_Window, (ULONG)w, ASLFR_SleepWindow, TRUE,
        ASLFR_TitleText, (ULONG)"Choose the program to open these files",
        ASLFR_PositiveText, (ULONG)"Choose",
        ASLFR_InitialDrawer, (ULONG)drawer, ASLFR_RejectIcons, TRUE, TAG_END);
    if (!fr)
        return FALSE;
    if (AslRequestTags(fr, TAG_END) && fr->fr_File && fr->fr_File[0]) {
        snprintf(drawer, sizeof(drawer), "%s", (const char *)fr->fr_Drawer);
        snprintf(path, sizeof(path), "%s", (const char *)fr->fr_Drawer);
        if (AddPart((STRPTR)path, fr->fr_File, sizeof(path))) {
            snprintf(out, (size_t)outlen, strchr(path, ' ') ? "\"%s\" %%s" : "%s %%s", path);
            ok = TRUE;
        }
    }
    FreeAslRequest(fr);
    return ok;
}

static Object *make_window(struct Screen *scr, int tab)
{
    Object *pages;

    pages = PageObject,
        /* Appearance */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, gad[G_TOOLBAR] = ChooserObject,
                GA_ID, G_TOOLBAR,
                CHOOSER_PopUp, TRUE,
                CHOOSER_LabelArray, (ULONG)toolbar_labels,
                CHOOSER_Selected, edit.toolbar,
            End,
            CHILD_Label, label("Show toolbar as"),
            LAYOUT_AddChild, gad[G_START] = ChooserObject,
                GA_ID, G_START,
                CHOOSER_PopUp, TRUE,
                CHOOSER_LabelArray, (ULONG)start_labels,
                CHOOSER_Selected, edit.start,
            End,
            CHILD_Label, label("Browser starts with"),
            LAYOUT_AddChild, gad[G_HOME] = StringObject,
                GA_ID, G_HOME,
                GA_TabCycle, TRUE,
                STRINGA_MaxChars, PREFS_URL_MAX - 1,
                STRINGA_TextVal, (ULONG)edit.home,
            End,
            CHILD_Label, label("Home page"),
            LAYOUT_AddChild, gad[G_UNDERLINE] = CheckBoxObject,
                GA_ID, G_UNDERLINE,
                GA_Text, (ULONG)"Underline links",
                GA_Selected, edit.underline_links,
            End,
            LAYOUT_AddChild, SpaceObject, End,
        End,
        /* Fonts */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, gad[G_FONT] = GetFontObject,
                GA_ID, G_FONT,
                GA_RelVerify, TRUE,
                GETFONT_TitleText, (ULONG)"Proportional font",
                GETFONT_MaxHeight, 36,
                GETFONT_TextAttr, (ULONG)font_attr(0, edit.font, edit.font_size),
            End,
            CHILD_Label, label("Proportional font"),
            LAYOUT_AddChild, gad[G_FIXED] = GetFontObject,
                GA_ID, G_FIXED,
                GA_RelVerify, TRUE,
                GETFONT_TitleText, (ULONG)"Fixed width font",
                GETFONT_FixedWidthOnly, TRUE,
                GETFONT_MaxHeight, 36,
                GETFONT_TextAttr, (ULONG)font_attr(1, edit.fixed_font, edit.fixed_size),
            End,
            CHILD_Label, label("Fixed width font"),
            LAYOUT_AddChild, gad[G_USEBOLD] = CheckBoxObject,
                GA_ID, G_USEBOLD,
                GA_RelVerify, TRUE,
                GA_Text, (ULONG)"Use a separate bold font",
                GA_Selected, edit.bold_font[0] != '\0',
            End,
            LAYOUT_AddChild, gad[G_BOLD] = GetFontObject,
                GA_ID, G_BOLD,
                GA_RelVerify, TRUE,
                GA_Disabled, edit.bold_font[0] == '\0',
                GETFONT_TitleText, (ULONG)"Bold font",
                GETFONT_MaxHeight, 36,
                GETFONT_TextAttr, (ULONG)font_attr(2, edit.bold_font[0] ? edit.bold_font : edit.font, edit.font_size),
            End,
            CHILD_Label, label("Bold font"),
            LAYOUT_AddImage, label("Headings use the next sizes up; bold text uses the bold font at each size."),
            LAYOUT_AddChild, SpaceObject, End,
        End,
        /* Colours */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, colour_button(G_TEXT, edit.text_color, "Text colour", scr),
            CHILD_Label, label("Text"),
            LAYOUT_AddChild, colour_button(G_BG, edit.bg_color, "Background colour", scr),
            CHILD_Label, label("Background"),
            LAYOUT_AddChild, colour_button(G_LINK, edit.link_color, "Link colour", scr),
            CHILD_Label, label("Links"),
            LAYOUT_AddChild, colour_button(G_FOLLOWED, edit.followed_color, "Followed link colour", scr),
            CHILD_Label, label("Followed links"),
            LAYOUT_AddChild, gad[G_MYCOLOURS] = CheckBoxObject,
                GA_ID, G_MYCOLOURS,
                GA_Text, (ULONG)"Always use my colours, overriding the page",
                GA_Selected, edit.always_my_colors,
            End,
            LAYOUT_AddChild, gad[G_CSS] = CheckBoxObject,
                GA_ID, G_CSS,
                GA_Text, (ULONG)"Enable style sheets",
                GA_Selected, edit.use_css,
            End,
            LAYOUT_AddImage, label("Style sheets set a page's colours, fonts and layout."),
            LAYOUT_AddChild, SpaceObject, End,
        End,
        /* Images */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, gad[G_AUTOIMG] = CheckBoxObject,
                GA_ID, G_AUTOIMG,
                GA_Text, (ULONG)"Load images automatically",
                GA_Selected, edit.auto_images,
            End,
            LAYOUT_AddImage, label("If off, the Images button loads them."),
            LAYOUT_AddChild, SpaceObject, End,
        End,
        /* Apps */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, gad[G_DOWNLOADS] = StringObject,
                GA_ID, G_DOWNLOADS,
                GA_TabCycle, TRUE,
                STRINGA_MaxChars, PREFS_URL_MAX - 1,
                STRINGA_TextVal, (ULONG)edit.download_dir,
            End,
            CHILD_Label, label("Save files in"),
            LAYOUT_AddImage, label("Files Walkabout can't show are saved here (you can choose another)."),
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_MAIL] = StringObject,
                    GA_ID, G_MAIL,
                    GA_TabCycle, TRUE,
                    STRINGA_MaxChars, PREFS_URL_MAX - 1,
                    STRINGA_TextVal, (ULONG)edit.mail_program,
                End,
                LAYOUT_AddChild, gad[G_MAILPICK] = ButtonObject,
                    GA_ID, G_MAILPICK, GA_RelVerify, TRUE, GA_Text, (ULONG)"C_hoose...",
                End,
                CHILD_WeightedWidth, 0,
            End,
            CHILD_Label, label("Mail program"),
            LAYOUT_AddImage, label("Run for mailto: links: %s is the address, %u the whole link."),
            LAYOUT_AddImage, label("Choose... picks the program; YAM and SimpleMail are set up for you."),
            LAYOUT_AddChild, SpaceObject, End,
        End,
        /* Helpers */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddImage, label("What to do with each kind of file:"),
            LAYOUT_AddChild, gad[G_HLIST] = ListBrowserObject,
                GA_ID, G_HLIST, GA_RelVerify, TRUE,
                LISTBROWSER_ColumnInfo, (ULONG)helper_cols,
                LISTBROWSER_ColumnTitles, TRUE,
                LISTBROWSER_Labels, (ULONG)&helper_list,
                LISTBROWSER_ShowSelected, TRUE,
            End,
            CHILD_MinHeight, 80,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_HNEW] = ButtonObject,
                    GA_ID, G_HNEW, GA_RelVerify, TRUE, GA_Text, (ULONG)"_New",
                End,
                LAYOUT_AddChild, gad[G_HREMOVE] = ButtonObject,
                    GA_ID, G_HREMOVE, GA_RelVerify, TRUE, GA_Text, (ULONG)"_Remove", GA_Disabled, TRUE,
                End,
            End,
            CHILD_WeightedHeight, 0,
            LAYOUT_AddChild, gad[G_HTYPE] = StringObject,
                GA_ID, G_HTYPE, GA_RelVerify, TRUE, GA_TabCycle, TRUE, GA_Disabled, TRUE,
                STRINGA_MaxChars, HELPER_TYPE_MAX - 1,
            End,
            CHILD_Label, label("Type"),
            CHILD_WeightedHeight, 0,
            LAYOUT_AddChild, gad[G_HEXTS] = StringObject,
                GA_ID, G_HEXTS, GA_RelVerify, TRUE, GA_TabCycle, TRUE, GA_Disabled, TRUE,
                STRINGA_MaxChars, HELPER_EXTS_MAX - 1,
            End,
            CHILD_Label, label("Extensions"),
            CHILD_WeightedHeight, 0,
            LAYOUT_AddChild, gad[G_HACTION] = ChooserObject,
                GA_ID, G_HACTION, GA_RelVerify, TRUE, GA_Disabled, TRUE,
                CHOOSER_LabelArray, (ULONG)action_labels,
            End,
            CHILD_Label, label("Action"),
            CHILD_WeightedHeight, 0,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_HPROG] = StringObject,
                    GA_ID, G_HPROG, GA_RelVerify, TRUE, GA_TabCycle, TRUE, GA_Disabled, TRUE,
                    STRINGA_MaxChars, HELPER_PROG_MAX - 1,
                End,
                LAYOUT_AddChild, gad[G_HPICK] = ButtonObject,
                    GA_ID, G_HPICK, GA_RelVerify, TRUE, GA_Text, (ULONG)"Ch_oose...", GA_Disabled, TRUE,
                End,
                CHILD_WeightedWidth, 0,
            End,
            CHILD_Label, label("Program"),
            CHILD_WeightedHeight, 0,
            LAYOUT_AddImage, label("Extensions are checked first, then the type (audio/* is any audio)."),
            LAYOUT_AddImage, label("In Program, %s stands for the file, which is saved in T: first."),
        End,
        /* Cache */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_MEMCACHE] = IntegerObject,
                    GA_ID, G_MEMCACHE,
                    GA_TabCycle, TRUE,
                    INTEGER_Minimum, 0,
                    INTEGER_Maximum, 65536,
                    INTEGER_MaxChars, 6,
                    INTEGER_Number, edit.mem_cache_kb,
                End,
                LAYOUT_AddChild, gad[G_CLEARMEM] = ButtonObject,
                    GA_ID, G_CLEARMEM, GA_RelVerify, TRUE, GA_Text, (ULONG)"Clear Memory Cache Now",
                End,
            End,
            CHILD_Label, label("Memory cache (KB)"),
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_DISKCACHE] = IntegerObject,
                    GA_ID, G_DISKCACHE,
                    GA_TabCycle, TRUE,
                    INTEGER_Minimum, 0,
                    INTEGER_Maximum, 1000000,
                    INTEGER_MaxChars, 7,
                    INTEGER_Number, edit.disk_cache_kb,
                End,
                LAYOUT_AddChild, gad[G_CLEARDISK] = ButtonObject,
                    GA_ID, G_CLEARDISK, GA_RelVerify, TRUE, GA_Text, (ULONG)"Clear Disk Cache Now",
                End,
            End,
            CHILD_Label, label("Disk cache (KB)"),
            LAYOUT_AddChild, gad[G_CACHEDIR] = StringObject,
                GA_ID, G_CACHEDIR,
                GA_TabCycle, TRUE,
                STRINGA_MaxChars, PREFS_URL_MAX - 1,
                STRINGA_TextVal, (ULONG)edit.cache_dir,
            End,
            CHILD_Label, label("Disk cache folder"),
            LAYOUT_AddChild, gad[G_VERIFY] = ChooserObject,
                GA_ID, G_VERIFY,
                CHOOSER_PopUp, TRUE,
                CHOOSER_LabelArray, (ULONG)verify_labels,
                CHOOSER_Selected, edit.verify,
            End,
            CHILD_Label, label("Check pages"),
            LAYOUT_AddImage, label("Reload always checks with the server."),
            LAYOUT_AddChild, SpaceObject, End,
        End,
        /* Network */
        PAGE_Add, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_HTTP] = StringObject,
                    GA_ID, G_HTTP,
                    GA_TabCycle, TRUE,
                    STRINGA_MaxChars, PREFS_HOST_MAX - 1,
                    STRINGA_TextVal, (ULONG)edit.http_proxy,
                End,
                LAYOUT_AddChild, gad[G_HTTPPORT] = IntegerObject,
                    GA_ID, G_HTTPPORT,
                    GA_TabCycle, TRUE,
                    INTEGER_Minimum, 1,
                    INTEGER_Maximum, 65535,
                    INTEGER_MaxChars, 5,
                    INTEGER_Number, edit.http_proxy_port,
                End,
                CHILD_Label, label("Port"),
                CHILD_WeightedWidth, 30,
            End,
            CHILD_Label, label("HTTP proxy"),
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_SECURE] = StringObject,
                    GA_ID, G_SECURE,
                    GA_TabCycle, TRUE,
                    STRINGA_MaxChars, PREFS_HOST_MAX - 1,
                    STRINGA_TextVal, (ULONG)edit.secure_proxy,
                End,
                LAYOUT_AddChild, gad[G_SECUREPORT] = IntegerObject,
                    GA_ID, G_SECUREPORT,
                    GA_TabCycle, TRUE,
                    INTEGER_Minimum, 1,
                    INTEGER_Maximum, 65535,
                    INTEGER_MaxChars, 5,
                    INTEGER_Number, edit.secure_proxy_port,
                End,
                CHILD_Label, label("Port"),
                CHILD_WeightedWidth, 30,
            End,
            CHILD_Label, label("Secure proxy"),
            LAYOUT_AddChild, gad[G_NOPROXY] = StringObject,
                GA_ID, G_NOPROXY,
                GA_TabCycle, TRUE,
                STRINGA_MaxChars, PREFS_URL_MAX - 1,
                STRINGA_TextVal, (ULONG)edit.no_proxy,
            End,
            CHILD_Label, label("No proxy for"),
            LAYOUT_AddChild, gad[G_CONNS] = IntegerObject,
                GA_ID, G_CONNS,
                GA_TabCycle, TRUE,
                INTEGER_Minimum, 1,
                INTEGER_Maximum, 4,
                INTEGER_MaxChars, 1,
                INTEGER_Number, edit.connections < 1 ? 4 : edit.connections,
            End,
            CHILD_Label, label("Connections"),
            CHILD_WeightedWidth, 20,
            LAYOUT_AddImage, label("Leave empty to connect directly."),
            LAYOUT_AddImage, label("A secure proxy fetches https:// pages."),
            LAYOUT_AddImage, label("Connections: 1-4 kept open; fewer saves memory and CPU."),
            LAYOUT_AddChild, gad[G_COOKIES] = ChooserObject,
                GA_ID, G_COOKIES,
                CHOOSER_PopUp, TRUE,
                CHOOSER_LabelArray, (ULONG)cookie_labels,
                CHOOSER_Selected, edit.cookies,
            End,
            CHILD_Label, label("Cookies"),
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_AddChild, gad[G_CLEARCOOKIES] = ButtonObject,
                    GA_ID, G_CLEARCOOKIES, GA_RelVerify, TRUE, GA_Text, (ULONG)"Remove All Cookies Now",
                End,
                CHILD_WeightedWidth, 0,
                LAYOUT_AddChild, SpaceObject, End,
            End,
            LAYOUT_AddChild, SpaceObject, End,
        End,
        PAGE_Current, tab,
    End;
    if (!pages)
        return NULL;

    return WindowObject,
        WA_Title, (ULONG)"Walkabout Preferences",
        WA_PubScreen, (ULONG)scr,
        WA_Activate, TRUE,
        WA_DragBar, TRUE,
        WA_CloseGadget, TRUE,
        WA_DepthGadget, TRUE,
        WA_SizeGadget, TRUE,
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_ParentGroup, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, gad[G_TABS] = ClickTabObject,
                GA_ID, G_TABS,
                CLICKTAB_Labels, (ULONG)&tab_list,
                CLICKTAB_Current, tab,
                CLICKTAB_PageGroup, (ULONG)pages,
            End,
            CHILD_MinWidth, 620,        /* room for all eight tabs and the Network page */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_EvenSize, TRUE,
                LAYOUT_AddChild, gad[G_SAVE] = ButtonObject,
                    GA_ID, G_SAVE, GA_RelVerify, TRUE, GA_Text, (ULONG)"_Save",
                End,
                LAYOUT_AddChild, gad[G_USE] = ButtonObject,
                    GA_ID, G_USE, GA_RelVerify, TRUE, GA_Text, (ULONG)"_Use",
                End,
                LAYOUT_AddChild, gad[G_CANCEL] = ButtonObject,
                    GA_ID, G_CANCEL, GA_RelVerify, TRUE, GA_Text, (ULONG)"_Cancel",
                End,
            End,
            CHILD_WeightedHeight, 0,
        End,
    End;
}

int prefswin_open(struct Screen *scr, const Prefs *current, int tab, const char **why)
{
    if (win_obj) {
        if (win) {
            WindowToFront(win);
            ActivateWindow(win);
        }
        return 0;
    }
    if (!prefswin_open_classes()) {
        *why = "The Preferences window needs the ReAction gadgets of AmigaOS 3.2 "
               "(clicktab, chooser, checkbox, getfont, getcolor, integer, listbrowser).";
        return -1;
    }
    if (!make_tabs()) {
        *why = "Out of memory.";
        return -1;
    }
    edit = *current;
    memset(gad, 0, sizeof(gad));
    helper_sel = -1;
    build_helper_list();
    win_obj = make_window(scr, tab);
    if (!win_obj || !(win = (struct Window *)RA_OpenWindow(win_obj))) {
        if (win_obj)
            DisposeObject(win_obj);
        win_obj = NULL;
        free_tabs();
        free_helper_list();
        *why = "Can't open the Preferences window.";
        return -1;
    }
    return 0;
}

BOOL prefswin_is_open(void)
{
    return win_obj != NULL;
}

ULONG prefswin_sigmask(void)
{
    ULONG mask = 0;
    if (win_obj)
        GetAttr(WINDOW_SigMask, win_obj, &mask);
    return mask;
}

static ULONG get(int id, ULONG attr)
{
    ULONG v = 0;
    GetAttr(attr, gad[id], &v);
    return v;
}

static void copy_string(int id, char *out, int outlen)
{
    STRPTR s = (STRPTR)get(id, STRINGA_TextVal);
    char *e;
    const char *b = s ? (const char *)s : "";
    while (*b == ' ')
        b++;
    snprintf(out, (size_t)outlen, "%s", b);
    for (e = out + strlen(out) - 1; e >= out && *e == ' '; e--)
        *e = '\0';
}

static void read_font(int id, char *name, int namelen, int *size)
{
    struct TextAttr *ta = (struct TextAttr *)get(id, GETFONT_TextAttr);
    int n;
    if (!ta || !ta->ta_Name)
        return;
    snprintf(name, (size_t)namelen, "%s", (const char *)ta->ta_Name);
    n = (int)strlen(name);
    if (n > 5 && strcmp(name + n - 5, ".font") == 0)
        name[n - 5] = '\0';
    if (ta->ta_YSize > 0)
        *size = ta->ta_YSize;
}

static void collect(Prefs *p)
{
    *p = edit;
    p->toolbar = (int)get(G_TOOLBAR, CHOOSER_Selected);
    p->start = (int)get(G_START, CHOOSER_Selected);
    copy_string(G_HOME, p->home, sizeof(p->home));
    if (!p->home[0])
        strcpy(p->home, "about:home");
    p->underline_links = get(G_UNDERLINE, GA_Selected) != 0;
    read_font(G_FONT, p->font, sizeof(p->font), &p->font_size);
    read_font(G_FIXED, p->fixed_font, sizeof(p->fixed_font), &p->fixed_size);
    if (get(G_USEBOLD, GA_Selected)) {
        int ignored = 0;                  /* sizes follow the proportional font */
        read_font(G_BOLD, p->bold_font, sizeof(p->bold_font), &ignored);
    } else {
        p->bold_font[0] = '\0';
    }
    p->text_color = get(G_TEXT, GETCOLOR_Color) & 0xFFFFFF;
    p->bg_color = get(G_BG, GETCOLOR_Color) & 0xFFFFFF;
    p->link_color = get(G_LINK, GETCOLOR_Color) & 0xFFFFFF;
    p->followed_color = get(G_FOLLOWED, GETCOLOR_Color) & 0xFFFFFF;
    p->always_my_colors = get(G_MYCOLOURS, GA_Selected) != 0;
    p->auto_images = get(G_AUTOIMG, GA_Selected) != 0;
    p->use_css = get(G_CSS, GA_Selected) != 0;
    copy_string(G_HTTP, p->http_proxy, sizeof(p->http_proxy));
    p->http_proxy_port = (int)get(G_HTTPPORT, INTEGER_Number);
    copy_string(G_SECURE, p->secure_proxy, sizeof(p->secure_proxy));
    p->secure_proxy_port = (int)get(G_SECUREPORT, INTEGER_Number);
    copy_string(G_NOPROXY, p->no_proxy, sizeof(p->no_proxy));
    p->connections = (int)get(G_CONNS, INTEGER_Number);
    if (p->connections < 1 || p->connections > 4)
        p->connections = 4;
    copy_string(G_DOWNLOADS, p->download_dir, sizeof(p->download_dir));
    if (!p->download_dir[0])
        strcpy(p->download_dir, "RAM:");
    copy_string(G_MAIL, p->mail_program, sizeof(p->mail_program));
    p->cookies = (int)get(G_COOKIES, CHOOSER_Selected);
    p->mem_cache_kb = (int)get(G_MEMCACHE, INTEGER_Number);
    p->disk_cache_kb = (int)get(G_DISKCACHE, INTEGER_Number);
    copy_string(G_CACHEDIR, p->cache_dir, sizeof(p->cache_dir));
    if (!p->cache_dir[0])
        strcpy(p->cache_dir, "PROGDIR:Cache");
    p->verify = (int)get(G_VERIFY, CHOOSER_Selected);
    store_helper();
    {
        /* keep only helpers that can match something; Open needs a program */
        int i, n = 0;
        for (i = 0; i < edit.nhelpers; i++) {
            Helper h = edit.helpers[i];
            if (!h.type[0] && !h.exts[0])
                continue;
            if (h.action == HELP_OPEN && !h.program[0])
                h.action = HELP_SAVE;
            p->helpers[n++] = h;
        }
        p->nhelpers = n;
    }
}

int prefswin_handle(Prefs *out)
{
    ULONG result;
    UWORD code;
    int done = PW_NONE;

    if (!win_obj)
        return PW_NONE;
    while (done == PW_NONE && (result = RA_HandleInput(win_obj, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            done = PW_CANCEL;
            break;
        case WMHI_GADGETUP:
            switch (result & WMHI_GADGETMASK) {
            case G_USEBOLD:
                SetGadgetAttrs((struct Gadget *)gad[G_BOLD], win, NULL,
                               GA_Disabled, get(G_USEBOLD, GA_Selected) == 0, TAG_END);
                break;
            case G_FONT:
            case G_FIXED:
            case G_BOLD:
                DoMethod(gad[result & WMHI_GADGETMASK], GFONT_REQUEST, (ULONG)win);
                break;
            case G_TEXT: case G_BG: case G_LINK: case G_FOLLOWED:
                DoMethod(gad[result & WMHI_GADGETMASK], GCOLOR_REQUEST, (ULONG)win);
                break;
            case G_CLEARMEM:
                cache_clear_memory();
                break;
            case G_CLEARDISK: {
                struct EasyStruct es = { sizeof(struct EasyStruct), 0, (STRPTR)"Walkabout",
                    (STRPTR)"This will remove all the files in\nyour disk cache. Are you sure?",
                    (STRPTR)"Clear|Cancel" };
                if (EasyRequest(win, &es, NULL, NULL) == 1)
                    cache_clear_disk();
                break;
            }
            case G_CLEARCOOKIES: {
                struct EasyStruct es = { sizeof(struct EasyStruct), 0, (STRPTR)"Walkabout",
                    (STRPTR)"This will remove all your cookies, so\nyou'll have to log in to sites again.\nAre you sure?",
                    (STRPTR)"Remove|Cancel" };
                if (EasyRequest(win, &es, NULL, NULL) == 1)
                    forget_cookies();
                break;
            }
            case G_MAILPICK: {
                char cmd[PREFS_URL_MAX];
                if (pick_mail_program(win, cmd, sizeof(cmd)))
                    SetGadgetAttrs((struct Gadget *)gad[G_MAIL], win, NULL, STRINGA_TextVal, (ULONG)cmd, TAG_END);
                break;
            }
            case G_HLIST:
                store_helper();
                helper_sel = (int)(LONG)get(G_HLIST, LISTBROWSER_Selected);
                if (helper_sel >= edit.nhelpers)
                    helper_sel = -1;
                refresh_helper_list();
                show_helper();
                break;
            case G_HTYPE: case G_HEXTS: case G_HPROG: case G_HACTION:
                store_helper();
                refresh_helper_list();
                show_helper();
                break;
            case G_HPICK: {
                char cmd[HELPER_PROG_MAX];
                if (helper_sel >= 0 && pick_program(win, cmd, sizeof(cmd))) {
                    SetGadgetAttrs((struct Gadget *)gad[G_HPROG], win, NULL, STRINGA_TextVal, (ULONG)cmd, TAG_END);
                    store_helper();
                    refresh_helper_list();
                }
                break;
            }
            case G_HNEW:
                store_helper();
                if (edit.nhelpers < HELPERS_MAX) {
                    Helper *h = &edit.helpers[edit.nhelpers];
                    memset(h, 0, sizeof(*h));
                    h->action = HELP_SAVE;
                    helper_sel = edit.nhelpers++;
                    refresh_helper_list();
                    show_helper();
                } else {
                    DisplayBeep(win->WScreen);
                }
                break;
            case G_HREMOVE:
                if (helper_sel >= 0 && helper_sel < edit.nhelpers) {
                    memmove(&edit.helpers[helper_sel], &edit.helpers[helper_sel + 1],
                            sizeof(Helper) * (size_t)(edit.nhelpers - helper_sel - 1));
                    edit.nhelpers--;
                    helper_sel = -1;
                    refresh_helper_list();
                    show_helper();
                }
                break;
            case G_SAVE:   done = PW_SAVE; break;
            case G_USE:    done = PW_USE; break;
            case G_CANCEL: done = PW_CANCEL; break;
            }
            break;
        }
    }
    if (done == PW_SAVE || done == PW_USE)
        collect(out);
    if (done != PW_NONE) {
        DisposeObject(win_obj);
        win_obj = NULL;
        win = NULL;
        free_tabs();
        free_helper_list();
    }
    return done;
}

void prefswin_close(void)
{
    if (win_obj) {
        DisposeObject(win_obj);
        win_obj = NULL;
        win = NULL;
        free_tabs();
        free_helper_list();
    }
    close_libs();
}
