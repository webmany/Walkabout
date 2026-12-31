#ifndef BB_PREFSWIN_H
#define BB_PREFSWIN_H

#include <exec/types.h>
#include <intuition/screens.h>

#include "prefs.h"

/* The Preferences window: tabs for Appearance, Fonts, Colours, Images,
   Apps, Helpers, Cache and Network, with Save, Use and Cancel like other AmigaOS preferences. */

enum { PTAB_APPEARANCE, PTAB_FONTS, PTAB_COLOURS, PTAB_IMAGES, PTAB_APPS, PTAB_HELPERS, PTAB_CACHE, PTAB_NETWORK };
enum { PW_NONE, PW_SAVE, PW_USE, PW_CANCEL };

/* Open it (or bring it to the front) showing these settings. 0 on success;
   on failure *why gets a message. */
int   prefswin_open(struct Screen *scr, const Prefs *current, int tab, const char **why);
BOOL  prefswin_is_open(void);
ULONG prefswin_sigmask(void);

/* Handle its input. Returns PW_SAVE or PW_USE with the edited settings in
   *out (the window has closed), PW_CANCEL when closed, else PW_NONE. */
int   prefswin_handle(Prefs *out);

void  prefswin_close(void);

/* Open the gadget classes this window uses (the Find window needs some of
   them too). Closed by prefswin_close(). */
BOOL  prefswin_open_classes(void);

/* Ask for a mail program with a file requester over 'win'; on success
   'out' gets the "Mail program" setting for it (see mail_command_for). */
BOOL  pick_mail_program(struct Window *win, char *out, int outlen);

#endif
