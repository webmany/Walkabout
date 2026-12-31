#ifndef WA_FORMS_H
#define WA_FORMS_H

#include "html.h"

/* What the user has done to a page's form controls, and turning a form
   into the data it sends. Portable, tested on the host. */

typedef struct {
    char *value;            /* text, password, textarea (NUL-terminated) */
    int   len, cap;
    int   cursor;           /* insertion point */
    int   scroll;           /* first character shown (one-line fields) */
    unsigned char checked;  /* checkbox, radio */
    short selected;         /* select */
} FieldState;

typedef struct {
    FieldState *f;          /* one per doc->controls entry */
    int n;
    int focus;              /* control taking typing, or -1 */
} FormState;

/* Keys for forms_key besides characters */
enum { FK_BACKSPACE = 8, FK_RETURN = 13, FK_DELETE = 127,
       FK_LEFT = 0x100, FK_RIGHT, FK_HOME, FK_END };

/* forms_key results */
enum { FORMS_NOTHING, FORMS_CHANGED, FORMS_SUBMIT };

int   forms_init(FormState *fs, const Doc *doc);       /* 0, or -1 if out of memory */
void  forms_free(FormState *fs);
void  forms_reset(FormState *fs, const Doc *doc, int form);

/* A click on a checkbox or radio button. */
void  forms_click(FormState *fs, const Doc *doc, int control);

/* A key for the focused field. */
int   forms_key(FormState *fs, const Doc *doc, int key);

/* The form's data, application/x-www-form-urlencoded, sent as if
   'submitter' (a submit button, or -1) was pressed. Text goes out as
   UTF-8 if utf8 is set, else Latin-1. malloc'd; NULL if out of memory. */
char *forms_encode(const FormState *fs, const Doc *doc, int form, int submitter, int utf8);

/* Where the form goes: base is the address of the page, out gets the
   address to load (for GET with the data after a '?'). Returns 1 for
   POST (data goes in the body), 0 for GET. */
int   forms_target(const Doc *doc, int form, const char *action_abs, const char *data,
                   char *out, int outlen);

#endif
