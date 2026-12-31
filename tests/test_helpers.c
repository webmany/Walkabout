/* Host tests for helpers. Run with: make test */
#include <stdio.h>
#include <string.h>
#include "helpers.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)

int main(void)
{
    Helper h[HELPERS_MAX], one;
    char buf[400];
    int n = helpers_defaults(h);

    CHECK(n == 5);
    /* by extension, any case */
    CHECK(helper_match(h, n, "application/octet-stream", "Tune.MOD") == 0);
    CHECK(helper_match(h, n, "application/octet-stream", "song.med") == 0);
    CHECK(helper_match(h, n, "application/octet-stream", "Bell.8SVX") == 1);
    CHECK(helper_match(h, n, "application/octet-stream", "game.lha") == 3);
    CHECK(helper_match(h, n, "text/plain", "Walkabout.guide") == 2);
    /* by type, exact before wildcard; parameters ignored */
    CHECK(helper_match(h, n, "Application/PDF; name=x", "download") == 4);
    CHECK(helper_match(h, n, "audio/x-wav", "sound") == 1);
    CHECK(helper_match(h, n, "audio/x-mod", "tune") == 0);
    CHECK(helper_match(h, n, "text/html", "index.html") == -1);
    CHECK(helper_match(h, n, "", "noext") == -1);
    CHECK(helper_match(h, n, NULL, NULL) == -1);
    /* a dot in a directory isn't an extension */
    CHECK(helper_match(h, n, "", "dir.lha/file") == -1);

    CHECK(helper_parse(" image/x-ilbm ; IFF, .ilbm ; open ; SYS:Utilities/MultiView %s ", &one) == 0);
    CHECK_STR(one.type, "image/x-ilbm");
    CHECK_STR(one.exts, "iff   ilbm");
    CHECK(one.action == HELP_OPEN);
    CHECK_STR(one.program, "SYS:Utilities/MultiView %s");
    helper_format(&one, buf, sizeof(buf));
    CHECK_STR(buf, "image/x-ilbm;iff   ilbm;open;SYS:Utilities/MultiView %s");
    CHECK(helper_match(&one, 1, "", "pic.ilbm") == 0);
    CHECK(helper_parse("a/b;x;save;C:Run a;b", &one) == 0);
    CHECK_STR(one.program, "C:Run a;b");
    CHECK(helper_parse("a/b;x;open;", &one) != 0);       /* open needs a program */
    CHECK(helper_parse("a/b;x;launch;p", &one) != 0);
    CHECK(helper_parse(";;save;", &one) != 0);
    CHECK(helper_parse("a/b;x", &one) != 0);

    CHECK(helper_command("SYS:Utilities/MultiView %s", "T:My Tune.mod", buf, sizeof(buf)) == 0);
    CHECK_STR(buf, "SYS:Utilities/MultiView \"T:My Tune.mod\"");
    CHECK(helper_command("Work:Play16 %s PUBSCREEN", "T:a.wav", buf, sizeof(buf)) == 0);
    CHECK_STR(buf, "Work:Play16 \"T:a.wav\" PUBSCREEN");
    CHECK(helper_command("LhA x", "RAM:a.lha", buf, sizeof(buf)) == 0);
    CHECK_STR(buf, "LhA x \"RAM:a.lha\"");
    CHECK(helper_command("x", "a\"b", buf, sizeof(buf)) != 0);
    CHECK(helper_command("MultiView %s", "T:a", buf, 8) != 0);

    printf("helpers: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
