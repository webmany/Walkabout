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
    short click_x, click_y; /* image submit: where it was clicked */
    unsigned char *opts;    /* multiple select: one flag per option */
} FieldState;

typedef struct {
    FieldState *f;          /* one per doc->controls entry */
    int n;
    int focus;              /* control taking typing, or -1 */
} FormState;

/* Keys for forms_key besides characters */
enum { FK_BACKSPACE = 8, FK_RETURN = 13, FK_DELETE = 127,
       FK_LEFT = 0x100, FK_RIGHT, FK_HOME, FK_END, FK_UP, FK_DOWN };

/* forms_key results */
enum { FORMS_NOTHING, FORMS_CHANGED, FORMS_SUBMIT };

int   forms_init(FormState *fs, const Doc *doc);       /* 0, or -1 if out of memory */
void  forms_free(FormState *fs);
void  forms_reset(FormState *fs, const Doc *doc, int form);

/* A click on a checkbox or radio button. */
void  forms_click(FormState *fs, const Doc *doc, int control);

/* Turn an option of a multiple select on or off. */
void  forms_toggle_option(FormState *fs, const Doc *doc, int control, int option);

/* Multiple select: how many options are on, and the first one (-1). */
int   forms_options_on(const FormState *fs, const Doc *doc, int control, int *first);

/* Text area lines as shown: s wrapped at 'cols' characters (at a space
   where there is one) and at newlines. Fills starts[] with where each
   shown line begins, up to max of them; returns how many. */
int   forms_wrap(const char *s, int len, int cols, int *starts, int max);

/* The shown line holding position pos. */
int   forms_wrap_row(const int *starts, int n, int pos);

/* A key for the focused field. */
int   forms_key(FormState *fs, const Doc *doc, int key);

/* The form's data, application/x-www-form-urlencoded, sent as if
   'submitter' (a submit button, or -1) was pressed. Text goes out as
   UTF-8 if utf8 is set, else Latin-1. malloc'd; NULL if out of memory. */
char *forms_encode(const FormState *fs, const Doc *doc, int form, int submitter, int utf8);

/* The same as multipart/form-data, for forms with enctype= that (file
   uploads): chosen files are read in whole. *len gets the length (the
   data may hold NUL bytes). NULL with err set if a file can't be read or
   memory runs out. Send it with forms_multipart_type() as Content-Type. */
char *forms_encode_multipart(const FormState *fs, const Doc *doc, int form, int submitter, int utf8,
                             long *len, char *err, int errlen);
const char *forms_multipart_type(void);

/* Choose the file a file control sends ("" for none). 0, or -1. */
int   forms_set_file(FormState *fs, int control, const char *path);

/* Where the form goes: base is the address of the page, out gets the
   address to load (for GET with the data after a '?'). Returns 1 for
   POST (data goes in the body), 0 for GET. */
int   forms_target(const Doc *doc, int form, const char *action_abs, const char *data,
                   char *out, int outlen);

#endif
