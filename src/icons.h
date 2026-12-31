#ifndef BB_ICONS_H
#define BB_ICONS_H

#include <exec/types.h>
#include <intuition/classes.h>
#include <intuition/screens.h>
#include <graphics/text.h>

/* Toolbar icons: a BOOPSI image class that draws one of our pixel-art icons
   with a text label underneath, for use with button.gadget's
   BUTTON_RenderImage. */

#define ICONA_Dummy  (TAG_USER + 0x4242000)
#define ICONA_Which  (ICONA_Dummy + 1)   /* ICON_BACK ... (icons_data.h); -1 = label only */
#define ICONA_Label  (ICONA_Dummy + 2)   /* STRPTR shown under the picture */
#define ICONA_Font   (ICONA_Dummy + 3)   /* struct TextFont * for the label */

/* Make the class and get pens for the icon colours. Returns 0 on success. */
int    icons_init(struct Screen *scr);
void   icons_free(void);
Class *icons_class(void);

#endif
