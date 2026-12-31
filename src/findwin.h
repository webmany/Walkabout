#ifndef WA_FINDWIN_H
#define WA_FINDWIN_H

#include <exec/types.h>
#include <intuition/screens.h>

/* The Find window: text to look for, Match case, Find and Close. It stays
   open so Find can be pressed again for the next match. */

enum { FW_NONE, FW_FIND, FW_CLOSE };

int   findwin_open(struct Screen *scr, const char *text, BOOL match_case, const char **why);
BOOL  findwin_is_open(void);
ULONG findwin_sigmask(void);

/* FW_FIND with the text and option filled in, FW_CLOSE when closed. */
int   findwin_handle(char *text, int textlen, BOOL *match_case);

void  findwin_close(void);

#endif
