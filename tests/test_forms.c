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

    {
        /* wrapping: at a space where possible, else hard; and at newlines */
        int st[16], n;
        n = forms_wrap("aaa bbb cccccccccc\ndd", 21, 5, st, 16);
        CHECK(n == 5 && st[0] == 0 && st[1] == 4 && st[2] == 8 && st[3] == 13 && st[4] == 19);
        CHECK(forms_wrap_row(st, n, 5) == 1 && forms_wrap_row(st, n, 20) == 4);
        CHECK(forms_wrap("", 0, 5, st, 16) == 1);
        CHECK(forms_wrap("abcde", 5, 5, st, 16) == 1);
    }
    {
        /* up and down in a text area keep the column */
        const char *h2 = "<form><textarea name=t cols=5>hello world\nab</textarea>"
                         "<select name=m multiple><option selected>A<option>B<option selected value=c>C</select>"
                         "<input type=image name=pic src=go.gif alt=Go></form>";
        Doc *d2 = doc_from_html(h2, (long)strlen(h2));
        FormState f2;
        CHECK(d2 && forms_init(&f2, d2) == 0);
        if (d2) {
            f2.focus = 0;
            f2.f[0].cursor = 1;                      /* "h|ello " */
            CHECK(forms_key(&f2, d2, FK_DOWN) == FORMS_CHANGED && f2.f[0].cursor == 7);   /* "w|orld" */
            forms_key(&f2, d2, FK_DOWN);
            CHECK(f2.f[0].cursor == 13);             /* "a|b" */
            forms_key(&f2, d2, FK_UP);
            forms_key(&f2, d2, FK_UP);
            CHECK(f2.f[0].cursor == 1);
            CHECK(forms_key(&f2, d2, FK_UP) == FORMS_CHANGED && f2.f[0].cursor == 1);

            /* multiple select */
            {
                int first;
                CHECK(d2->controls[1].multiple && forms_options_on(&f2, d2, 1, &first) == 2 && first == 0);
                forms_toggle_option(&f2, d2, 1, 0);
                forms_toggle_option(&f2, d2, 1, 1);
                CHECK(forms_options_on(&f2, d2, 1, &first) == 2 && first == 1);
            }
            /* the image button is a picture, sends where it was clicked */
            CHECK(d2->nimages == 1 && d2->images[0].control == 2 && d2->controls[2].image);
            f2.f[2].click_x = 12;
            f2.f[2].click_y = 3;
            e = forms_encode(&f2, d2, 0, 2, 1);
            CHECK_STR(e, "t=hello+world%0D%0Aab&m=B&m=c&pic.x=12&pic.y=3");
            free(e);
            forms_reset(&f2, d2, 0);
            e = forms_encode(&f2, d2, 0, -1, 1);
            CHECK_STR(e, "t=hello+world%0D%0Aab&m=A&m=c");
            free(e);
            forms_free(&f2);
        }
        doc_free(d2);
    }
    {
        /* file uploads: multipart/form-data */
        const char *h3 = "<form method=post enctype=multipart/form-data action=/up>"
                         "<input name=who value=\"Caf\xe9\"><input type=file name=doc>"
                         "<input type=submit name=go value=Send></form>";
        Doc *d3 = doc_from_html(h3, (long)strlen(h3));
        FormState f3;
        FILE *fp = fopen("build/upload_test.txt", "wb");
        long len = 0;
        char ferr[200];
        CHECK(fp != NULL);
        if (fp) {
            fwrite("line1\nbin\0end", 1, 13, fp);
            fclose(fp);
        }
        CHECK(d3 && forms_init(&f3, d3) == 0);
        if (d3) {
            char *m;
            CHECK(d3->forms[0].multipart && d3->forms[0].post && d3->controls[1].type == FC_FILE);
            /* without a file: an empty part with no name */
            m = forms_encode_multipart(&f3, d3, 0, 2, 1, &len, ferr, sizeof(ferr));
            CHECK(m && strstr(m, "name=\"doc\"; filename=\"\"") != NULL);
            free(m);
            CHECK(forms_set_file(&f3, 1, "build/upload_test.txt") == 0);
            m = forms_encode_multipart(&f3, d3, 0, 2, 1, &len, ferr, sizeof(ferr));
            CHECK(m != NULL);
            if (m) {
                const char *b = "------WalkaboutFormBoundary7MA4YWxkTrZu0gW";
                char want[600];
                int wl = snprintf(want, sizeof(want),
                    "%s\r\nContent-Disposition: form-data; name=\"who\"\r\n\r\nCaf\xc3\xa9\r\n"
                    "%s\r\nContent-Disposition: form-data; name=\"doc\"; filename=\"upload_test.txt\"\r\n"
                    "Content-Type: text/plain\r\n\r\nline1\nbin", b, b);
                CHECK(len > wl && memcmp(m, want, (size_t)wl) == 0);
                CHECK(memcmp(m + wl, "\0end\r\n", 6) == 0);
                snprintf(want, sizeof(want), "%s\r\nContent-Disposition: form-data; name=\"go\"\r\n\r\nSend\r\n%s--\r\n",
                         b, b);
                CHECK(memcmp(m + wl + 6, want, strlen(want)) == 0 && len == wl + 6 + (long)strlen(want));
            }
            free(m);
            CHECK(strstr(forms_multipart_type(), "multipart/form-data; boundary=----Walkabout") != NULL);
            /* the ordinary encoding sends only the file's name */
            m = forms_encode(&f3, d3, 0, 2, 1);
            CHECK_STR(m, "who=Caf%C3%A9&doc=upload_test.txt&go=Send");
            free(m);
            /* a file that has gone */
            forms_set_file(&f3, 1, "build/no_such_file.txt");
            CHECK(forms_encode_multipart(&f3, d3, 0, 2, 1, &len, ferr, sizeof(ferr)) == NULL &&
                  strstr(ferr, "couldn't be read"));
            forms_free(&f3);
        }
        doc_free(d3);
        remove("build/upload_test.txt");
    }
    printf("forms: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
