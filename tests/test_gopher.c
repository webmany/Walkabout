/* Host tests for gopher requests, text items and menus. Run with: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gopher.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)
#define HAS(page, s) do { checks++; if (!strstr((page), (s))) { \
    failures++; printf("FAIL %s:%d: page lacks \"%s\"\n", __FILE__, __LINE__, (s)); } } while (0)
#define LACKS(page, s) do { checks++; if (strstr((page), (s))) { \
    failures++; printf("FAIL %s:%d: page has \"%s\"\n", __FILE__, __LINE__, (s)); } } while (0)

static void test_request(void)
{
    char sel[64];
    CHECK(gopher_request("/", sel, sizeof(sel)) == '1');
    CHECK_STR(sel, "");
    CHECK(gopher_request("", sel, sizeof(sel)) == '1');
    CHECK(gopher_request("/1/docs", sel, sizeof(sel)) == '1');
    CHECK_STR(sel, "/docs");
    CHECK(gopher_request("/0/About%20this%20server.txt", sel, sizeof(sel)) == '0');
    CHECK_STR(sel, "/About this server.txt");
    CHECK(gopher_request("/9", sel, sizeof(sel)) == '9');
    CHECK_STR(sel, "");
    /* a search: the words follow a TAB */
    CHECK(gopher_request("/7/find?search=amiga+games", sel, sizeof(sel)) == '7');
    CHECK_STR(sel, "/find\tamiga games");
    CHECK(gopher_request("/7/find?boing%21", sel, sizeof(sel)) == '7');
    CHECK_STR(sel, "/find\tboing!");
    CHECK(gopher_request("/7/find%09typed", sel, sizeof(sel)) == '7');
    CHECK_STR(sel, "/find\ttyped");
    /* ? only means a search for type 7 */
    CHECK(gopher_request("/0/a?b", sel, sizeof(sel)) == '0');
    CHECK_STR(sel, "/a");
    /* no CR/LF smuggled into the request; bad escapes stay as they are */
    CHECK(gopher_request("/0/a%0D%0Ab%zz", sel, sizeof(sel)) == '0');
    CHECK_STR(sel, "/ab%zz");
    CHECK(gopher_request("/0/0123456789", sel, 6) == 0);
}

static void test_types(void)
{
    CHECK_STR(gopher_type('1', ""), "text/html");
    CHECK_STR(gopher_type('7', "x"), "text/html");
    CHECK_STR(gopher_type('0', "x"), "text/plain");
    CHECK_STR(gopher_type('g', "x"), "image/gif");
    CHECK_STR(gopher_type('I', "/pics/swirl.png"), "image/png");
    CHECK_STR(gopher_type('I', "/pics/swirl"), "image/jpeg");
    CHECK_STR(gopher_type('9', "/files/game.lha"), "application/octet-stream");
}

static void test_text(void)
{
    char t1[] = "Hello\r\n..dots\r\nend\r\n.\r\nafter\r\n";
    char t2[] = "no end marker\n";
    char t3[] = ".\n";
    long n = gopher_text_end(t1, (long)strlen(t1));
    CHECK(n == (long)strlen("Hello\r\n.dots\r\nend\r\n"));
    CHECK_STR(t1, "Hello\r\n.dots\r\nend\r\n");
    CHECK(gopher_text_end(t2, (long)strlen(t2)) == (long)strlen(t2));
    CHECK(gopher_text_end(t3, 2) == 0);
}

static void test_menu(void)
{
    const char *menu =
        "iWelcome to the <test> server\tfake\t(NULL)\t0\r\n"
        "i\tfake\t(NULL)\t0\r\n"
        "1Documents\t/docs\texample.org\t70\r\n"
        "0About this server\t/About this server.txt\texample.org\t70\r\n"
        "7Search the files\t/find\tsearch.example.org\t7070\r\n"
        "9A game\t/files/game.lha\texample.org\t70\r\n"
        "IA picture\t/pics/swirl.jpg\texample.org\t70\r\n"
        "hThe web\tURL:http://example.com/a?b=1&c=2\texample.org\t70\r\n"
        "3Something went wrong\terror\terror.host\t1\r\n"
        "8Old BBS\t\tbbs.example.org\t23\r\n"
        "no tabs at all\r\n"
        ".\r\n"
        "1After the end\t/x\texample.org\t70\r\n";
    long n = 0;
    char *page = gopher_menu_html(menu, (long)strlen(menu), "example.org", 70, "/", &n);
    CHECK(page != NULL);
    if (!page)
        return;
    CHECK(n == (long)strlen(page));
    HAS(page, "<title>Gopher: example.org /</title>");
    HAS(page, "      Welcome to the &lt;test&gt; server\n");
    HAS(page, "[DIR] <a href=\"gopher://example.org/1/docs\">Documents</a>");
    HAS(page, "[TXT] <a href=\"gopher://example.org/0/About%20this%20server.txt\">About this server</a>");
    HAS(page, "[ ? ] <a href=\"gopher://search.example.org:7070/7/find\">Search the files</a>");
    HAS(page, "[BIN] <a href=\"gopher://example.org/9/files/game.lha\">A game</a>");
    HAS(page, "[IMG] <a href=\"gopher://example.org/I/pics/swirl.jpg\">A picture</a>");
    HAS(page, "[WWW] <a href=\"http://example.com/a?b=1&amp;c=2\">The web</a>");
    HAS(page, "[ERR] Something went wrong\n");
    HAS(page, "[TEL] Old BBS (telnet bbs.example.org)\n");
    HAS(page, "      no tabs at all\n");
    HAS(page, "are searches");
    LACKS(page, "After the end");
    free(page);

    page = gopher_menu_html(".\r\n", 3, "h", 7070, "/sub\twords", &n);
    CHECK(page != NULL);
    if (page) {
        HAS(page, "<title>Gopher: h:7070 /sub</title>");
        HAS(page, "This menu is empty.");
        LACKS(page, "are searches");
        free(page);
    }
    page = gopher_search_html("gopher://h/7/find?old", &n);
    CHECK(page != NULL);
    if (page) {
        HAS(page, "<form action=\"gopher://h/7/find\" method=\"get\">");
        HAS(page, "name=\"search\"");
        free(page);
    }
}

int main(void)
{
    test_request();
    test_types();
    test_text();
    test_menu();
    printf("gopher: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
