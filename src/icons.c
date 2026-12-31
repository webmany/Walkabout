#include <string.h>

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/imageclass.h>
#include <intuition/classusr.h>
#include <graphics/view.h>
#include <utility/hooks.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/utility.h>

#include "icons.h"
#include "icons_data.h"

#define NCOLOURS (sizeof(icon_colours) - 1)

static Class *cls;
static struct Screen *pen_screen;
static LONG pens[NCOLOURS];

typedef struct {
    int which;
    const char *label;
    struct TextFont *font;
} IconData;

static ULONG super_method(Class *cl, Object *o, Msg msg)
{
    /* The superclass dispatcher hook is the first member of its IClass. */
    return CallHookPkt(&cl->cl_Super->cl_Dispatcher, o, msg);
}

static int label_width(IconData *d)
{
    struct RastPort rp;
    if (!d->label || !d->font)
        return 0;
    InitRastPort(&rp);
    SetFont(&rp, d->font);
    return TextLength(&rp, (STRPTR)d->label, (UWORD)strlen(d->label));
}

/* Draw the picture with its top-left at (x, y). In the disabled state every
   pixel is drawn in one grey, like a ghosted icon. */
static void draw_pixels(struct RastPort *rp, int which, int x, int y, LONG ghost)
{
    int row;
    for (row = 0; row < ICON_H; row++) {
        const char *r = icon_rows[which][row];
        int col = 0;
        while (col < ICON_W) {
            char ch = r[col];
            int start = col;
            const char *p;
            while (col < ICON_W && r[col] == ch)
                col++;
            if (ch == '.')
                continue;
            p = strchr(icon_colours, ch);
            if (!p)
                continue;
            {
                LONG pen = ghost >= 0 ? ghost : pens[p - icon_colours];
                SetAPen(rp, (ULONG)(pen >= 0 ? pen : 1));   /* 1: black on Workbench */
            }
            RectFill(rp, x + start, y + row, x + col - 1, y + row);
        }
    }
}

static ULONG do_draw(Class *cl, Object *o, struct impDraw *msg)
{
    IconData *d = INST_DATA(cl, o);
    struct Image *im = (struct Image *)o;
    struct RastPort *rp = msg->imp_RPort;
    struct DrawInfo *dri = msg->imp_DrInfo;
    int x = msg->imp_Offset.X + im->LeftEdge;
    int y = msg->imp_Offset.Y + im->TopEdge;
    int shift = (msg->imp_State == IDS_SELECTED || msg->imp_State == IDS_INACTIVESELECTED) ? 1 : 0;
    BOOL disabled = msg->imp_State == IDS_DISABLED || msg->imp_State == IDS_INACTIVEDISABLED ||
                    msg->imp_State == IDS_SELECTEDDISABLED;
    LONG ghost = -1;

    if (!rp)
        return 0;
    /* Disabled buttons are ghosted by button.gadget itself; drawing a grey
       silhouette as well looks muddy, so keep the colours. */
    (void)ghost;

    if (d->which >= 0)
        draw_pixels(rp, d->which, x + (im->Width - ICON_W) / 2 + shift, y + shift, ghost);

    if (d->label && d->font) {
        struct TextFont *old = rp->Font;
        int tw = label_width(d);
        SetFont(rp, d->font);
        SetDrMd(rp, JAM1);
        SetAPen(rp, dri ? dri->dri_Pens[disabled ? SHADOWPEN : TEXTPEN] : 1);
        Move(rp, x + (im->Width - tw) / 2 + shift,
             y + (d->which >= 0 ? ICON_H + 2 : 1) + d->font->tf_Baseline + shift);
        Text(rp, (STRPTR)d->label, (UWORD)strlen(d->label));
        SetFont(rp, old);
    }
    return 0;
}

static ULONG dispatch(Class *cl __asm("a0"), Object *o __asm("a2"), Msg msg __asm("a1"))
{
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *obj = (Object *)super_method(cl, o, msg);
        if (obj) {
            struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList;
            IconData *d = INST_DATA(cl, obj);
            struct Image *im = (struct Image *)obj;
            int lw;

            d->which = (int)(LONG)GetTagData(ICONA_Which, 0, tags);
            if (d->which >= ICON_COUNT)
                d->which = 0;               /* -1: label only, no picture */
            d->label = (const char *)GetTagData(ICONA_Label, 0, tags);
            d->font = (struct TextFont *)GetTagData(ICONA_Font, 0, tags);
            lw = label_width(d);
            if (d->which < 0) {
                im->Width = lw + 8;
                im->Height = (d->font ? d->font->tf_YSize : 8) + 2;
            } else {
                im->Width = (lw > ICON_W ? lw : ICON_W) + 4;
                im->Height = ICON_H + (d->font && d->label ? 2 + d->font->tf_YSize : 0);
            }
        }
        return (ULONG)obj;
    }
    case IM_DRAW:
    case IM_DRAWFRAME:
        return do_draw(cl, o, (struct impDraw *)msg);
    }
    return super_method(cl, o, msg);
}

int icons_init(struct Screen *scr)
{
    unsigned i;

    pen_screen = scr;
    for (i = 0; i < NCOLOURS; i++) {
        pens[i] = ObtainBestPen(scr->ViewPort.ColorMap,
                                icon_rgb[i][0] * 0x01010101UL,
                                icon_rgb[i][1] * 0x01010101UL,
                                icon_rgb[i][2] * 0x01010101UL,
                                OBP_Precision, PRECISION_ICON,
                                TAG_END);
    }

    cls = MakeClass(NULL, (ClassID)"imageclass", NULL, sizeof(IconData), 0);
    if (!cls)
        return -1;
    cls->cl_Dispatcher.h_Entry = (void *)dispatch;
    return 0;
}

void icons_free(void)
{
    unsigned i;
    if (cls) {
        FreeClass(cls);
        cls = NULL;
    }
    if (pen_screen) {
        for (i = 0; i < NCOLOURS; i++)
            if (pens[i] >= 0)
                ReleasePen(pen_screen->ViewPort.ColorMap, (ULONG)pens[i]);
        pen_screen = NULL;
    }
}

Class *icons_class(void)
{
    return cls;
}
