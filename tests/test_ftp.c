/* Host tests for FTP replies and listings, and download names and mail
   commands. Run with: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ftp.h"
#include "handoff.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { \
    failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(got, want) do { checks++; if (strcmp((got), (want)) != 0) { \
    failures++; printf("FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } } while (0)

static void test_replies(void)
{
    int code = 0;
    char text[64];
    const char *one = "220 Welcome\r\n", *multi = "230-Hello\r\n230-there\r\n230 Logged in\r\nNEXT";
    CHECK(ftp_reply_end(one, (long)strlen(one), &code, text, sizeof(text)) == (long)strlen(one) && code == 220);
    CHECK_STR(text, "Welcome");
    CHECK(ftp_reply_end("220 Wel", 7, &code, NULL, 0) == 0);
    CHECK(ftp_reply_end(multi, (long)strlen(multi), &code, text, sizeof(text)) == (long)strlen(multi) - 4 && code == 230);
    CHECK_STR(text, "Logged in");
    CHECK(ftp_reply_end("230-Hello\r\n230-x\r\n", 18, &code, NULL, 0) == 0);
    /* a line inside a multi-line reply that starts with digits isn't the end */
    CHECK(ftp_reply_end("211-Status\r\n 123 x\r\n211 End\r\n", 29, &code, NULL, 0) == 29 && code == 211);
}

static void test_pasv(void)
{
    unsigned char ip[4];
    int port = 0;
    CHECK(ftp_parse_pasv("227 Entering Passive Mode (192,168,1,2,19,137).", ip, &port) == 0);
    CHECK(ip[0] == 192 && ip[3] == 2 && port == 19 * 256 + 137);
    CHECK(ftp_parse_pasv("227 =10,0,0,1,4,1", ip, &port) == 0 && port == 1025 && ip[0] == 10);
    CHECK(ftp_parse_pasv("227 nothing here", ip, &port) != 0);
    CHECK(ftp_parse_pasv("227 (1,2,3,4,300,1)", ip, &port) != 0);
}

static void test_listing(void)
{
    const char *list =
        "total 12\r\n"
        "drwxr-xr-x   2 ftp  ftp      4096 Jan  5 12:00 docs\r\n"
        "-rw-r--r--   1 ftp  ftp     52345 Mar 14  2024 Walkabout 0.7.lha\r\n"
        "lrwxrwxrwx   1 ftp  ftp        10 Jan  5 12:00 latest -> docs/x\r\n"
        "-rw-r--r--   1 ftp  ftp        99 Jan  5 12:00 <b>.txt\r\n"
        "01-31-24  03:15PM       <DIR>          pub\r\n"
        "01-31-24  03:15PM              2048000 big.zip\r\n"
        "weird line\r\n";
    long n = 0;
    char *h = ftp_listing_html(list, (long)strlen(list), "ftp.example.org", "/pub/", &n);
    CHECK(h != NULL);
    if (!h)
        return;
    CHECK(n == (long)strlen(h));
    CHECK(strstr(h, "<title>Directory /pub/</title>") != NULL);
    CHECK(strstr(h, "<a href=\"../\">") != NULL);
    CHECK(strstr(h, "<a href=\"docs/\">docs/</a>") != NULL);
    CHECK(strstr(h, "<a href=\"Walkabout%200.7.lha\">Walkabout 0.7.lha</a>") != NULL);
    CHECK(strstr(h, "51 KB") != NULL);
    CHECK(strstr(h, "Mar 14  2024") != NULL);
    CHECK(strstr(h, "<a href=\"latest\">latest</a>") != NULL);
    CHECK(strstr(h, "&lt;b&gt;.txt") != NULL && strstr(h, "%3Cb%3E.txt") != NULL);
    CHECK(strstr(h, "<a href=\"pub/\">pub/</a>") != NULL);
    CHECK(strstr(h, "<a href=\"big.zip\">") != NULL && strstr(h, "1.9 MB") != NULL);
    CHECK(strstr(h, "<pre>weird line\n</pre>") != NULL);
    CHECK(strstr(h, "total 12") == NULL);
    free(h);
    h = ftp_listing_html("", 0, "h", "/", &n);
    CHECK(h && strstr(h, "empty") && !strstr(h, "higher level"));
    free(h);
}

static void test_types(void)
{
    char out[64];
    CHECK_STR(ftp_guess_type("/pub/Walkabout.readme"), "text/plain");
    CHECK_STR(ftp_guess_type("/x/PIC.JPG"), "image/jpeg");
    CHECK_STR(ftp_guess_type("/x/arc.lha"), "application/octet-stream");
    ftp_unescape("/a%20b/c%41?x=1", out, sizeof(out));
    CHECK_STR(out, "/a b/cA");
    ftp_unescape("/x%0d%0aDELE y", out, sizeof(out));
    CHECK_STR(out, "/xDELE y");
}

static void test_names(void)
{
    char out[128], big[400];
    suggest_filename("http://h/dir/file.lha", NULL, out, sizeof(out));
    CHECK_STR(out, "file.lha");
    suggest_filename("http://h/dir/my%20file.zip?x=1#y", NULL, out, sizeof(out));
    CHECK_STR(out, "my file.zip");
    suggest_filename("http://h/", NULL, out, sizeof(out));
    CHECK_STR(out, "index.html");
    suggest_filename("http://h", NULL, out, sizeof(out));
    CHECK_STR(out, "index.html");
    suggest_filename("http://h/get.php?id=3", "attachment; filename=\"Game: Part 1.adf\"", out, sizeof(out));
    CHECK_STR(out, "Game_ Part 1.adf");
    suggest_filename("http://h/x", "attachment; filename=../../s/startup-sequence", out, sizeof(out));
    CHECK_STR(out, "startup-sequence");
    suggest_filename("http://h/x", "inline; filename=.hidden", out, sizeof(out));
    CHECK_STR(out, "hidden");
    memset(big, 'a', 300);
    strcpy(big + 300, ".lha");
    {
        char url[420];
        snprintf(url, sizeof(url), "http://h/%s", big);
        suggest_filename(url, NULL, out, sizeof(out));
        CHECK(strlen(out) == 100 && strcmp(out + 96, ".lha") == 0);
    }
    CHECK(disposition_is_attachment(" Attachment; filename=x"));
    CHECK(!disposition_is_attachment("inline"));
    CHECK(!disposition_is_attachment(NULL));
}

static void test_mail(void)
{
    char a[128], cmd[256];
    CHECK(mailto_address("mailto:someone@example.com?subject=Hi", a, sizeof(a)) == 0);
    CHECK_STR(a, "someone@example.com");
    CHECK(mailto_address("MAILTO:a%40b.org", a, sizeof(a)) == 0);
    CHECK_STR(a, "a@b.org");
    CHECK(mailto_address("mailto:x@y.z;delete", a, sizeof(a)) != 0);
    CHECK(mailto_address("mailto:\"x\"@y", a, sizeof(a)) != 0);
    CHECK(mailto_address("mailto:", a, sizeof(a)) != 0);
    CHECK(mailto_address("mailto:nobody", a, sizeof(a)) != 0);
    CHECK(mail_command("YAM:YAM MAILTO %s", "mailto:a@b.c", "a@b.c", cmd, sizeof(cmd)) == 0);
    CHECK_STR(cmd, "YAM:YAM MAILTO a@b.c");
    CHECK(mail_command("SimpleMail", "mailto:a@b.c", "a@b.c", cmd, sizeof(cmd)) == 0);
    CHECK_STR(cmd, "SimpleMail a@b.c");
    CHECK(mail_command("Mail %u", "mailto:a@b.c?subject=Hi there\"; x", "a@b.c", cmd, sizeof(cmd)) == 0);
    CHECK_STR(cmd, "Mail \"mailto:a@b.c?subject=Hi%20there%22%3B%20x\"");
    CHECK(mail_command("%s", "u", "a@b.c", cmd, 4) != 0);
    mail_command_for("Work:Internet/YAM/YAM", cmd, sizeof(cmd));
    CHECK_STR(cmd, "Work:Internet/YAM/YAM MAILTO %s");
    mail_command_for("SimpleMail:SimpleMail", cmd, sizeof(cmd));
    CHECK_STR(cmd, "SimpleMail:SimpleMail MAILTO %s");
    mail_command_for("Work:My Apps/Mailer", cmd, sizeof(cmd));
    CHECK_STR(cmd, "\"Work:My Apps/Mailer\" %s");
    mail_command_plain("\"RAM Disk:YAM\" MAILTO %s", cmd, sizeof(cmd));
    CHECK_STR(cmd, "\"RAM Disk:YAM\"");
    mail_command_plain("Mailer %u -new", cmd, sizeof(cmd));
    CHECK_STR(cmd, "Mailer  -new");
    mail_command_plain("Mailer", cmd, sizeof(cmd));
    CHECK_STR(cmd, "Mailer");
    mail_command_for("C:YAMtool", cmd, sizeof(cmd));
    CHECK_STR(cmd, "C:YAMtool %s");
}

int main(void)
{
    test_replies();
    test_pasv();
    test_listing();
    test_types();
    test_names();
    test_mail();
    printf("ftp/handoff: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
