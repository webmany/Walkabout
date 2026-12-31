#ifndef BB_PRINT_H
#define BB_PRINT_H

#include "page.h"

/* Called between strips: done and total are in page lines. Return
   non-zero to stop printing. */
typedef int (*PrintProgressFn)(void *userdata, long done, long total, int sheet);

/* Print the whole page through printer.device (the printer chosen in
   Prefs/Printer), width pixels wide, as on screen but black on white.
   Breaks between sheets avoid cutting lines of text. Returns 0 when
   printed, 1 when stopped, -1 with a message in err. */
int print_page(Page *pg, struct Screen *scr, int width,
               PrintProgressFn progress, void *userdata, char *err, int errlen);

#endif
