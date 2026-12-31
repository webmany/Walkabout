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
    IT_TABLE_END
};

enum { VA_TOP, VA_MIDDLE, VA_BOTTOM };

/* Attributes of a table, row or cell. */
typedef struct {
    short width;            /* 0 if not given */
    unsigned char width_pct;/* width is a percentage */
    unsigned char align;    /* AL_: table placement, or cell contents */
    unsigned char valign;   /* VA_ (cells) */
    unsigned char nowrap;
    unsigned char caption;  /* a <caption>: colspan 0 means every column */
    short border, padding, spacing;     /* tables */
    short colspan, rowspan;             /* cells */
    unsigned long bgcolor;  /* or COLOR_DEFAULT */
} DocBox;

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
} DocImage;

#define DOC_MAX_IMAGES 1000

typedef struct {
    DocItem *items;
    long nitems, items_cap;
    char *pool;             /* item text and link targets */
    long pool_len, pool_cap;
    long *links;            /* pool offsets of NUL-terminated hrefs */
    long nlinks, links_cap;
    DocImage *images;
    long nimages, images_cap;
    DocBox *boxes;
    long nboxes, boxes_cap;
    long base;              /* pool offset of <base href>, or -1 */
    char title[128];
    unsigned long bgcolor, text_color, link_color, vlink_color;   /* or COLOR_DEFAULT */
} Doc;

/* Parse HTML (any encoding the text module understands). NULL if out of memory. */
Doc *doc_from_html(const char *src, long len);

/* Show plain text (text/plain pages, View Source) in the fixed font. */
Doc *doc_from_text(const char *src, long len);

void doc_free(Doc *doc);

const char *doc_text(const Doc *doc, const DocItem *it);
const char *doc_link(const Doc *doc, int link);
const char *doc_base(const Doc *doc);   /* NULL if none */
const char *doc_image_src(const Doc *doc, int image);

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

#endif
