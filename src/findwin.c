#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>

#include <proto/exec.h>
#include <proto/intuition.h>

#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/button.h>
#include <gadgets/string.h>
#include <gadgets/checkbox.h>
#include <images/label.h>

#include <proto/window.h>
#include <proto/layout.h>
#include <proto/button.h>
#include <proto/string.h>
#include <proto/checkbox.h>
#include <proto/label.h>

#include <reaction/reaction_macros.h>
#include <clib/alib_protos.h>

#include "findwin.h"
#include "prefswin.h"

enum { G_TEXT = 1, G_CASE, G_FIND, G_CLOSE, G_COUNT };

static Object *win_obj, *gad[G_COUNT];
static struct Window *win;

int findwin_open(struct Screen *scr, const char *text, BOOL match_case, const char **why)
{
    if (win_obj) {
        if (win) {
            WindowToFront(win);
            ActivateWindow(win);
            ActivateLayoutGadget((struct Gadget *)gad[0], win, NULL, (ULONG)gad[G_TEXT]);
        }
        return 0;
    }
    if (!prefswin_open_classes()) {
        *why = "The Find window needs the ReAction gadgets of AmigaOS 3.2.";
        return -1;
    }
    memset(gad, 0, sizeof(gad));
    win_obj = WindowObject,
        WA_Title, (ULONG)"Find",
        WA_PubScreen, (ULONG)scr,
        WA_Activate, TRUE,
        WA_DragBar, TRUE,
        WA_CloseGadget, TRUE,
        WA_DepthGadget, TRUE,
        WA_SizeGadget, TRUE,
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_ParentGroup, gad[0] = VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_AddChild, gad[G_TEXT] = StringObject,
                GA_ID, G_TEXT,
                GA_RelVerify, TRUE,
                STRINGA_MaxChars, 200,
                STRINGA_TextVal, (ULONG)text,
            End,
            CHILD_Label, LabelObject, LABEL_Text, (ULONG)"Find what", End,
            CHILD_MinWidth, 260,
            LAYOUT_AddChild, gad[G_CASE] = CheckBoxObject,
                GA_ID, G_CASE,
                GA_Text, (ULONG)"Match case",
                GA_Selected, match_case,
            End,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_EvenSize, TRUE,
                LAYOUT_AddChild, gad[G_FIND] = ButtonObject,
                    GA_ID, G_FIND, GA_RelVerify, TRUE, GA_Text, (ULONG)"_Find",
                End,
                LAYOUT_AddChild, gad[G_CLOSE] = ButtonObject,
                    GA_ID, G_CLOSE, GA_RelVerify, TRUE, GA_Text, (ULONG)"_Close",
                End,
            End,
            CHILD_WeightedHeight, 0,
        End,
    End;
    if (!win_obj || !(win = (struct Window *)RA_OpenWindow(win_obj))) {
        if (win_obj)
            DisposeObject(win_obj);
        win_obj = NULL;
        *why = "Can't open the Find window.";
        return -1;
    }
    ActivateLayoutGadget((struct Gadget *)gad[0], win, NULL, (ULONG)gad[G_TEXT]);
    return 0;
}

BOOL findwin_is_open(void)
{
    return win_obj != NULL;
}

ULONG findwin_sigmask(void)
{
    ULONG mask = 0;
    if (win_obj)
        GetAttr(WINDOW_SigMask, win_obj, &mask);
    return mask;
}

int findwin_handle(char *text, int textlen, BOOL *match_case)
{
    ULONG result;
    UWORD code;
    int done = FW_NONE;

    if (!win_obj)
        return FW_NONE;
    while (done == FW_NONE && (result = RA_HandleInput(win_obj, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            done = FW_CLOSE;
            break;
        case WMHI_GADGETUP:
            switch (result & WMHI_GADGETMASK) {
            case G_TEXT:                    /* Return in the text field */
                if (code == 0x09)           /* Tab: not a Find */
                    break;
                /* fall through */
            case G_FIND:  done = FW_FIND; break;
            case G_CLOSE: done = FW_CLOSE; break;
            }
            break;
        }
    }
    if (done == FW_FIND) {
        STRPTR s = NULL;
        ULONG sel = 0;
        GetAttr(STRINGA_TextVal, gad[G_TEXT], (ULONG *)&s);
        GetAttr(GA_Selected, gad[G_CASE], &sel);
        snprintf(text, (size_t)textlen, "%s", s ? (const char *)s : "");
        *match_case = sel != 0;
        ActivateLayoutGadget((struct Gadget *)gad[0], win, NULL, (ULONG)gad[G_TEXT]);
    }
    if (done == FW_CLOSE)
        findwin_close();
    return done;
}

void findwin_close(void)
{
    if (win_obj) {
        DisposeObject(win_obj);
        win_obj = NULL;
        win = NULL;
    }
}
