#ifndef BB_HTML_H
#define BB_HTML_H

/* The HTML parser turns a page into a flat list of items: words, line
   breaks, block boundaries, rules, list bullets and boxes (images and form
   controls), each carrying its style. The layout engine positions them.
   Nothing here depends on AmigaOS, so it is tested on the host. */

enum {
    IT_TEXT,      /* a word (or a whole line inside <pre>) */
    IT_BREAK,     /* <br> or a newline in <pre> */
    IT_BLOCK,     /* block boundary; 'space' = gap in half lines */
    IT_HR,        /* horizontal rule */
    IT_BULLET,    /* list marker: text "3." for <ol>, empty for <ul> */
    IT_BOX,       /* form control (or image without src), drawn framed */
    IT_IMAGE,     /* <img>: 'image' indexes doc->images; text is the alt text */
    /* Tables: always well nested (the parser closes what the page leaves
       open). 'image' indexes doc->boxes for TABLE, ROW and CELL. */
    IT_TABLE,
    IT_ROW,
    IT_CELL,
    IT_CELL_END,
    IT_ROW_END,
    IT_TABLE_END,
    IT_CONTROL,   /* form control: 'image' indexes doc->controls; text is a button's label */
    IT_BG_START,  /* a block with a CSS background ('color' is the fill) starts... */
    IT_BG_END,    /* ...and ends; always paired */
    /* A floated block (CSS float on a div, figure, span...): its contents
       go in a column at the left or right ('align' AL_LEFT/AL_RIGHT) with
       the text wrapping beside it. 'image' indexes doc->boxes for its
       width, or -1. Always paired. */
    IT_FLOAT_START,
    IT_FLOAT_END,
    IT_CLEAR      /* move below floats: 'space' 1 left, 2 right, 3 both */
};

/* Form controls */
enum { FC_TEXT, FC_PASSWORD, FC_HIDDEN, FC_CHECKBOX, FC_RADIO, FC_SUBMIT, FC_RESET,
       FC_BUTTON, FC_TEXTAREA, FC_SELECT, FC_FILE };

typedef struct {
    long action;            /* pool offset, or -1 for the page's own address */
    unsigned char post;     /* method=post */
    unsigned char multipart; /* enctype=multipart/form-data (file uploads) */
    long target;            /* target= (pool offset), or -1 */
} DocForm;

/* Frames: a frameset page's <frameset>s and <frame>s, outermost first
   (each after the frameset it is in). */
typedef struct {
    short parent;           /* the frameset it is in, or -1 */
    unsigned char is_set;   /* a <frameset>; else a <frame> */
    unsigned char by_cols;  /* frameset: its parts side by side (cols=) */
    unsigned char border;   /* frameset: borders between its parts */
    long sizes;             /* frameset: rows= or cols= ("30%,*"), pool, or -1 */
    long src, name;         /* frame: pool offsets, or -1 */
} DocFrame;

#define DOC_MAX_FRAMES 32

typedef struct {
    short form;             /* index into doc->forms, or -1 */
    unsigned char type;     /* FC_ */
    unsigned char checked;  /* checkbox, radio: on at first */
    unsigned char image;    /* a submit from <input type=image>: sends name.x, name.y */
    unsigned char multiple; /* select: more than one option can be chosen */
    short size, maxlength;  /* text fields: width in characters; longest value, 0 = any */
    short rows, cols;       /* textarea */
    long name, value;       /* pool offsets of NUL-terminated strings (value: the
                               initial text, or what a checkbox, radio or button sends) */
    long opt_first;         /* select: its first option in doc->options */
    short nopts, selected;  /* select: how many, and which is chosen at first */
} DocControl;

typedef struct {
    long text, value;       /* pool offsets; value is what is sent */
    unsigned char selected; /* chosen at first */
} DocOption;

#define DOC_MAX_CONTROLS 2000

enum { VA_TOP, VA_MIDDLE, VA_BOTTOM };

/* Attributes of a table, row or cell. */
typedef struct {
    short width;            /* 0 if not given */
    unsigned char width_pct;/* width is a percentage */
    unsigned char align;    /* AL_: table placement, or cell contents */
    unsigned char valign;   /* VA_ (cells) */
    unsigned char nowrap;
    unsigned char caption;  /* a <caption>: colspan 0 means every column */
    unsigned char floated;  /* tables: align=left/right or CSS float; 'align' says which side */
    short border, padding, spacing;     /* tables */
    short colspan, rowspan;             /* cells */
    unsigned long bgcolor;  /* or COLOR_DEFAULT */
    /* CSS blocks (IT_BG_START): margin top right bottom left, then padding,
       in pixels; margins may be BOX_AUTO */
    short box[8];
    short max_width;        /* 0 if not given */
    unsigned char max_width_pct;
} DocBox;
#define BOX_AUTO (-2)
#define POS_UNSET (-32768)  /* box[0..3] of a positioned block (IT_FLOAT_START, AL_CENTER): offset not given */

/* style bits */
#define ST_BOLD      1
#define ST_ITALIC    2
#define ST_UNDERLINE 4
#define ST_FIXED     8

/* size classes (which font size to use) */
enum { SZ_NORMAL, SZ_H1, SZ_H2, SZ_H3, SZ_SMALL, SZ_COUNT };

enum { AL_LEFT, AL_CENTER, AL_RIGHT };

#define COLOR_DEFAULT 0xFFFFFFFFUL

typedef struct {
    unsigned char type;
    unsigned char style;    /* ST_ bits */
    unsigned char size;     /* SZ_ */
    unsigned char align;    /* AL_ */
    unsigned char indent;   /* nesting level */
    unsigned char space;    /* TEXT/BOX: a space comes before it;
                               BLOCK: gap in half lines; BULLET: list depth */
    short link;             /* index into the link table, or -1 */
    short image;            /* IT_IMAGE: index into doc->images;
                               table items: index into doc->boxes */
    unsigned long color;    /* 0xRRGGBB or COLOR_DEFAULT */
    long text, len;         /* text in the pool */
} DocItem;

typedef struct {
    long  src;              /* pool offset of the src attribute */
    short width, height;    /* from the HTML, 0 if not given */
    short border;           /* border= in pixels, or -1 if not given */
    short control;          /* <input type=image>: its control, else -1 */
    long  usemap;           /* usemap= (pool offset, without '#'), or -1 */
    unsigned char ismap;    /* ismap: the link gets ?x,y of the click */
    unsigned char floated;  /* 0, or AL_LEFT + 1 / AL_RIGHT + 1: align= or CSS float */
} DocImage;

/* An <area> of an image map. */
enum { AREA_RECT, AREA_CIRCLE, AREA_POLY, AREA_DEFAULT };
typedef struct {
    long  map;              /* the <map>'s name (pool offset) */
    unsigned char shape;    /* AREA_ */
    short ncoords;
    long  coords;           /* index of the first in doc->coords */
    short link;             /* index into the link table, or -1 (nohref) */
} DocArea;

#define DOC_MAX_IMAGES 1000

typedef struct {
    DocItem *items;
    long nitems, items_cap;
    char *pool;             /* item text and link targets */
    long pool_len, pool_cap;
    long *links;            /* pool offsets of NUL-terminated hrefs */
    long *link_targets;     /* target= of each (pool offset), or -1 */
    long nlinks, links_cap;
    DocImage *images;
    long nimages, images_cap;
    DocBox *boxes;
    long nboxes, boxes_cap;
    DocForm *forms;
    long nforms, forms_cap;
    DocControl *controls;
    long ncontrols, controls_cap;
    DocOption *options;
    long noptions, options_cap;
    long base;              /* pool offset of <base href>, or -1 */
    long base_target;       /* <base target>, or -1 */
    DocArea *areas;
    long nareas, areas_cap;
    short *coords;
    long ncoords, coords_cap;
    DocFrame *frames;
    long nframes, frames_cap;
    long *frame_items;      /* composed frames: frame n's items are from
                               frame_items[2n] up to frame_items[2n+1] */
    int nframe_items;
    int  refresh_secs;      /* <meta http-equiv=refresh>: seconds, or -1 */
    long refresh_url;       /* where it goes (pool offset), or -1 for this page */
    char title[128];
    unsigned long bgcolor, text_color, link_color, vlink_color;   /* or COLOR_DEFAULT */
    short bg_image;         /* the page's background picture (an image no item shows), or -1 */
} Doc;

/* Parse HTML (any encoding the text module understands). NULL if out of memory. */
/* The character set (TEXT_ values from text.h) the next pages are in, from
   the server's Content-Type. TEXT_AUTO, the default, means look for
   <meta charset> in the page, then guess UTF-8 or Windows-1252. */
void doc_set_charset(int charset);

Doc *doc_from_html(const char *src, long len);

/* The same with style sheets: 'css' is the text of the page's linked
   sheets (NULL if none); its <style> elements are added after them.
   view_width is the page width in pixels, for @media; 0 turns CSS off
   (style attributes and <style> too). */
Doc *doc_from_html_css(const char *src, long len, const char *css, long css_len, int view_width);

/* The addresses of the style sheets a page links to (<link
   rel=stylesheet>, not alternate or print ones), in order. Each is copied
   into hrefs[i]; returns how many, at most max. */
int  html_find_stylesheets(const char *src, long len, char (*hrefs)[512], int max);

/* Show plain text (text/plain pages, View Source) in the fixed font. */
Doc *doc_from_text(const char *src, long len);

void doc_free(Doc *doc);

const char *doc_text(const Doc *doc, const DocItem *it);
const char *doc_link(const Doc *doc, int link);
const char *doc_base(const Doc *doc);   /* NULL if none */
const char *doc_image_src(const Doc *doc, int image);
const char *doc_str(const Doc *doc, long offset);      /* "" for -1 */
const char *doc_link_target(const Doc *doc, int link); /* "" if none */

/* The link of image map area at x,y (pixels from the picture's top left)
   on picture 'image', or -1 if none (or it has no map). */
int  doc_map_link(const Doc *doc, int image, int x, int y);

/* How many <frame>s a frameset page has (0: not a frameset page), and
   the address of the n-th ("" if it has none). */
int  doc_frame_count(const Doc *doc);
const char *doc_frame_src(const Doc *doc, int n);

/* Make an address on a frame's page absolute: 'base' is that page's
   <base href> or NULL, 'frame' which frame it is in, 'ref' the address
   ("" for the frame's own address). */
typedef void (*DocResolveFn)(void *ctx, const char *base, int frame, const char *ref, char *out, int outlen);

/* One document showing a frameset page's frames: each frameset becomes a
   table (cols= side by side, rows= one above another) and each frame's
   page goes in a cell (docs[n] for the n-th frame; NULL leaves it empty).
   Link, picture and form addresses are made absolute, and every link and
   form gets a target: "_top" for the whole window, or "#n" for frame n
   (its own frame, unless target= or <base target> names another).
   Returns NULL when out of memory. */
Doc *doc_compose_frames(const Doc *top, Doc *const *docs, int ndocs, DocResolveFn resolve, void *ctx);

/* In a composed document: which frame item 'item' came from, or -1. */
int  doc_frame_of_item(const Doc *doc, long item);

/* Find text on the page. The page's words are searched as one stream,
   with a single space between words and at line breaks. The search starts
   at stream position 'from' (0 = the top; a match's pos + 1 to find the
   next). Returns 1 and fills m if found. */
typedef struct {
    long pos;               /* where the match starts in the stream */
    long first, last;       /* the items it covers */
} DocMatch;
int doc_find(const Doc *doc, const char *needle, int match_case, long from, DocMatch *m);

/* Stream position where the item starts (for searching from a place). */
long doc_find_pos(const Doc *doc, long item);

/* Parse "#rrggbb", "rrggbb" or a colour name. COLOR_DEFAULT if unknown. */
unsigned long html_parse_color(const char *s);

/* A refresh instruction, from <meta http-equiv=refresh content=...> or the
   Refresh header: "5", "5; url=page.html", "0;URL='x'". Returns 0 and fills
   secs and url (empty: this page again), or -1 if it can't be read. */
int html_parse_refresh(const char *content, int *secs, char *url, int urllen);

#endif
