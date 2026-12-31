/* Host tests for form state and encoding. Run with: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "html.h"
#include "forms.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)

static void type(FormState *fs, const Doc *d, const char *s)
{
    while (*s)
        forms_key(fs, d, (unsigned char)*s++);
}

int main(void)
{
    const char *h =
        "<form action=\"search.php?old=1#top\">"
        "<input name=q value=\"hi\" maxlength=8>"
        "<input type=hidden name=lang value=en>"
        "<input type=checkbox name=c value=yes>"
        "<input type=radio name=r value=a checked><input type=radio name=r value=b checked>"
        "<select name=s><option value=x>X<option>Caf\xe9</select>"
        "<textarea name=t>a</textarea>"
        "<input type=submit name=go value=\"Go now\"><input type=image name=img>"
        "<input type=reset><input name=\"\" value=noname>"
        "</form><form method=post action=/post><input name=p value=1></form>";
    Doc *d = doc_from_html(h, (long)strlen(h));
    FormState fs;
    char *e, url[256];

    CHECK(d != NULL);
    if (!d)
        return 1;
    CHECK(forms_init(&fs, d) == 0 && fs.n == (int)d->ncontrols);
    CHECK(fs.f[3].checked == 0 && fs.f[4].checked == 1);    /* the last checked radio wins */

    e = forms_encode(&fs, d, 0, -1, 1);
    CHECK_STR(e, "q=hi&lang=en&r=b&s=x&t=a");
    free(e);

    /* typing: cursor moves, maxlength, backspace and delete */
    fs.focus = 0;
    type(&fs, d, " there!!!");
    CHECK_STR(fs.f[0].value, "hi there");              /* stopped at 8 */
    CHECK(forms_key(&fs, d, FK_HOME) == FORMS_CHANGED && fs.f[0].cursor == 0);
    forms_key(&fs, d, FK_DELETE);
    forms_key(&fs, d, FK_RIGHT);
    forms_key(&fs, d, FK_BACKSPACE);
    CHECK_STR(fs.f[0].value, " there");
    forms_key(&fs, d, FK_END);
    type(&fs, d, "&=");
    CHECK_STR(fs.f[0].value, " there&=");
    CHECK(forms_key(&fs, d, FK_RETURN) == FORMS_SUBMIT);
    CHECK(forms_key(&fs, d, 7) == FORMS_NOTHING);

    /* textarea takes Return as a new line */
    fs.focus = 6;
    CHECK(forms_key(&fs, d, FK_RETURN) == FORMS_CHANGED);
    type(&fs, d, "b");
    CHECK_STR(fs.f[6].value, "a\nb");

    /* clicks */
    forms_click(&fs, d, 2);
    forms_click(&fs, d, 3);
    CHECK(fs.f[2].checked && fs.f[3].checked && !fs.f[4].checked);
    fs.f[5].selected = 1;

    e = forms_encode(&fs, d, 0, 7, 1);
    CHECK_STR(e, "q=+there%26%3D&lang=en&c=yes&r=a&s=Caf%C3%A9&t=a%0D%0Ab&go=Go+now");
    free(e);
    e = forms_encode(&fs, d, 0, 8, 0);
    CHECK_STR(e, "q=+there%26%3D&lang=en&c=yes&r=a&s=Caf%E9&t=a%0D%0Ab&img.x=0&img.y=0");

    CHECK(forms_target(d, 0, "http://h/search.php?old=1#top", e, url, sizeof(url)) == 0);
    CHECK(strncmp(url, "http://h/search.php?q=+there", 28) == 0);
    free(e);

    /* reset puts back the page's values */
    forms_reset(&fs, d, 0);
    CHECK_STR(fs.f[0].value, "hi");
    CHECK(!fs.f[2].checked && fs.f[4].checked && fs.f[5].selected == 0);

    /* the second form posts */
    e = forms_encode(&fs, d, 1, -1, 1);
    CHECK_STR(e, "p=1");
    CHECK(forms_target(d, 1, "http://h/post#x", e, url, sizeof(url)) == 1);
    CHECK_STR(url, "http://h/post");
    free(e);

    forms_free(&fs);
    doc_free(d);
    printf("forms: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
