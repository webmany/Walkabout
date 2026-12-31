#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "forms.h"

static int set_value(FieldState *f, const char *s)
{
    int n = (int)strlen(s);
    if (n + 1 > f->cap) {
        int cap = n + 64;
        char *nv = realloc(f->value, (size_t)cap);
        if (!nv)
            return -1;
        f->value = nv;
        f->cap = cap;
    }
    memcpy(f->value, s, (size_t)n + 1);
    f->len = n;
    f->cursor = n;
    f->scroll = 0;
    return 0;
}

static int has_text(int type)
{
    return type == FC_TEXT || type == FC_PASSWORD || type == FC_HIDDEN || type == FC_TEXTAREA;
}

int forms_set_file(FormState *fs, int control, const char *path)
{
    if (control < 0 || control >= fs->n)
        return -1;
    return set_value(&fs->f[control], path ? path : "");
}

static int init_one(FieldState *f, const DocControl *c, const Doc *doc)
{
    f->checked = c->checked;
    f->selected = c->selected;
    if (c->type == FC_SELECT && c->multiple && c->nopts > 0) {
        int k;
        if (!f->opts && !(f->opts = malloc((size_t)c->nopts)))
            return -1;
        for (k = 0; k < c->nopts; k++)
            f->opts[k] = doc->options[c->opt_first + k].selected;
    }
    if (has_text(c->type))
        return set_value(f, doc_str(doc, c->value));
    if (c->type == FC_FILE)
        return set_value(f, "");
    return 0;
}

int forms_init(FormState *fs, const Doc *doc)
{
    long i;
    fs->f = NULL;
    fs->n = 0;
    fs->focus = -1;
    if (!doc || !doc->ncontrols)
        return 0;
    fs->f = calloc((size_t)doc->ncontrols, sizeof(FieldState));
    if (!fs->f)
        return -1;
    fs->n = (int)doc->ncontrols;
    for (i = 0; i < doc->ncontrols; i++)
        if (init_one(&fs->f[i], &doc->controls[i], doc) != 0) {
            forms_free(fs);
            return -1;
        }
    /* only one radio button per group can be on: the last one marked */
    for (i = 0; i < doc->ncontrols; i++)
        if (doc->controls[i].type == FC_RADIO && doc->controls[i].checked)
            forms_click(fs, doc, (int)i);
    return 0;
}

void forms_free(FormState *fs)
{
    int i;
    for (i = 0; i < fs->n; i++) {
        free(fs->f[i].value);
        free(fs->f[i].opts);
    }
    free(fs->f);
    fs->f = NULL;
    fs->n = 0;
    fs->focus = -1;
}

void forms_reset(FormState *fs, const Doc *doc, int form)
{
    int i;
    for (i = 0; i < fs->n; i++)
        if (doc->controls[i].form == form)
            init_one(&fs->f[i], &doc->controls[i], doc);
    for (i = 0; i < fs->n; i++)
        if (doc->controls[i].form == form && doc->controls[i].type == FC_RADIO && doc->controls[i].checked)
            forms_click(fs, doc, i);
}

void forms_click(FormState *fs, const Doc *doc, int control)
{
    const DocControl *c;
    int i;
    if (control < 0 || control >= fs->n)
        return;
    c = &doc->controls[control];
    if (c->type == FC_CHECKBOX) {
        fs->f[control].checked = !fs->f[control].checked;
    } else if (c->type == FC_RADIO) {
        for (i = 0; i < fs->n; i++) {
            const DocControl *o = &doc->controls[i];
            if (o->type == FC_RADIO && o->form == c->form &&
                strcmp(doc_str(doc, o->name), doc_str(doc, c->name)) == 0)
                fs->f[i].checked = 0;
        }
        fs->f[control].checked = 1;
    }
}

void forms_toggle_option(FormState *fs, const Doc *doc, int control, int option)
{
    if (control < 0 || control >= fs->n || !fs->f[control].opts ||
        option < 0 || option >= doc->controls[control].nopts)
        return;
    fs->f[control].opts[option] = !fs->f[control].opts[option];
}

int forms_options_on(const FormState *fs, const Doc *doc, int control, int *first)
{
    int k, n = 0;
    *first = -1;
    if (control < 0 || control >= fs->n || !fs->f[control].opts)
        return 0;
    for (k = 0; k < doc->controls[control].nopts; k++)
        if (fs->f[control].opts[k]) {
            if (*first < 0)
                *first = k;
            n++;
        }
    return n;
}

int forms_wrap(const char *s, int len, int cols, int *starts, int max)
{
    int n = 0, ls = 0;
    if (cols < 1)
        cols = 1;
    if (max < 1)
        return 0;
    starts[n++] = 0;
    for (;;) {
        int e = ls;
        while (e < len && s[e] != '\n')
            e++;
        while (e - ls > cols && n < max) {
            int k, ns = ls + cols;
            for (k = ls + cols; k > ls; k--)
                if (s[k] == ' ') {
                    ns = k + 1;             /* the space stays at the end of the line */
                    break;
                }
            starts[n++] = ns;
            ls = ns;
        }
        if (e >= len || n >= max)
            break;
        starts[n++] = e + 1;
        ls = e + 1;
    }
    return n;
}

int forms_wrap_row(const int *starts, int n, int pos)
{
    int r = 0;
    while (r + 1 < n && starts[r + 1] <= pos)
        r++;
    return r;
}

#define WRAP_MAX 2000

/* Up or down a shown line in a text area, keeping the column. */
static void move_row(FieldState *f, const DocControl *c, int delta)
{
    static int starts[WRAP_MAX];
    int n = forms_wrap(f->value, f->len, c->cols, starts, WRAP_MAX);
    int r = forms_wrap_row(starts, n, f->cursor), col = f->cursor - starts[r], end;
    r += delta;
    if (r < 0 || r >= n)
        return;
    end = r + 1 < n ? starts[r + 1] : f->len;
    if (end > starts[r] && r + 1 < n)
        end--;                          /* not past the newline or wrap point */
    f->cursor = starts[r] + col < end ? starts[r] + col : end;
}

int forms_key(FormState *fs, const Doc *doc, int key)
{
    FieldState *f;
    const DocControl *c;
    if (fs->focus < 0 || fs->focus >= fs->n)
        return FORMS_NOTHING;
    f = &fs->f[fs->focus];
    c = &doc->controls[fs->focus];
    if (!has_text(c->type) || c->type == FC_HIDDEN)
        return FORMS_NOTHING;
    if (f->cursor > f->len)
        f->cursor = f->len;

    switch (key) {
    case FK_LEFT:  if (f->cursor > 0) f->cursor--; return FORMS_CHANGED;
    case FK_RIGHT: if (f->cursor < f->len) f->cursor++; return FORMS_CHANGED;
    case FK_HOME:  f->cursor = 0; return FORMS_CHANGED;
    case FK_END:   f->cursor = f->len; return FORMS_CHANGED;
    case FK_UP:
    case FK_DOWN:
        if (c->type != FC_TEXTAREA)
            return FORMS_NOTHING;
        move_row(f, c, key == FK_UP ? -1 : 1);
        return FORMS_CHANGED;
    case FK_BACKSPACE:
        if (f->cursor == 0)
            return FORMS_NOTHING;
        memmove(f->value + f->cursor - 1, f->value + f->cursor, (size_t)(f->len - f->cursor + 1));
        f->cursor--;
        f->len--;
        return FORMS_CHANGED;
    case FK_DELETE:
        if (f->cursor >= f->len)
            return FORMS_NOTHING;
        memmove(f->value + f->cursor, f->value + f->cursor + 1, (size_t)(f->len - f->cursor));
        f->len--;
        return FORMS_CHANGED;
    case FK_RETURN:
    case '\n':
        if (c->type != FC_TEXTAREA)
            return FORMS_SUBMIT;
        key = '\n';
        break;
    default:
        if (key < 32 || (key >= 127 && key < 160) || key > 255)
            return FORMS_NOTHING;
        break;
    }
    /* insert */
    if (c->maxlength > 0 && f->len >= c->maxlength)
        return FORMS_NOTHING;
    if (f->len + 2 > f->cap) {
        int cap = f->cap * 2 + 64;
        char *nv;
        if (cap > 65536 && f->len + 2 > 65536)
            return FORMS_NOTHING;
        nv = realloc(f->value, (size_t)cap);
        if (!nv)
            return FORMS_NOTHING;
        f->value = nv;
        f->cap = cap;
    }
    memmove(f->value + f->cursor + 1, f->value + f->cursor, (size_t)(f->len - f->cursor + 1));
    f->value[f->cursor++] = (char)key;
    f->len++;
    return FORMS_CHANGED;
}

/* ------------------------------------------------------------------ */

typedef struct {
    char *buf;
    long len, cap;
    int failed, utf8;
} Out;

static void put_raw(Out *o, const char *s, long n)
{
    if (o->failed)
        return;
    if (o->len + n + 1 > o->cap) {
        long cap = o->cap * 2 + n + 256;
        char *nb = realloc(o->buf, (size_t)cap);
        if (!nb) {
            o->failed = 1;
            return;
        }
        o->buf = nb;
        o->cap = cap;
    }
    memcpy(o->buf + o->len, s, (size_t)n);
    o->len += n;
    o->buf[o->len] = '\0';
}

static void put_byte_enc(Out *o, unsigned char c)
{
    static const char hex[] = "0123456789ABCDEF";
    char t[3];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '*') {
        t[0] = (char)c;
        put_raw(o, t, 1);
    } else if (c == ' ') {
        put_raw(o, "+", 1);
    } else {
        t[0] = '%';
        t[1] = hex[c >> 4];
        t[2] = hex[c & 15];
        put_raw(o, t, 3);
    }
}

static void put_enc(Out *o, const char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\n') {
            put_raw(o, "%0D%0A", 6);        /* line breaks go as CR LF */
        } else if (c >= 0x80 && o->utf8) {
            put_byte_enc(o, (unsigned char)(0xC0 | (c >> 6)));
            put_byte_enc(o, (unsigned char)(0x80 | (c & 0x3F)));
        } else {
            put_byte_enc(o, c);
        }
    }
}

static void put_pair(Out *o, const char *name, const char *suffix, const char *value)
{
    if (o->len)
        put_raw(o, "&", 1);
    put_enc(o, name);
    if (suffix)
        put_raw(o, suffix, (long)strlen(suffix));
    put_raw(o, "=", 1);
    put_enc(o, value);
}

/* ---- multipart/form-data ---- */

static const char *boundary_of(void)
{
    return "----WalkaboutFormBoundary7MA4YWxkTrZu0gW";
}

/* Text as sent in a part: CR LF line breaks, UTF-8 if asked. */
static void put_text(Out *o, const char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char t[2];
        if (c == '\n') {
            put_raw(o, "\r\n", 2);
        } else if (c >= 0x80 && o->utf8) {
            t[0] = (char)(0xC0 | (c >> 6));
            t[1] = (char)(0x80 | (c & 0x3F));
            put_raw(o, t, 2);
        } else {
            t[0] = (char)c;
            put_raw(o, t, 1);
        }
    }
}

/* A name as it goes in a part header: quotes and line breaks escaped. */
static void put_header_name(Out *o, const char *s)
{
    for (; *s; s++) {
        if (*s == '"')
            put_raw(o, "%22", 3);
        else if (*s == '\n')
            put_raw(o, "%0A", 3);
        else if (*s == '\r')
            put_raw(o, "%0D", 3);
        else
            put_text(o, (char[2]){ *s, 0 });
    }
}

static void part_start(Out *o, const char *name, const char *suffix)
{
    put_raw(o, "--", 2);
    put_raw(o, boundary_of(), (long)strlen(boundary_of()));
    put_raw(o, "\r\nContent-Disposition: form-data; name=\"", 40);
    put_header_name(o, name);
    if (suffix)
        put_raw(o, suffix, (long)strlen(suffix));
    put_raw(o, "\"", 1);
}

static void put_part(Out *o, const char *name, const char *suffix, const char *value)
{
    part_start(o, name, suffix);
    put_raw(o, "\r\n\r\n", 4);
    put_text(o, value);
    put_raw(o, "\r\n", 2);
}

static const char *guess_type(const char *file)
{
    static const char *types[][2] = {
        { ".txt", "text/plain" }, { ".html", "text/html" }, { ".htm", "text/html" },
        { ".jpg", "image/jpeg" }, { ".jpeg", "image/jpeg" }, { ".png", "image/png" },
        { ".gif", "image/gif" }, { ".lha", "application/x-lha" }, { ".zip", "application/zip" },
        { ".pdf", "application/pdf" }, { ".iff", "image/x-ilbm" }, { ".mod", "audio/x-mod" },
    };
    size_t n = strlen(file), k;
    for (k = 0; k < sizeof(types) / sizeof(types[0]); k++) {
        size_t e = strlen(types[k][0]), i;
        if (n <= e)
            continue;
        for (i = 0; i < e; i++) {
            char c = file[n - e + i];
            if (c >= 'A' && c <= 'Z')
                c += 32;
            if (c != types[k][0][i])
                break;
        }
        if (i == e)
            return types[k][1];
    }
    return "application/octet-stream";
}

/* A file part: 0, or -1 if the file couldn't be read. An empty path sends
   an empty part, as browsers do when no file was chosen. */
static int put_file(Out *o, const char *name, const char *path)
{
    const char *base = path + strlen(path);
    FILE *fp = NULL;
    while (base > path && base[-1] != '/' && base[-1] != ':')
        base--;
    if (path[0] && !(fp = fopen(path, "rb")))
        return -1;
    part_start(o, name, NULL);
    put_raw(o, "; filename=\"", 12);
    put_header_name(o, base);
    put_raw(o, "\"\r\nContent-Type: ", 17);
    put_raw(o, guess_type(base), (long)strlen(guess_type(base)));
    put_raw(o, "\r\n\r\n", 4);
    if (fp) {
        char chunk[4096];
        size_t got;
        while ((got = fread(chunk, 1, sizeof(chunk), fp)) > 0)
            put_raw(o, chunk, (long)got);
        fclose(fp);
    }
    put_raw(o, "\r\n", 2);
    return 0;
}

const char *forms_multipart_type(void)
{
    static char t[100];
    snprintf(t, sizeof(t), "multipart/form-data; boundary=%s", boundary_of());
    return t;
}

static char *encode(const FormState *fs, const Doc *doc, int form, int submitter, int utf8, int multipart,
                    long *outlen, char *err, int errlen);

char *forms_encode(const FormState *fs, const Doc *doc, int form, int submitter, int utf8)
{
    return encode(fs, doc, form, submitter, utf8, 0, NULL, NULL, 0);
}

char *forms_encode_multipart(const FormState *fs, const Doc *doc, int form, int submitter, int utf8,
                             long *len, char *err, int errlen)
{
    return encode(fs, doc, form, submitter, utf8, 1, len, err, errlen);
}

#define PAIR(n, sfx, v) (multipart ? put_part(&o, n, sfx, v) : put_pair(&o, n, sfx, v))

static char *encode(const FormState *fs, const Doc *doc, int form, int submitter, int utf8, int multipart,
                    long *outlen, char *err, int errlen)
{
    Out o;
    int i;
    memset(&o, 0, sizeof(o));
    o.utf8 = utf8;
    put_raw(&o, "", 0);
    for (i = 0; i < fs->n; i++) {
        const DocControl *c = &doc->controls[i];
        const FieldState *f = &fs->f[i];
        const char *name = doc_str(doc, c->name);
        if (c->form != form || !name[0])
            continue;
        switch (c->type) {
        case FC_TEXT: case FC_PASSWORD: case FC_HIDDEN: case FC_TEXTAREA:
            PAIR(name, NULL, f->value ? f->value : "");
            break;
        case FC_FILE:
            if (!multipart) {
                /* without multipart only the file's name can be sent */
                const char *v = f->value ? f->value : "", *b = v + strlen(v);
                while (b > v && b[-1] != '/' && b[-1] != ':')
                    b--;
                put_pair(&o, name, NULL, b);
            } else if (put_file(&o, name, f->value ? f->value : "") != 0) {
                if (err)
                    snprintf(err, (size_t)errlen, "%s couldn't be read.", f->value);
                free(o.buf);
                return NULL;
            }
            break;
        case FC_CHECKBOX: case FC_RADIO:
            if (f->checked)
                PAIR(name, NULL, doc_str(doc, c->value));
            break;
        case FC_SELECT:
            if (f->opts) {
                int k;
                for (k = 0; k < c->nopts; k++)
                    if (f->opts[k])
                        PAIR(name, NULL, doc_str(doc, doc->options[c->opt_first + k].value));
            } else if (c->nopts > 0 && f->selected >= 0 && f->selected < c->nopts)
                PAIR(name, NULL, doc_str(doc, doc->options[c->opt_first + f->selected].value));
            break;
        case FC_SUBMIT:
            if (i != submitter)
                break;
            if (c->image) {
                char n[16];
                snprintf(n, sizeof(n), "%d", f->click_x);
                PAIR(name, ".x", n);
                snprintf(n, sizeof(n), "%d", f->click_y);
                PAIR(name, ".y", n);
            } else {
                PAIR(name, NULL, doc_str(doc, c->value));
            }
            break;
        }
    }
    if (multipart) {
        put_raw(&o, "--", 2);
        put_raw(&o, boundary_of(), (long)strlen(boundary_of()));
        put_raw(&o, "--\r\n", 4);
    }
    if (o.failed) {
        free(o.buf);
        if (err)
            snprintf(err, (size_t)errlen, "Not enough memory to send the form.");
        return NULL;
    }
    if (outlen)
        *outlen = o.len;
    return o.buf;
}

int forms_target(const Doc *doc, int form, const char *action_abs, const char *data,
                 char *out, int outlen)
{
    int post = form >= 0 && form < doc->nforms && doc->forms[form].post;
    char *q;
    snprintf(out, (size_t)outlen, "%s", action_abs);
    if ((q = strchr(out, '#')) != NULL)
        *q = '\0';
    if (post)
        return 1;
    if ((q = strchr(out, '?')) != NULL)
        *q = '\0';                      /* GET replaces the query */
    {
        int n = (int)strlen(out);
        snprintf(out + n, (size_t)(outlen - n), "?%s", data);
    }
    return 0;
}
