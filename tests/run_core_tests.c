#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn_activity.h"
#include "lyn_val.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_db.h"
#include "lyn_http.h"
#include "lyn_auth.h"
#include "lyn_html.h"
#include "lyn_batteries.h"
#include "lyn_cron.h"
#include "lyn_ops.h"
#include "lyn_sandbox.h"
#include <arpa/inet.h>
#include <assert.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int g_pass = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); exit(1); } \
    g_pass++; \
} while (0)

/* Which of these files a process reads that is confined to dir, as the compiler cxx or (NULL) as a demo that runs; one bit each, -1: it wasn't confined */
static int reads_when_confined(const char *dir, const char *cxx, const char *const *files, int n) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        char why[200] = "";
        int got = 0;
        if (!(cxx ? lyn_sandbox_compiler(dir, cxx, why, sizeof(why)) : lyn_sandbox(dir, why, sizeof(why)))) _exit(*why ? 255 : 254);
        for (int i = 0; i < n; i++) if (access(files[i], F_OK) == 0) { FILE *f = fopen(files[i], "r"); if (f && fgetc(f) == 'x') got |= 1 << i; if (f) fclose(f); }
        _exit(got);
    }
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st)) return -2;
    return WEXITSTATUS(st) == 255 ? -1 : WEXITSTATUS(st);
}

static void note_table(const char *table, bool is_write, void *ud) { if (is_write) lyn_arr_push(ud, lyn_str(table)); }

static bool masks(const LynEnv *env, const char *text, const char *want) {
    char *got = lyn_mask_message(env, text);
    bool same = strcmp(got, want) == 0;
    if (!same) fprintf(stderr, "  \"%s\"\n  is \"%s\"\n", text, got);
    free(got);
    return same;
}

/* Sends a mail through a relay that is a process of its own, and says to whom the relay was told to send it ("" = nothing arrived) */
static char *handed_to(const char *to) {
    int said[2], one = 1, at = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in here = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof(here);
    setsockopt(at, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (at < 0 || bind(at, (struct sockaddr *)&here, len) != 0 || listen(at, 1) != 0 || getsockname(at, (struct sockaddr *)&here, &len) != 0 || pipe(said) != 0) return lyn_strdup("no relay");
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        close(said[0]);
        alarm(20);
        int c = accept(at, NULL, NULL);
        FILE *in = fdopen(c, "r");
        char line[2000];
        bool data = false;
        (void)!write(c, "220 a\r\n", 7);
        while (fgets(line, sizeof(line), in)) {
            if (data) { data = strcmp(line, ".\r\n") != 0; if (data) continue; }
            if (strncmp(line, "RCPT TO:", 8) == 0) (void)!write(said[1], line + 8, strcspn(line + 8, "\r\n"));
            if (strncmp(line, "DATA", 4) == 0) { data = true; (void)!write(c, "354 b\r\n", 7); } else (void)!write(c, "250 c\r\n", 7);
        }
        _exit(0);
    }
    close(at);
    close(said[1]);
    LynMailer m;
    lyn_mailer_init_smtp(&m, "127.0.0.1", ntohs(here.sin_port));
    bool sent = lyn_mailer_send(&m, "shop@shop.test", to, "Tea", "It is ready", false);
    lyn_mailer_free(&m);
    if (!sent) kill(pid, SIGKILL); /* it may still wait for somebody */
    char got[600] = "";
    ssize_t n = read(said[0], got, sizeof(got) - 1);
    got[n > 0 ? n : 0] = '\0';
    close(said[0]);
    waitpid(pid, NULL, 0);
    return lyn_strdup(got);
}

/* What an upload is called whose browser says this name */
static char *upload_name(const char *said) {
    char body[600], err[200] = "";
    snprintf(body, sizeof(body), "--x\r\nContent-Disposition: form-data; name=\"f\"; filename=\"%s\"\r\n\r\ntea\r\n--x--\r\n", said);
    LynVal *v = lyn_parse_multipart("multipart/form-data; boundary=x", body, strlen(body), err, sizeof(err));
    char *name = lyn_strdup(lyn_obj_get_str(lyn_arr_get(lyn_obj_get(v, "files"), 0), "filename", err));
    lyn_free(v);
    return name;
}

static bool url_is(const char *url, const char *want) {
    char *got = lyn_mask_url(url);
    bool same = strcmp(got, want) == 0;
    if (!same) fprintf(stderr, "  \"%s\"\n  is \"%s\"\n", url, got);
    free(got);
    return same;
}

/* The first minute that matches, looked for one by one */
static int64_t next_by_minute(const char *expr, int64_t now, int days) {
    for (int64_t m = (now / 60 + 1) * 60; m < now + days * (int64_t)86400; m += 60) {
        time_t tt = (time_t)m;
        struct tm t;
        localtime_r(&tt, &t);
        if (lyn_cron_matches(expr, &t)) return m;
    }
    return 0;
}

/* An answer of Studio's Activity actions; free it */
static LynVal *activity(LynApp *app, const char *action, const char *id, int *status) {
    LynReqCtx rc;
    LynHttpResponse resp;
    LynVal *req = lyn_obj(), *q = lyn_obj();
    memset(&rc, 0, sizeof(rc));
    lyn_obj_set_str(q, "id", id);
    lyn_obj_set(req, "query", q);
    rc.app = app;
    rc.req = req;
    lyn_http_resp_init(&resp);
    lyn_studio_activity(app, &rc, action, &resp);
    LynVal *v = lyn_json_parse(resp.body, NULL, 0);
    *status = resp.status;
    lyn_http_resp_free(&resp);
    lyn_free(req);
    return v;
}

/* What a visitor, an app or another program says is taken for what it is: no other address, no longer time, no change that wasn't made */
static void taken_as_said(const char *key) {
    char dir[] = "/tmp/lyn-core-XXXXXX", why[200] = "";
    CHECK(mkdtemp(dir) != NULL, "a folder");
    LynDisk d;
    lyn_disk_init(&d, dir, key);
    /* A signed address is for one path and one time, however long the path is */
    char long_path[1500], sig[65] = "";
    memset(long_path, 'a', sizeof(long_path));
    for (size_t i = 100; i < sizeof(long_path); i += 100) long_path[i] = '/';
    long_path[sizeof(long_path) - 1] = '\0';
    char *url = lyn_disk_signed_url(&d, long_path, 60);
    long long until = atoll(strstr(url, "&exp=") + 5);
    snprintf(sig, sizeof(sig), "%s", strstr(url, "&sig=") + 5);
    free(url);
    CHECK(lyn_disk_verify_signed_url(&d, long_path, until, sig) && !lyn_disk_verify_signed_url(&d, long_path, until + 1000000, sig), "The time of a long address is signed");
    long_path[sizeof(long_path) - 2] = 'b';
    CHECK(!lyn_disk_verify_signed_url(&d, long_path, until, sig), "and so is the end of its path");
    char *deep = malloc(PATH_MAX + 200), abs[PATH_MAX];
    memset(deep, 'a', PATH_MAX + 199);
    for (int i = 100; i < PATH_MAX + 199; i += 100) deep[i] = '/';
    deep[PATH_MAX + 199] = '\0';
    CHECK(!lyn_disk_resolve_safe(&d, deep, abs, sizeof(abs)), "A path that is too long is none, not the beginning of it");
    free(deep);
    lyn_disk_free(&d);
    rmdir(dir);

    static const char *const TO[][2] = {{"me@x.test", "<me@x.test>"}, {"Me <me@x.test>", "<me@x.test>"}, {"\"Jo <other@y.test>\" <me@x.test>", "<me@x.test>"}, {"\"Jo \\\" <other@y.test>\" <me@x.test> ", "<me@x.test>"},
        {"Jo <other@y.test> <me@x.test>", ""}, {"<me@x.test>, other@y.test", ""}, {"me@x.test, other@y.test", ""}, {"\"Jo <other@y.test>\"", ""}, {"Jo <me@x.test", ""}, {"Jo <>", ""}, {"nobody", ""}};
    for (size_t i = 0; i < sizeof(TO) / sizeof(*TO); i++) {
        char *got = handed_to(TO[i][0]);
        if (strcmp(got, TO[i][1]) != 0) fprintf(stderr, "  %s went to \"%s\"\n", TO[i][0], got);
        CHECK(strcmp(got, TO[i][1]) == 0, "A mail goes to the address, not to what a name says");
        free(got);
    }
    char *mail = lyn_smtp_format_message("a@x.test", "b@x.test", "Tea", "one\r.\rtwo\n.\r\nthree", false, NULL, 0);
    CHECK(strstr(mail, "\r\n\r\none\r\n..\r\ntwo\r\n..\r\nthree\r\n.\r\n") != NULL, "No line of a mail ends it, whatever ends the line");
    free(mail);

    static const char *const FILES[][2] = {{"tea.txt", "tea.txt"}, {"C:\\\\tmp\\\\tea.txt", "tea.txt"}, {".htaccess", "htaccess"}, {"<.htaccess", "htaccess"}, {"?..", "file"}, {"*. .|.env", "env"}, {"a. b.c", "a. b.c"}, {"..", "file"}};
    for (size_t i = 0; i < sizeof(FILES) / sizeof(*FILES); i++) {
        char *got = upload_name(FILES[i][0]);
        if (strcmp(got, FILES[i][1]) != 0) fprintf(stderr, "  %s is called \"%s\"\n", FILES[i][0], got);
        CHECK(strcmp(got, FILES[i][1]) == 0, "An upload's name has no path and begins with no dot");
        free(got);
    }

    LynVal *data, *got, *rules = lyn_json_parse("{\"to\": \"email\"}", NULL, 0);
    static const char *const MAILS[] = {"a@b.test", "a.b+c@b.co.test", "\xc3\xa9@b.test", "a@b.test\n", "\na@b.test", "a@b.test\r\nBcc: c@d.test", "a b@c.test", "a@b.test ", "<a@b.test>", "a@b.test,c", "a@b.test;c", "a\t@b.test", "a@b", "@b.test", "a@@b.test", "a@b.test\x7f"};
    for (size_t i = 0; i < sizeof(MAILS) / sizeof(*MAILS); i++) {
        data = lyn_obj();
        lyn_obj_set_str(data, "to", MAILS[i]);
        got = lyn_validate(data, rules);
        CHECK(lyn_obj_has(lyn_obj_get(got, "errors"), "to") == (i > 2), MAILS[i]);
        lyn_free(data); lyn_free(got);
    }
    lyn_free(rules);

    LynVal *halves = lyn_json_parse("[\"\\ud800x\", \"\\udc00\\ud800\", \"\\ud83d\\ude00\"]", why, sizeof(why));
    CHECK(strcmp(lyn_as_str(lyn_arr_get(halves, 0), ""), "\xEF\xBF\xBDx") == 0 && strcmp(lyn_as_str(lyn_arr_get(halves, 1), ""), "\xEF\xBF\xBD\xEF\xBF\xBD") == 0 && strcmp(lyn_as_str(lyn_arr_get(halves, 2), ""), "\xF0\x9F\x98\x80") == 0, "Half of a surrogate pair is no character: a text is always UTF-8");
    lyn_free(halves);

    /* (counted to the end, this would take days) */
    LynVal *nothing = lyn_str(""), *often = lyn_double(1e15), *none = lyn_js_call(nothing, "repeat", 1, (LynVal *const[]){often});
    CHECK(strcmp(lyn_as_str(none, "?"), "") == 0, "Nothing, a very large number of times, is nothing");
    lyn_free(nothing); lyn_free(often); lyn_free(none);

    LynDb *db = lyn_db_open(":memory:");
    LynPermissions *stored = lyn_perms_create(db);
    CHECK(lyn_perms_define_role(stored, "writer", "") && lyn_perms_grant_role(stored, "writer", "posts.*") && lyn_perms_grant_user(stored, "1", "posts.see"), "roles");
    CHECK(lyn_perms_deny_user(stored, "1", "x") && lyn_perms_assign_user_role(stored, "7", "writer"), "what is taken");
    lyn_free(lyn_db_query(db, "PRAGMA query_only = 1", NULL));
    CHECK(!lyn_perms_define_perm(stored, "x", "", "") && !lyn_perms_define_role(stored, "x", "") && !lyn_perms_grant_role(stored, "writer", "x") && !lyn_perms_deny_role(stored, "writer", "x") && !lyn_perms_revoke_role_perm(stored, "writer", "posts.*") &&
          !lyn_perms_assign_user_role(stored, "8", "writer") && !lyn_perms_unassign_user_role(stored, "7", "writer") && !lyn_perms_grant_user(stored, "1", "x") && !lyn_perms_deny_user(stored, "8", "x") && !lyn_perms_revoke_user_perm(stored, "1", "x"), "and what isn't");
    lyn_free(lyn_db_query(db, "PRAGMA query_only = 0", NULL));
    lyn_perms_free(stored);
    lyn_db_close(db);
}

int main(void) {
    taken_as_said("0123456789012345678901234567890123456789");
    printf("=== lyn-cpp Core & Security Unit Tests ===\n");

    /* 1. Crypto: SHA-256, HMAC, PBKDF2, Ed25519, CT-equal */
    char hex[65];
    lyn_sha256_hex((const uint8_t *)"abc", 3, hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0, "SHA-256 vector");
    CHECK(lyn_ct_equal("secret", 6, "secret", 6) && !lyn_ct_equal("secret", 6, "secreX", 6), "constant-time equal");

    char *ph = lyn_password_hash_iters("hunter2", 10000);
    CHECK(ph && lyn_password_verify("hunter2", ph), "PBKDF2 password verify");
    CHECK(!lyn_password_verify("wrong", ph), "PBKDF2 wrong password rejected");
    free(ph);

    uint8_t pk[32], sk[64], sig[64];
    lyn_ed25519_keygen(pk, sk);
    lyn_ed25519_sign((const uint8_t *)"a message", 9, sk, sig);
    CHECK(lyn_ed25519_verify((const uint8_t *)"a message", 9, pk, sig), "Ed25519 sign/verify");
    sig[0] ^= 0xff;
    CHECK(!lyn_ed25519_verify((const uint8_t *)"a message", 9, pk, sig), "Ed25519 tampered rejected");

    /* 2. HTML escaping (H-01), URL safety (H-02), CRLF (H-08), Redirect (H-12), Dotfile (H-09) */
    char *esc = lyn_html_escape("<script>alert(\"x\")</script>");
    CHECK(strstr(esc, "&lt;script&gt;") && strstr(esc, "&quot;"), "HTML escape");
    free(esc);
    CHECK(!lyn_url_is_safe("javascript:alert(1)"), "Block javascript: URL");
    CHECK(!lyn_url_is_safe("  \tJavaScript:alert(1)"), "Block obfuscated javascript: URL");
    CHECK(!lyn_url_is_safe("data:text/html,<script>1</script>"), "Block data:text/html");
    CHECK(lyn_url_is_safe("https://lynjsx.com") && lyn_url_is_safe("/products/tea"), "Allow safe URLs");
    CHECK(!lyn_redirect_is_safe("//evil.example", 14, 0), "Block protocol-relative open redirect");
    CHECK(!lyn_redirect_is_safe("/\t/evil.example", 15, 0), "Block tab-obfuscated open redirect");
    CHECK(lyn_redirect_is_safe("/dashboard", 10, 0), "Allow local redirect");
    CHECK(lyn_path_has_dotfile("/.env", 5) && !lyn_path_has_dotfile("/.well-known/acme", 17), "Dotfile check");
    CHECK(lyn_has_crlf("ok\r\nX-Injected: 1", 17), "CRLF detection");

    /* 3. Sessions, CSRF, Tokens + Revocation (H-17), OAuth2 PKCE S256 (H-18) */
    LynSession sess;
    lyn_session_init(&sess, "lyn_session", "0123456789abcdef0123456789abcdef", false);
    const char *csrf = lyn_session_csrf(&sess);
    CHECK(csrf && strlen(csrf) >= 32, "CSRF token generated");
    CHECK(lyn_session_verify_csrf(&sess, csrf) && !lyn_session_verify_csrf(&sess, "bad"), "CSRF verify");
    lyn_session_free(&sess);

    LynVal *claims = lyn_obj(); lyn_obj_set_str(claims, "sub", "u42");
    char *tok = lyn_token_sign("0123456789abcdef0123456789abcdef", "access", "api", claims, 60);
    lyn_free(claims);
    char eb[128] = "";
    LynVal *ver = lyn_token_verify("0123456789abcdef0123456789abcdef", tok, "access", "api", NULL, eb, sizeof(eb));
    CHECK(ver && strcmp(lyn_obj_get_str(ver, "sub", ""), "u42") == 0, "Signed token verify");
    {   /* revoked tokens: when the list is there and can't be read, none counts, and the list isn't replaced by a new one */
        char list[] = "build/revoked-XXXXXX";
        close(mkstemp(list));
        unlink(list);
        const char *id = lyn_obj_get_str(ver, "jti", "");
        CHECK(*id && !lyn_token_is_revoked(list, id), "Without a list no token is revoked");
        CHECK(lyn_token_revoke(list, "another", 0) && !lyn_token_is_revoked(list, id) && lyn_token_revoke(list, id, 0) && lyn_token_is_revoked(list, id) && lyn_token_is_revoked(list, "another"), "Revoked tokens");
        CHECK(lyn_write_file_atomic(list, "{\"anoth", 8, 0600) && lyn_token_is_revoked(list, id) && !lyn_token_revoke(list, "third", 0), "A list that is cut off");
        LynVal *none = lyn_token_verify("0123456789abcdef0123456789abcdef", tok, "access", "api", list, eb, sizeof(eb));
        CHECK(none == NULL && strstr(eb, "revoked"), "lets no token in");
        size_t left = 0;
        char *now = lyn_read_file_alloc(list, &left);
        CHECK(left == 8, "and stays as it is");
        free(now);
        unlink(list);
        CHECK(mkdir(list, 0700) == 0 && lyn_token_is_revoked(list, id) && rmdir(list) == 0, "nor does one that is a folder");
    }
    lyn_free(ver);
    LynVal *bad_aud = lyn_token_verify("0123456789abcdef0123456789abcdef", tok, "access", "other", NULL, eb, sizeof(eb));
    CHECK(bad_aud == NULL, "Token wrong audience rejected");
    free(tok);

    LynPkce pkce;
    lyn_pkce_generate(&pkce);
    CHECK(lyn_pkce_verify_s256(pkce.verifier, pkce.challenge), "PKCE S256 verify");
    CHECK(!lyn_pkce_verify_s256("wrong-verifier", pkce.challenge), "PKCE S256 wrong rejected");
    lyn_pkce_free(&pkce);

    /* 4. SQLite DB + Secret scrubbing + ActiveRecord fail-closed (H-27) + Granular RBAC (H-13) */
    LynDb *db = lyn_db_open(":memory:");
    CHECK(db != NULL, "SQLite in-memory open");
    CHECK(lyn_db_exec_script(db, "CREATE TABLE items (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT, secret_token TEXT);"), "Create table");
    const char *fill[] = {"name", NULL};
    LynModelSchema schema_open = { "items", "id", fill, NULL };
    LynModelSchema schema_closed = { "items", "id", NULL, NULL };
    LynVal *attrs = lyn_obj(); lyn_obj_set_str(attrs, "name", "Matcha"); lyn_obj_set_str(attrs, "secret_token", "pwned");
    LynVal *f_closed = lyn_model_filter_attrs(&schema_closed, attrs);
    CHECK(f_closed->u.o.len == 0, "ActiveRecord fail-closed guarded=[*]");
    lyn_free(f_closed);
    int64_t new_id = lyn_model_create(db, &schema_open, attrs);
    CHECK(new_id == 1, "ActiveRecord create with fillable");
    lyn_free(attrs);
    LynVal *found = lyn_model_find(db, &schema_open, 1);
    CHECK(found && strcmp(lyn_obj_get_str(found, "name", ""), "Matcha") == 0, "ActiveRecord find");
    lyn_free(found);

    LynPermissions *perms = lyn_perms_create(db);
    CHECK(lyn_perms_ensure_schema(perms), "RBAC 7-table schema");
    lyn_perms_define_role(perms, "editor", "Content editor");
    lyn_perms_grant_role(perms, "editor", "posts.*");
    lyn_perms_deny_role(perms, "editor", "posts.delete");
    lyn_perms_assign_user_role(perms, "10", "editor");
    CHECK(lyn_perms_can(perms, "10", "posts.edit"), "RBAC wildcard grant");
    CHECK(!lyn_perms_can(perms, "10", "posts.delete"), "RBAC explicit deny overrides wildcard");
    CHECK(lyn_perms_can(perms, "10", "admin.all|posts.edit"), "RBAC OR expression");
    /* Rows of a role or a group that isn't there (written by hand, or by an earlier version) give nobody a permission */
    static const char *const LOOSE[] = {
        "INSERT INTO lyn_role_permissions (role_name, permission_name) VALUES ('ghost', '*')", "INSERT INTO lyn_user_roles VALUES ('11', 'ghost')",
        "INSERT INTO lyn_rbac_group_roles VALUES (77, 'editor')", "INSERT INTO lyn_rbac_group_members VALUES (77, '12')",
        "INSERT INTO lyn_rbac_groups (id, name, slug) VALUES (5, 'Desk', 'desk')", "INSERT INTO lyn_rbac_group_roles VALUES (5, 'editor')",
        "INSERT INTO lyn_rbac_group_members VALUES (5, '13')", NULL};
    for (int i = 0; LOOSE[i]; i++) CHECK(lyn_db_exec(db, LOOSE[i], NULL) >= 0, LOOSE[i]);
    CHECK(!lyn_perms_can(perms, "11", "posts.edit"), "A role that isn't there gives nothing");
    CHECK(!lyn_perms_can(perms, "12", "posts.edit"), "Nor does a group that isn't");
    CHECK(lyn_perms_can(perms, "13", "posts.edit") && !lyn_perms_can(perms, "13", "posts.delete"), "One that is does");
    LynVal *none = lyn_perms_effective_set(perms, "12"), *ghosts = lyn_perms_effective_set(perms, "11");
    CHECK(lyn_arr_len(none) == 0 && lyn_arr_len(ghosts) == 0, "The lists say so too");
    lyn_free(none); lyn_free(ghosts);
    /* A list that can't be read may hold a denial: then nobody has the permission, and it says why */
    CHECK(lyn_db_exec(db, "INSERT INTO lyn_user_roles VALUES ('14', 'editor')", NULL) == 1 && lyn_db_exec(db, "INSERT INTO lyn_user_permissions VALUES ('14', 'posts.edit', 'deny')", NULL) == 1 && !lyn_perms_can(perms, "14", "posts.edit"), "One account is denied it");
    CHECK(lyn_db_exec(db, "INSERT INTO lyn_user_permissions VALUES ('15', 'posts.edit', 'allow')", NULL) == 1 && lyn_perms_can(perms, "15", "posts.edit"), "Another has it itself");
    static const char *const LISTS[] = {"lyn_user_permissions", "lyn_role_permissions", "lyn_user_roles", "lyn_rbac_group_members"};
    for (int i = 0; i < 4; i++) {
        char away[160], back[160];
        snprintf(away, sizeof(away), "ALTER TABLE %s RENAME TO away", LISTS[i]);
        snprintf(back, sizeof(back), "ALTER TABLE away RENAME TO %s", LISTS[i]);
        CHECK(lyn_db_exec(db, away, NULL) >= 0, away);
        LynVal *why_not = lyn_perms_inspect(perms, "10", "posts.edit");
        CHECK(!lyn_obj_get_bool(why_not, "allowed", true) && strstr(lyn_obj_get_str(why_not, "reason", ""), "can't be read"), LISTS[i]);
        lyn_free(why_not);
        CHECK(!lyn_perms_can(perms, "10", "posts.edit") && (i == 1 || !lyn_perms_can(perms, "15", "posts.edit")), "Nobody has it then");
        CHECK(lyn_db_exec(db, back, NULL) >= 0 && lyn_perms_can(perms, "10", "posts.edit") && lyn_perms_can(perms, "15", "posts.edit"), "And as before afterwards");
    }
    lyn_perms_free(perms);

    /* 5. Batteries: CSV formula injection (H-30), Queue leases (H-20), Live deny-by-default (H-19), Cron, SSRF (H-32) */
    LynVal *rows = lyn_arr();
    LynVal *r0 = lyn_obj(); lyn_obj_set_str(r0, "title", "=CMD|'/C calc'!A0"); lyn_obj_set_int(r0, "amt", 42);
    lyn_arr_push(rows, r0);
    char *csv = lyn_csv_from_rows(rows);
    CHECK(strstr(csv, "'=CMD") != NULL, "CSV formula injection neutralized");
    free(csv); lyn_free(rows);

    LynLive live; lyn_live_init(&live);
    CHECK(!lyn_live_authorize(&live, "secret_chan", "1", "user"), "Live deny-by-default");
    lyn_live_allow_channel(&live, "board", "public");
    CHECK(lyn_live_authorize(&live, "board", NULL, NULL), "Live explicit public allow");

    { /* A page that slept through more events than are kept gets one without a payload for each channel: it loads the value again */
        LynLive busy;
        lyn_live_init(&busy);
        LynVal *one = lyn_int(1);
        const int64_t first = lyn_live_emit(&busy, "board", one);
        int64_t at[1001], latest = 0;
        for (int i = 0; i < 1001; i++) at[i] = lyn_live_emit(&busy, i % 2 ? "board" : "other", one);
        LynVal *late = lyn_live_since(&busy, "board,news", first, &latest), *near = lyn_live_since(&busy, "board,news", at[501], NULL), *now = lyn_live_since(&busy, "board", at[1000], NULL), *all = lyn_live_since(&busy, NULL, 0, NULL);
        const LynVal *a = lyn_arr_get(late, 0), *b = lyn_arr_get(late, 1);
        CHECK(latest == at[1000] && first < at[0] && at[0] < at[1000], "The numbers go up");
        CHECK(strcmp(lyn_obj_get_str(a, "channel", ""), "board") == 0 && strcmp(lyn_obj_get_str(b, "channel", ""), "news") == 0 && lyn_obj_has(a, "payload") && lyn_obj_get(a, "payload")->type == LYN_NULL && lyn_obj_get(b, "payload")->type == LYN_NULL, "Both channels are to be read again");
        CHECK(lyn_obj_get_int(lyn_arr_get(late, 2), "payload", 0) == 1 && lyn_arr_len(all) < 1001 && lyn_arr_len(all) >= 500, "Then what is kept");
        CHECK(lyn_arr_len(near) == 249 && lyn_obj_get_int(lyn_arr_get(near, 0), "payload", 0) == 1 && lyn_arr_len(now) == 0, "Who missed less gets just that");
        lyn_free(one); lyn_free(late); lyn_free(near); lyn_free(now); lyn_free(all);
        lyn_live_free(&busy);
    }

    LynQueue q; lyn_queue_init(&q, db, &live);
    int64_t jid = lyn_queue_push(&q, "export", NULL, 5, 0, "uniq-1", "u1", 3);
    int64_t jid2 = lyn_queue_push(&q, "export", NULL, 5, 0, "uniq-1", "u1", 3);
    CHECK(jid > 0 && jid == jid2, "Queue unique_key deduplication");
    LynVal *job = lyn_queue_pop(&q, 60);
    CHECK(job && lyn_obj_get_int(job, "id", 0) == jid, "Queue pop with lease");
    CHECK(lyn_queue_progress(&q, jid, lyn_obj_get_str(job, "lease", ""), 50, "Halfway"), "Queue progress");
    CHECK(!lyn_queue_progress(&q, jid, "wrong-lease", 90, "Fake"), "Queue wrong lease rejected");
    CHECK(lyn_queue_complete(&q, jid, lyn_obj_get_str(job, "lease", ""), NULL), "Queue complete");
    lyn_free(job);
    /* a worker that stopped before its job was done: pages read that it failed, Studio why */
    jid = lyn_queue_push(&q, "lost", NULL, 0, 0, NULL, NULL, 1);
    lyn_free(lyn_queue_pop(&q, -1));
    CHECK(lyn_queue_pop(&q, 60) == NULL, "Queue: no attempt is left");
    job = lyn_queue_get_job(&q, jid, NULL, true);
    CHECK(strcmp(lyn_obj_get_str(job, "last_error", ""), "The job failed") == 0 && strcmp(lyn_obj_get_str(job, "error", ""), "The job failed") == 0 && !lyn_obj_has(job, "failure"), "Queue: what a page reads of it");
    lyn_free(job);
    job = lyn_db_query_one(q.db, "SELECT failure FROM lyn_jobs WHERE type = 'lost'", NULL);
    CHECK(strstr(lyn_obj_get_str(job, "failure", ""), "the worker stopped") != NULL, "Queue: and why");
    lyn_free(job);
    lyn_queue_free(&q);

    /* The queue without a database: a job that failed for good runs again, or is forgotten */
    LynQueue mem; lyn_queue_init(&mem, NULL, NULL);
    int64_t one = lyn_queue_push(&mem, "one", NULL, 0, 0, NULL, NULL, 1), two = lyn_queue_push(&mem, "two", NULL, 0, 0, NULL, NULL, 1);
    for (int i = 0; i < 2; i++) {
        LynVal *next = lyn_queue_pop(&mem, 60);
        CHECK(next && lyn_queue_fail(&mem, lyn_obj_get_int(next, "id", 0), lyn_obj_get_str(next, "lease", ""), "no ink", NULL), "Queue in memory: a job fails");
        lyn_free(next);
    }
    CHECK(lyn_queue_pop(&mem, 60) == NULL, "Queue in memory: failed for good");
    CHECK(lyn_queue_retry(&mem, one) == 1 && lyn_queue_retry(&mem, one) == 0 && lyn_queue_retry(&mem, 99) == 0, "Queue in memory: runs again, once");
    LynVal *back = lyn_queue_pop(&mem, 60);
    CHECK(back && lyn_obj_get_int(back, "id", 0) == one, "Queue in memory: that one");
    lyn_free(back);
    CHECK(lyn_queue_forget(&mem, one) == 0 && lyn_queue_forget(&mem, two) == 1 && lyn_queue_forget(&mem, 0) == 0, "Queue in memory: only what failed is forgotten");
    lyn_queue_free(&mem);
    lyn_live_free(&live);

    CHECK(!lyn_outbound_url_allowed("http://169.254.169.254/latest/meta-data", false, eb, sizeof(eb)), "SSRF metadata IP blocked");
    CHECK(!lyn_outbound_url_allowed("http://127.0.0.1:8080/admin", false, eb, sizeof(eb)), "SSRF loopback blocked");

    /* The address of a visitor, behind a proxy or not */
    {
        static const char *const T[][4] = {
            {"203.0.113.5", "10.0.0.1", "", "203.0.113.5"}, {"127.0.0.1", "203.0.113.5, 10.0.0.2", "127.0.0.1, 10.0.0.2", "203.0.113.5"},
            {"127.0.0.1", NULL, "127.0.0.1", "127.0.0.1"}, {"127.0.0.1", "10.0.0.9, 10.0.0.2 ,, ", "127.0.0.1, 10.0.0.2, 10.0.0.9", "10.0.0.9"},
            {"127.0.0.1", " , ", "127.0.0.1", "127.0.0.1"}, {"127.0.0.1", "1.1.1.1 , 203.0.113.5", "127.0.0.1", "203.0.113.5"}};
        for (size_t i = 0; i < sizeof(T) / sizeof(*T); i++) {
            char *ip = lyn_resolve_client_ip(T[i][0], T[i][1], T[i][2]);
            CHECK(strcmp(ip, T[i][3]) == 0, ip);
            free(ip);
        }
        /* what the proxy added at the end counts, however long the list is that came with the request */
        static const int LONG[] = {62, 63, 64, 65, 200, 5000};
        for (size_t i = 0; i < sizeof(LONG) / sizeof(*LONG); i++) {
            LynBuf many;
            lynbuf_init(&many);
            for (int k = 0; k < LONG[i]; k++) lynbuf_puts(&many, "198.51.100.1, ");
            lynbuf_puts(&many, "203.0.113.5");
            char *who = lyn_resolve_client_ip("127.0.0.1", many.data, "127.0.0.1");
            CHECK(strcmp(who, "203.0.113.5") == 0, "The visitor's address after a long list");
            free(who);
            lynbuf_free(&many);
        }
    }

    /* .env: a comment, a byte order mark or `export` don't hide what the file says: the app would run as in development */
    {
        char dir[40], file[80];
        snprintf(dir, sizeof(dir), "build/dotenv-%d", (int)getpid());
        CHECK(mkdir(dir, 0700) == 0, "a folder for .env");
        snprintf(file, sizeof(file), "%s/.env", dir);
        static const struct { const char *text, *value; bool prod; } LINES[] = {
            {"APP_KEY=k\nAPP_ENV=production", NULL, true}, {"APP_KEY=k\nAPP_ENV=\"production\" # live", NULL, true}, {"APP_KEY=k\nAPP_ENV='production'\t# live", NULL, true},
            {"APP_KEY=k\nAPP_ENV=production # live", NULL, true}, {"\xEF\xBB\xBF" "APP_ENV=production\nAPP_KEY=k", NULL, true}, {"APP_KEY=k\r\nexport APP_ENV=\"production\" # live\r\n", NULL, true},
            {"APP_KEY=k\nAPP_ENV=development # production", NULL, false}, {"APP_KEY=k\n# APP_ENV=production", NULL, false},
            {"APP_KEY=k\nV=a#b", "a#b", false}, {"APP_KEY=k\nV=#fff", "#fff", false}, {"APP_KEY=k\nV= # nothing", "", false}, {"APP_KEY=k\nV=\"a # b\" # c", "a # b", false}, {"APP_KEY=k\nV='a' # it's", "a", false},
            {"APP_KEY=k\nV=\"say \"hi\" now\"", "say \"hi\" now", false}, {"APP_KEY=k\nV=\"open", "\"open", false}, {"APP_KEY=k\nV=\"\"", "", false}, {"APP_KEY=k\nV=\"", "\"", false}, {"APP_KEY=k\nV=\"  kept  \"", "  kept  ", false}};
        for (size_t i = 0; i < sizeof(LINES) / sizeof(*LINES); i++) {
            CHECK(lyn_write_file_atomic(file, LINES[i].text, strlen(LINES[i].text), 0600), "written");
            LynEnv e;
            lyn_env_init(&e, dir);
            CHECK(lyn_env_is_prod(&e) == LINES[i].prod && strcmp(lyn_env_get(&e, "APP_KEY", ""), "k") == 0, LINES[i].text);
            if (LINES[i].value) CHECK(strcmp(lyn_env_get(&e, "V", "none"), LINES[i].value) == 0, LINES[i].text);
            lyn_env_free(&e);
        }
        unlink(file);
        CHECK(rmdir(dir) == 0, "nothing of it is left");
    }

    /* 6. Amortization & payroll math */
    LynAmortResult am;
    lyn_amort_calc(12000.0, 12.0, 12, 1.5, 1, &am);
    CHECK(fabs(am.processing_fee - 180.0) < 0.01 && fabs(am.total_interest - 1440.0) < 0.01, "Amortization math");
    LynPayrollResult pr;
    lyn_payroll_calc(45.0, 40.0, 20.0, &pr);
    CHECK(fabs(pr.regular_pay - 800.0) < 0.01 && fabs(pr.overtime_pay - 150.0) < 0.01, "Payroll math");

    /* A commit that fails leaves no transaction open behind it */
    {
        LynDb *fk = lyn_db_open(":memory:");
        lyn_db_exec_script(fk, "PRAGMA foreign_keys = ON; CREATE TABLE a (id INTEGER PRIMARY KEY);"
                               "CREATE TABLE b (a_id INTEGER REFERENCES a(id) DEFERRABLE INITIALLY DEFERRED);");
        bool went = lyn_db_begin(fk) && lyn_db_exec(fk, "INSERT INTO b VALUES (9)", NULL) >= 0;
        CHECK(went && !lyn_db_commit(fk) && !lyn_db_end_request(fk), "A failed commit rolls back");
        LynVal *left = lyn_db_query(fk, "SELECT * FROM b", NULL);
        CHECK(lyn_arr_len(left) == 0 && lyn_db_begin(fk) && lyn_db_commit(fk), "and the next transaction works");
        lyn_free(left);
        lyn_db_close(fk);
    }

    /* 7. Objects with many keys: the same as with few, and in no time */
    LynVal *big = lyn_obj();
    char key[32];
    bool all = true;
    for (int i = 0; i < 200000; i++) { snprintf(key, sizeof key, "k%d", i); lyn_obj_set_int(big, key, i); }
    for (int i = 0; i < 200000; i += 7) { snprintf(key, sizeof key, "k%d", i); all = all && lyn_obj_get_int(big, key, -1) == i; }
    CHECK(all && big->u.o.len == 200000 && !lyn_obj_has(big, "k200000"), "200,000 keys are found");
    lyn_free(big);
    LynVal *few = lyn_obj();
    for (int i = 0; i < 40; i++) { snprintf(key, sizeof key, "k%d", i); lyn_obj_set_int(few, key, i); }
    all = lyn_obj_del(few, "k3") && !lyn_obj_del(few, "k3") && !lyn_obj_has(few, "k3");
    lyn_obj_set_int(few, "k20", 2000); lyn_obj_set_int(few, "k3", 3000);
    all = all && few->u.o.len == 40 && lyn_obj_get_int(few, "k20", 0) == 2000 && lyn_obj_get_int(few, "k3", 0) == 3000 &&
          strcmp(few->u.o.entries[39].key, "k3") == 0 && lyn_obj_get_int(few, "k39", 0) == 39;
    CHECK(all, "Keys keep their order and place when one is taken out");
    lyn_free(few);

    LynVal *num = lyn_double(1e300);
    all = lyn_to_int(num) == INT64_MAX; lyn_free(num);
    num = lyn_double(-1e300); all = all && lyn_to_int(num) == INT64_MIN; lyn_free(num);
    num = lyn_double(NAN); all = all && lyn_to_int(num) == 0; lyn_free(num);
    CHECK(all, "A number no int64_t holds");

    /* 8. This computer (tests/run_visitor_tests.c has the rule): at a name that the developer allows in .env, and what no
     * server passes on, but an app that calls lyn_http_handle() itself might */
    LynApp named;
    memset(&named, 0, sizeof named);
    named.env.vars = lyn_obj();
    lyn_obj_set_str(named.env.vars, "LYN_STUDIO_HOSTS", "shop.test, Other.Test:80,");
    static const struct { const char *host, *header, *value; bool here, allowed; } ASKS[] = {
        {"localhost:80", "", "", true, true}, {"shop.test", "", "", false, true}, {"SHOP.test:8080", "", "", false, true}, {"other.test", "", "", false, true}, {"evil.test", "", "", false, false},
        {"shop.test.evil.test", "", "", false, false}, {"a.shop.test", "", "", false, false}, {"", "", "", false, false}, {"192.168.1.9", "", "", false, false},
        {"shop.test", "X-Forwarded-For", "9.9.9.9", false, false}, {"shop.test", "X-Forwarded-For", "127.0.0.1", false, true}, {"shop.test", "X-Forwarded-Host", "shop.test", false, false}, {"shop.test", "Via", "1.1 edge", false, false},
        {"localhost", "Forwarded", "for=127.0.0.1;host=localhost:80", true, true}, {"localhost", "Forwarded", "for=127.0.0.1;host=evil.test", false, false}, {"localhost", "Forwarded", "Host = \"evil.test\", for=127.0.0.1", false, false},
        {"localhost", "Forwarded", "host=localhost", false, false}, {"localhost", "Forwarded", "for=127.0.0.1;host=\"[::1]:80\"", true, true}, {"shop.test", "Forwarded", "for=127.0.0.1;host=shop.test", false, true},
        {"localhost", "Forwarded", "for=127.0.0.1;host", false, false}, {"localhost", "Forwarded", "for=127.0.0.1;hostess=evil.test", true, true}, {"localhost:80@evil.test", "", "", false, false}, {"[::1].evil.test", "", "", false, false},
        {"localhost", "X Forwarded For", "127.0.0.1", false, false}, {"localhost", " cX-Forwarded-For", "127.0.0.1", false, false}, {"localhost", "X-AX-Forwarded-For", "127.0.0.1", true, true}};
    for (size_t i = 0; i < sizeof ASKS / sizeof *ASKS; i++) {
        LynVal *req = lyn_obj(), *headers = lyn_obj();
        lyn_obj_set_str(headers, "Host", ASKS[i].host);
        if (*ASKS[i].header) lyn_obj_set_str(headers, ASKS[i].header, ASKS[i].value);
        lyn_obj_set_str(req, "peer", "127.0.0.1");
        lyn_obj_set(req, "headers", headers);
        const char *why = "";
        bool here = lyn_http_is_this_computer(req, NULL), allowed = lyn_http_is_this_computer_as(&named, "LYN_STUDIO_HOSTS", req, &why);
        if (here != ASKS[i].here || allowed != ASKS[i].allowed) fprintf(stderr, "%s, %s: %s\n", ASKS[i].host, ASKS[i].header, ASKS[i].value);
        CHECK(here == ASKS[i].here && allowed == ASKS[i].allowed && (allowed || *why), "Only this computer, at its own names and the allowed ones");
        CHECK(!lyn_http_is_this_computer_as(&named, "LYN_ADMIN_HOSTS", req, NULL) == !here, "A name allowed for one tool isn't for the other");
        lyn_obj_set_str(req, "peer", "192.168.1.9");
        CHECK(!lyn_http_is_this_computer_as(&named, "LYN_STUDIO_HOSTS", req, NULL), "Nor from another computer");
        lyn_free(req);
    }
    /* A proxy of the developer's that passes on the allowed name, and one that names another */
    for (int i = 0; i < 2; i++) {
        LynVal *req = lyn_obj(), *headers = lyn_obj();
        lyn_obj_set_str(headers, "Host", "shop.test");
        lyn_obj_set_str(headers, "X-Forwarded-For", "127.0.0.1");
        lyn_obj_set_str(headers, "X-Forwarded-Host", i ? "shop.test, evil.test" : "shop.test:443");
        lyn_obj_set_str(req, "peer", "127.0.0.1");
        lyn_obj_set(req, "headers", headers);
        CHECK(lyn_http_is_this_computer_as(&named, "LYN_STUDIO_HOSTS", req, NULL) == !i && !lyn_http_is_this_computer(req, NULL), "The name in X-Forwarded-Host");
        lyn_free(req);
    }
    /* A name with NUL in it, or too long, isn't the allowed one that it begins with */
    char *longer = malloc(600);
    memset(longer, 'a', 600);
    memcpy(longer, "shop.test", 10);
    for (int i = 0; i < 2; i++) {
        LynVal *req = lyn_obj(), *headers = lyn_obj();
        lyn_obj_set(headers, "Host", lyn_strn(longer, i ? 600 : 12));
        lyn_obj_set_str(req, "peer", "127.0.0.1");
        lyn_obj_set(req, "headers", headers);
        CHECK(!lyn_http_is_this_computer_as(&named, "LYN_STUDIO_HOSTS", req, NULL), "Not a name");
        lyn_free(req);
    }
    free(longer);
    lyn_free(named.env.vars);

    /* 9. Statements that name no column: which value is a secret isn't known, so the profiler hides them all */
    CHECK(lyn_db_exec_script(db, "CREATE TABLE vault (id INTEGER, note TEXT, api_token TEXT); CREATE TABLE \"my \"\"vault\" (salt TEXT); CREATE TABLE plain_one (a TEXT)"), "tables");
    static const struct { const char *sql; bool secret; } FILLS[] = {
        {"INSERT INTO vault VALUES (1, ?, ?)", true}, {"insert or replace into\n\tVault values (?, ?, ?)", true}, {"REPLACE INTO main.vault SELECT ?, ?, ?", true}, {"INSERT INTO \"main\" . \"vault\" VALUES (?)", true},
        {"INSERT INTO [vault] VALUES (?)", true}, {"INSERT INTO `vault` DEFAULT VALUES", true}, {"INSERT INTO \"my \"\"vault\" VALUES (?)", true}, {"INSERT INTO vault AS v VALUES (?)", true}, {"INSERT INTO /* there */ vault VALUES (?)", true},
        {"WITH x AS (SELECT 1) INSERT INTO vault SELECT ?, ?, ?", true}, {"INSERT INTO", true}, {"INSERT INTO \"vault", true}, {"INSERT INTO vault.", true},
        {"INSERT INTO vault (id, note) VALUES (?, ?)", false}, {"INSERT INTO plain_one VALUES (?)", false}, {"INSERT INTO nowhere VALUES (?)", false}, {"SELECT * FROM vault WHERE id = ?", false}, {"UPDATE vault SET note = ?", false}, {"SELECT into_vault, INTOX FROM y", false}, {"", false}};
    size_t asked = db->query_count;
    for (size_t i = 0; i < sizeof FILLS / sizeof *FILLS; i++) {
        if (lyn_db_fills_a_secret(db, FILLS[i].sql) != FILLS[i].secret) fprintf(stderr, "%s\n", FILLS[i].sql);
        CHECK(lyn_db_fills_a_secret(db, FILLS[i].sql) == FILLS[i].secret, "A statement that fills a secret");
    }
    CHECK(lyn_db_exec_script(db, "CREATE TABLE one (secret TEXT); CREATE TABLE pairs (a TEXT, b TEXT); CREATE VIEW renamed AS SELECT secret AS a FROM one; CREATE VIEW starred (k) AS SELECT * FROM one; CREATE VIEW again AS SELECT k AS z FROM starred; CREATE VIEW fine AS SELECT a, COUNT(*) AS n FROM pairs GROUP BY a; CREATE TEMP VIEW for_now (q) AS SELECT * FROM vault"), "tables");
    static const struct { const char *sql; bool secret; } READS[] = {
        {"SELECT 1 WHERE (SELECT * FROM one) = ?", true}, {"SELECT 1 WHERE ? IN (SELECT o.* FROM one o)", true}, {"SELECT 1 WHERE ? IN one", true}, {"SELECT 1 WHERE ? in\n\"one\"", true}, {"SELECT 1 WHERE ? IN /* all */ one", true},
        {"INSERT INTO pairs (a, b) SELECT o.*, ? FROM one o", true}, {"SELECT * FROM one UNION SELECT ?", true}, {"WITH t (k) AS (SELECT * FROM one) SELECT 1 FROM t WHERE k = ?", true}, {"SELECT 1 WHERE (SELECT * /* x */ FROM \"my \"\"vault\") = ?", true}, {"SELECT 'it''s' WHERE (SELECT -- all of it\n * FROM [one]) = ?", true},
        {"SELECT a FROM renamed WHERE a = ?", true}, {"SELECT k FROM starred WHERE k = ?", true}, {"SELECT z FROM Again WHERE z = ?", true}, {"SELECT q FROM for_now WHERE q = ?", true},
        {"SELECT * FROM vault WHERE id = ?", false}, {"SELECT v.*, 1 FROM vault v WHERE v.id = ?", false}, {"SELECT COUNT(*) FROM vault WHERE (id * ?) > 2", false}, {"SELECT 1 WHERE (SELECT COUNT( * ) FROM one) = ?", false}, {"SELECT 1 FROM vault WHERE id IN (?, ?)", false}, {"SELECT 1 WHERE ? IN pairs", false}, {"SELECT 1 WHERE (SELECT * FROM pairs) = ?", false},
        {"SELECT a FROM fine WHERE a = ?", false}, {"SELECT ' (SELECT * FROM one) ' = ?", false}, {"SELECT ? -- (SELECT * FROM one)", false}, {"SELECT ? /* (SELECT * FROM one) */", false}, {"SELECT ? /* never closed (SELECT * FROM one)", false}, {"INSERT INTO pairs SELECT * FROM pairs WHERE a = ?", false}, {"", false}};
    for (size_t i = 0; i < sizeof READS / sizeof *READS; i++) {
        bool got = lyn_db_reads_a_secret(db, READS[i].sql);
        if (got != READS[i].secret) fprintf(stderr, "%s\n", READS[i].sql);
        CHECK(got == READS[i].secret, "A statement that reads a secret without naming it");
    }
    {   /* names without end: hidden, and in no time */
        LynBuf many;
        lynbuf_init(&many);
        lynbuf_puts(&many, "SELECT a");
        for (int i = 0; i < 50000; i++) lynbuf_puts(&many, ", a");
        CHECK(lyn_db_reads_a_secret(db, many.data), "More names than anybody writes");
        lynbuf_free(&many);
    }
    CHECK(db->query_count == asked && !lyn_db_fills_a_secret(NULL, FILLS[0].sql) && !lyn_db_reads_a_secret(NULL, READS[0].sql), "Asking about it is no query of the app");

    /* 10. A job's payload is JSON in a table: every byte of a text comes back */
    char bytes[256];
    for (int i = 0; i < 256; i++) bytes[i] = (char)i;
    LynVal *sent = lyn_obj();
    lyn_obj_set(sent, "file", lyn_strn(bytes, 256));
    char *stored = lyn_json_stringify(sent);
    LynVal *row_in = lyn_arr();
    lyn_arr_push(row_in, lyn_str(stored));
    LynVal *kept = lyn_db_query_one(db, "SELECT ? AS payload", row_in), *parsed = lyn_json_parse(lyn_obj_get_str(kept, "payload", ""), NULL, 0);
    const LynVal *file = lyn_obj_get(parsed, "file");
    CHECK(file && file->type == LYN_STR && file->u.s.len == 256 && memcmp(file->u.s.ptr, bytes, 256) == 0, "Bytes in a payload");
    lyn_free(sent); lyn_free(row_in); lyn_free(kept); lyn_free(parsed); free(stored);

    /* 11. What a demo and the compiler that builds it can read: app/.env, app/demo/own, tools/bin/c++, tools/lib/x, bin/c++ beside the app */
    char why[200] = "", base[] = "build/sandbox-XXXXXX", root[PATH_MAX], paths[6][PATH_MAX + 32], demo_dir[PATH_MAX + 32], beside[PATH_MAX + 32], tools[PATH_MAX + 32];
    if (lyn_sandbox_works(why, sizeof(why))) {
        CHECK(mkdtemp(base) && realpath(base, root), "a folder");
        static const char *const DIRS[] = {"app", "app/demo", "tools", "tools/bin", "tools/lib", "bin"}, *const FILES[] = {"app/demo/own", "app/.env", "tools/bin/c++", "tools/lib/x", "bin/c++", "note"};
        const char *all[6];
        for (int i = 0; i < 6; i++) { char p[PATH_MAX + 32]; snprintf(p, sizeof(p), "%s/%s", root, DIRS[i]); CHECK(mkdir(p, 0755) == 0, "a folder in it"); }
        for (int i = 0; i < 6; i++) {
            snprintf(paths[i], sizeof(paths[i]), "%s/%s", root, FILES[i]);
            all[i] = paths[i];
            FILE *f = fopen(paths[i], "w");
            CHECK(f && fputs("x", f) >= 0 && fclose(f) == 0 && chmod(paths[i], 0755) == 0, "a file in it");
        }
        snprintf(demo_dir, sizeof(demo_dir), "%s/app/demo", root);
        snprintf(beside, sizeof(beside), "%s/bin", root);
        snprintf(tools, sizeof(tools), "/nowhere:%s/tools/bin", root);
        char *path_was = lyn_strdup(getenv("PATH") ? getenv("PATH") : "");
        CHECK(reads_when_confined(demo_dir, NULL, all, 6) == 1, "A demo reads its own folder");
        CHECK(reads_when_confined(demo_dir, all[2], all, 6) == (1 | 4 | 8), "The compiler reads the demo and what belongs to it");
        CHECK(reads_when_confined(demo_dir, all[4], all, 6) == (1 | 16), "One in ~/bin gets no access to all of ~, where the app is too");
        setenv("PATH", tools, 1);
        CHECK(reads_when_confined(demo_dir, "c++", all, 6) == (1 | 4 | 8), "One that is found in PATH");
        CHECK(reads_when_confined(demo_dir, "no-such-c++", all, 6) == 1, "One that isn't there");
        setenv("PATH", path_was, 1);
        setenv("SDKROOT", root, 1);
        CHECK(reads_when_confined(demo_dir, "no-such-c++", all, 6) == 1, "SDKROOT around the app opens nothing");
        setenv("SDKROOT", beside, 1);
        CHECK(reads_when_confined(demo_dir, "no-such-c++", all, 6) == (1 | 16), "SDKROOT elsewhere is read");
        unsetenv("SDKROOT");
        CHECK(reads_when_confined("build/no-such-folder", NULL, all, 6) == -1 && reads_when_confined("build/no-such-folder", "c++", all, 6) == -1, "Without its folder nothing is confined, and it says so");
        for (int i = 0; i < 6; i++) unlink(paths[i]);
        for (int i = 5; i >= 0; i--) { char p[PATH_MAX + 32]; snprintf(p, sizeof(p), "%s/%s", root, DIRS[i]); rmdir(p); }
        CHECK(rmdir(root) == 0, "nothing is left");
        free(path_was);
    } else CHECK(*why, "Where nothing can be confined, it says so");

    /* .env: what a value is, and a file that says nothing about where the app runs never starts it as in development */
    {
        char dir[] = "build/dotenv-XXXXXX", file[80], cache[80], key_file[120];
        CHECK(mkdtemp(dir) != NULL, "a folder for .env");
        snprintf(file, sizeof(file), "%s/.env", dir);
        snprintf(cache, sizeof(cache), "%s/c", dir);
        snprintf(key_file, sizeof(key_file), "%s/dev-key", cache);
        static const struct { const char *text, *value; bool prod; } LINES[] = {
            {"APP_ENV=production", NULL, true}, {"APP_ENV=\"production\" # live", NULL, true}, {"APP_ENV='production'\t# live", NULL, true}, {"APP_ENV=production # live", NULL, true},
            {"APP_ENV=production\t# live", NULL, true}, {"\xEF\xBB\xBF" "APP_ENV=production", NULL, true}, {"export APP_ENV=Production\r", NULL, true}, {"LYN_ENV=\nAPP_ENV=production", NULL, true},
            {"LYN_ENV=production\nAPP_ENV=development", NULL, true}, {"LYN_ENV=development\nAPP_ENV=production", NULL, false}, {"APP_ENV=development # production", NULL, false}, {"", NULL, false}, {"# APP_ENV=production", NULL, false},
            /* a name that Lyn doesn't know may be a live site */
            {"APP_ENV=staging", NULL, true}, {"APP_ENV=docker", NULL, true}, {"APP_ENV=\"production", NULL, true}, {"APP_ENV=developement", NULL, true}, {"LYN_ENV=live\nAPP_ENV=local", NULL, true}, {"APP_ENV=prod uction", NULL, true},
            {"APP_ENV=PROD", NULL, true}, {"APP_ENV=dev", NULL, false}, {"APP_ENV=Local", NULL, false}, {"APP_ENV=\" TEST \"", NULL, false}, {"APP_ENV=testing", NULL, false}, {"APP_ENV=DEVELOPMENT", NULL, false}, {"APP_ENV=", NULL, false}, {"APP_ENV=\"  \"", NULL, false},
            {"LYN_ENV=\" \"\nAPP_ENV=staging", NULL, true},
            {"V=a#b", "a#b", false}, {"V=#fff", "#fff", false}, {"V= # nothing", "", false}, {"V=\"a # b\" # c", "a # b", false}, {"V='a' # it's", "a", false}, {"V=\"say \"hi\" now\"", "say \"hi\" now", false},
            {"V=\"a\"#b", "\"a\"#b", false}, {"V=\"open", "\"open", false}, {"V=\"\"", "", false}, {"V=\"", "\"", false}, {"V=  two words  ", "two words", false}, {"V=\"  kept  \"", "  kept  ", false}, {"V=a=b", "a=b", false}};
        for (size_t i = 0; i < sizeof(LINES) / sizeof(*LINES); i++) {
            CHECK(lyn_write_file_atomic(file, LINES[i].text, strlen(LINES[i].text), 0600), "written");
            LynEnv e;
            lyn_env_init_in(&e, dir, cache);
            CHECK(lyn_env_is_prod(&e) == LINES[i].prod && !e.unreadable, LINES[i].text);
            if (LINES[i].value) CHECK(strcmp(lyn_env_get(&e, "V", "none"), LINES[i].value) == 0, LINES[i].text);
            lyn_env_free(&e);
        }
        static const char UTF16[] = "\xFF\xFE" "A\0P\0P\0_\0E\0N\0V\0=\0p\0r\0o\0d\0";
        for (int i = 0; i < 4; i++) { /* not text, a folder, a link to nowhere, and no file at all */
            unlink(file);
            CHECK(i == 0 ? lyn_write_file_atomic(file, UTF16, sizeof(UTF16) - 1, 0600) : i == 1 ? mkdir(file, 0700) == 0 : i == 2 ? symlink("nowhere", file) == 0 : true, "made");
            LynEnv e;
            char why_not[200] = "";
            lyn_env_init_in(&e, dir, cache);
            const bool there = i < 3;
            CHECK(e.unreadable == there && lyn_env_is_prod(&e) == there && lyn_env_validate_app_key(&e, why_not, sizeof(why_not)) != there && (strstr(why_not, "can't be read") != NULL) == there, "A .env that can't be read is no development");
            lyn_env_free(&e);
            if (i == 1) rmdir(file);
        }
        unlink(key_file); rmdir(cache);
        CHECK(rmdir(dir) == 0, "nothing of it is left");
    }

    /* What Studio shows of an error: without secrets, and 1,000 characters at most */
    {
#define M "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2"
        LynEnv env;
        memset(&env, 0, sizeof(env));
        env.vars = lyn_obj();
        lyn_obj_set_str(env.vars, "API_TOKEN", "a+b/c d");
        lyn_obj_set_str(env.vars, "LONG_TOKEN", "a+b/c d and more");
        lyn_obj_set_str(env.vars, "PIN_KEY", "123");
        lyn_obj_set_str(env.vars, "KEYS_FOLDER", "/usr/lib");
        lyn_obj_set_str(env.vars, "PATH_TOKEN", "/no/such/folder");
        lyn_obj_set_str(env.vars, "APP_NAME", "Little Shop");
        static const char *const T[][2] = {
            {"", ""}, {"nothing here", "nothing here"},
            {"redis://ada:S3cr/et@1@10.0.0.9:6379/0 is down", "redis://" M "@10.0.0.9:6379/0 is down"},
            {"redis://:S3cr/et@1@h, pg://u:p@h2", "redis://" M "@h, pg://" M "@h2"},
            {"see https://example.com/a and mail ann@example.com", "see https://example.com/a and mail ann@example.com"},
            {"host=h password=x;user=y", "host=h password=" M ";user=y"},
            {"DB_PASSWORD = \"a b\" PassWd='c d', pwd=e&f=1 (pwd=z)", "DB_PASSWORD = " M " PassWd=" M ", pwd=" M "&f=1 (pwd=" M ")"},
            {"password: is not one, password= ", "password: is not one, password= "},
            {"password='never closed", "password=" M},
            {"a+b/c d", M}, {"[a+b/c d and more]", "[" M "]"}, {"q=a%2Bb%2Fc%20d.", "q=" M "."},
            {"123 of Little Shop", "123 of Little Shop"},
            {"/usr/lib/x.pem, /no/such/folder", "/usr/lib/x.pem, " M},
            /* without a scheme, as many clients are given it */
            {"dial app:S3cr/et@1@cache.internal: refused", "dial " M "@cache.internal: refused"},
            {"(app:S3cr/et@1@cache.internal:6379/0)", "(" M "@cache.internal:6379/0)"},
            {"dsn=app:S3cr@db/shop,next", "dsn=" M "@db/shop,next"},
            {"for ':S3cr@cache'\tand `u:p@h`", "for '" M "@cache'\tand `" M "@h`"},
            {"jdbc:mysql://u:p@h", "jdbc:mysql://" M "@h"},
            {"{\"dsn\":\"app:S3cr@db\",\"to\":\"x\"}", "{\"dsn\":\"" M "@db\",\"to\":\"x\"}"},
            {"{\"to\":\"ann@x.example\"}", "{\"to\":\"ann@x.example\"}"},
            {"{\"id\":7,\"to\":\"ann@x.example\",\"cc\":[\"bob@x.example\"]}", "{\"id\":7,\"to\":\"ann@x.example\",\"cc\":[\"bob@x.example\"]}"},
            {"{\"id\":7,\"to\":\"app:pw@host\"}", "{\"id\":7,\"to\":\"" M "@host\"}"},
            {"to: ann@x.example, npm:@scope/x, @1:2, 12:30 @ home, a:b", "to: ann@x.example, npm:@scope/x, @1:2, 12:30 @ home, a:b"},
            {"\xC3( \xFF caf\xC3\xA9", "\xEF\xBF\xBD( \xEF\xBF\xBD caf\xC3\xA9"},
        };
        for (size_t i = 0; i < sizeof(T) / sizeof(*T); i++) CHECK(masks(&env, T[i][0], T[i][1]), "What is masked");
        CHECK(masks(NULL, "a+b/c d", "a+b/c d") && masks(&env, NULL, ""), "Without an app, and without a text");
        static const char *const QUOTED[][2] = {
            {"dsn=\":secretpw@host\"", "dsn=\"" M "@host\""}, {"dsn=':secretpw@host'", "dsn='" M "@host'"}, {"\":secretpw@host\"", "\"" M "@host\""}, {"{\"dsn\":\":secretpw@host\"}", "{\"dsn\":\"" M "@host\"}"},
            {"{\"id\":7,\"to\":\"ann@x.example\"}", "{\"id\":7,\"to\":\"ann@x.example\"}"}, {"{\\\"id\\\":7,\\\"to\\\":\\\"ann@x.example\\\"}", "{\\\"id\\\":7,\\\"to\\\":\\\"ann@x.example\\\"}"},
            {"GET /login?next=%2Freset%3Ftoken%3Dabc failed", "GET /login?next=" M " failed"}};
        for (size_t i = 0; i < sizeof(QUOTED) / sizeof(*QUOTED); i++) CHECK(masks(NULL, QUOTED[i][0], QUOTED[i][1]), "A quote before the colon, and an address in a message");
        static const char *const URLS[][2] = {
            {"/a?page=1#token=x", "/a?page=1#token=x"}, {"/a?api_key=1&x=1&reset%5Ftoken=2", "/a?api_key=" M "&x=1&reset%5Ftoken=" M}, {"/a?token=&b", "/a?token=&b"}, {"/a?X-Api-Key=1;b=2", "/a?X-Api-Key=" M ";b=2"}, {"", ""}, {"?", "?"}, {"?=x&token", "?=x&token"},
            {"/login?next=/x?token=abc&b=2", "/login?next=" M "&b=2"}, {"/login?next=%2Fx%3Ftoken%3Dabc&b=2", "/login?next=" M "&b=2"}, {"/login?next=%252Fx%253Fa%253D1%2526token%253Dabc&b=2", "/login?next=" M "&b=2"}, {"/login?next=/x?a=1%26token=abc&b=2", "/login?next=" M "&b=2"},
            {"/login?next=/x?page=2&b=2", "/login?next=/x?page=2&b=2"}, {"/login?next=%2Fx%3Fpage%3D2&b=2", "/login?next=%2Fx%3Fpage%3D2&b=2"}, {"/login?next=100%25&b=2", "/login?next=100%25&b=2"}, {"/login?next=a%&b=2", "/login?next=a%&b=2"}, {"/login?next=%2Ftoken%3Dabc&b=2", "/login?next=%2Ftoken%3Dabc&b=2"}, {"/login?next=/x?token=&b=2", "/login?next=/x?token=&b=2"},
            {"/login?next=%2525252541", "/login?next=" M}};
        for (size_t i = 0; i < sizeof(URLS) / sizeof(*URLS); i++) CHECK(url_is(URLS[i][0], URLS[i][1]), "An address without its secrets");
        /* Long words take no time */
        static const char *const ODD[][2] = {{"a:", ""}, {"a-", "@"}, {"\":\"", "@"}, {"@", ""}, {"://", "@"}};
        clock_t t0 = clock();
        for (size_t i = 0; i < sizeof(ODD) / sizeof(*ODD); i++) {
            LynBuf w;
            lynbuf_init(&w);
            while (w.len < 60000) lynbuf_puts(&w, ODD[i][0]);
            lynbuf_puts(&w, ODD[i][1]);
            free(lyn_mask_message(&env, w.data));
            lynbuf_free(&w);
        }
        CHECK(clock() - t0 < 2 * CLOCKS_PER_SEC, "Long words are masked in no time");
        LynBuf b;
        lynbuf_init(&b);
        for (int i = 0; i < 1000; i++) lynbuf_puts(&b, "\xC3\xA9");
        CHECK(masks(&env, b.data, b.data), "1,000 characters stay");
        lynbuf_puts(&b, " redis://u:hidden@h");
        char *cut = lyn_mask_message(&env, b.data), *whole = lyn_mask_secrets(&env, b.data);
        CHECK(strlen(cut) == 2003 && strcmp(cut + 2000, "\xE2\x80\xA6") == 0, "One more is cut");
        CHECK(strlen(whole) > 2020 && !strstr(whole, "hidden"), "A job's error is masked and whole");
        free(cut); free(whole);
        lynbuf_free(&b);
        lyn_free(env.vars);
    }

    /* The next time of a task */
    {
        static const char *const ZONES[] = {"UTC", "Europe/Amsterdam", "America/Sao_Paulo", "Australia/Lord_Howe", "Asia/Tokyo"};
        static const char *const WHEN[] = {"* * * * *", "30 2 * * *", "0 0 * * *", "15 0 * * 1", "59 23 31 * *", "*/7 3-4 * * 0", "0 12 1 * 5", "0 1 5 11 *"};
        char *was = getenv("TZ") ? lyn_strdup(getenv("TZ")) : NULL;
        for (int z = 0; z < 5; z++) {
            setenv("TZ", ZONES[z], 1);
            tzset();
            /* around the days on which these zones changed their clocks: March and October 2026, November 2017 (at midnight, in Sao Paulo) */
            static const int64_t FROM[] = {1774656000, 1792800000, 1508025600 - 86400, 1711800000, 1798761540};
            for (int f = 0; f < 5; f++) for (int w = 0; w < 8; w++) {
                int64_t from = FROM[f] + w * 5411, want = next_by_minute(WHEN[w], from, 62);
                int64_t got = lyn_cron_next(WHEN[w], from);
                CHECK(want ? got == want : got > from + 61 * 86400, "The next time is the first minute that matches");
            }
        }
        setenv("TZ", "UTC", 1);
        tzset();
        CHECK(lyn_cron_next("0 0 29 2 *", 1767225600) == 1835395200, "29 February 2028");
        clock_t c = clock();
        CHECK(lyn_cron_next("0 0 31 2 *", 1767225600) == 0 && lyn_cron_next("0 0 30 2 *", 1767225600) == 0, "A day that never comes");
        CHECK((double)(clock() - c) / CLOCKS_PER_SEC < 1, "is known at once");
        CHECK(!lyn_cron_valid("4294967297 * * * *") && !lyn_cron_valid("1/2147483647 * * * *") && !lyn_cron_valid("0-4294967300 * * * *") && !lyn_cron_valid("5- * * * *") && !lyn_cron_valid("5/ * * * *") && lyn_cron_valid("0001/9999 * * * *"), "Numbers that no field has");
        CHECK(lyn_cron_next("not a cron", 1767225600) == 0 && lyn_cron_next("", 1767225600) == 0 && lyn_cron_next("60 * * * *", 1767225600) == 0, "What can't be read has no next time");
        if (was) setenv("TZ", was, 1); else unsetenv("TZ");
        tzset();
        free(was);
    }

    /* Run now takes the lock against overlapping, and not the scheduler's turn in this minute */
    {
        LynSchedule sch;
        lyn_schedule_init(&sch);
        lyn_schedule_add(&sch, "a", "* * * * *");
        lyn_schedule_add(&sch, "a", "* * * * *");
        size_t at = 9;
        CHECK(lyn_schedule_take(&sch, 0) && !lyn_schedule_take(&sch, 0) && !lyn_schedule_take(&sch, 2), "One at a time");
        char *n = lyn_schedule_due(&sch, 1767225600, &at);
        CHECK(n && at == 1, "The scheduler leaves the one that runs, and takes the other one of the same name");
        free(n);
        CHECK(!lyn_schedule_due(&sch, 1767225601, &at), "Nothing else is due");
        lyn_schedule_release(&sch, 0);
        lyn_schedule_release(&sch, 2);
        n = lyn_schedule_due(&sch, 1767225602, &at);
        CHECK(n && at == 0, "After Run now the task still has its turn in this minute");
        free(n);
        lyn_schedule_release(&sch, 0);
        lyn_schedule_release(&sch, 1);
        CHECK(!lyn_schedule_due(&sch, 1767225603, &at) && lyn_schedule_take(&sch, 0), "Then not again, and Run now isn't refused for that");
        lyn_schedule_free(&sch);
    }

    /* Sent Mail, and the last run of a task */
    {
        LynApp *app = calloc(1, sizeof(LynApp));
        char root[PATH_MAX], p[PATH_MAX + 64];
        int status = 0;
        CHECK(getcwd(root, sizeof(root)) != NULL, "a folder");
        app->paths = calloc(1, sizeof(LynPaths));
        snprintf(app->paths->cache, sizeof(app->paths->cache), "%.3000s/build/activity-%ld", root, (long)getpid());
        app->env.vars = lyn_obj();
        lyn_schedule_init(&app->schedule);
        lyn_schedule_add(&app->schedule, "a", "* * * * *");
        snprintf(p, sizeof(p), "%s/mail.log", app->paths->cache);
        lyn_mkdir_p(app->paths->cache);
        lyn_mailer_init_log(&app->mailer, p);
        char on[PATH_MAX + 64];
        snprintf(on, sizeof(on), "%s/studio/on.json", app->paths->cache);
        app->env.is_prod = true;
        lyn_activity_renew(app);
        CHECK(access(on, F_OK) != 0, "Nobody uses Studio in production");
        app->env.is_prod = false;
        lyn_activity_renew(app);
        CHECK(access(on, F_OK) == 0 && !lyn_activity_run_start(app, 0), "Nor is a run written down by a program that isn't one of lync's commands");
        CHECK(lyn_mailer_send(&app->mailer, "a@example.com", "b@example.com", "Early", "x", false), "sent");
        LynVal *v = activity(app, "mail", "", &status);
        CHECK(lyn_arr_len(lyn_obj_get(v, "messages")) == 0, "A program that isn't one of lync's commands, such as a test, keeps no mail");
        lyn_free(v);
        lyn_activity_keep(app);
        CHECK(lyn_mailer_send(&app->mailer, "a@example.com", "b@example.com", "Hello", "<b>x</b>", true), "sent");
        v = activity(app, "mail", "", &status);
        char *id = lyn_strdup(lyn_obj_get_str(lyn_arr_get(lyn_obj_get(v, "messages"), 0), "id", ""));
        CHECK(lyn_arr_len(lyn_obj_get(v, "messages")) == 1 && strcmp(lyn_obj_get_str(v, "scope", ""), "shared") == 0, "one is kept");
        lyn_free(v);
        v = activity(app, "mail/message", id, &status);
        CHECK(status == 200 && strcmp(lyn_obj_get_str(v, "html", ""), "<b>x</b>") == 0 && lyn_obj_get(v, "text")->type == LYN_NULL, "HTML is under html");
        lyn_free(v);
        lyn_mailer_init_none(&app->mailer);
        lyn_activity_keep(app);
        CHECK(!lyn_mailer_send(&app->mailer, "a@example.com", "b@example.com", "Nowhere", "x", false), "no mailer");
        v = activity(app, "mail", "", &status);
        const LynVal *m = lyn_arr_get(lyn_obj_get(v, "messages"), 0);
        CHECK(strcmp(lyn_obj_get_str(m, "transport", ""), "none") == 0 && strcmp(lyn_obj_get_str(m, "status", ""), "failed") == 0, "without a mailer it failed");
        lyn_free(v);

        /* A lock that somebody holds delays a task for a moment only */
        LynRunMark *mark = lyn_activity_run_start(app, 0);
        CHECK(mark != NULL, "a run is marked");
        v = activity(app, "schedules", "", &status);
        const LynVal *t = lyn_arr_get(lyn_obj_get(v, "tasks"), 0);
        CHECK(lyn_obj_get_bool(t, "running", false) && lyn_obj_get(t, "lastRun")->type == LYN_NULL && lyn_obj_get(t, "nextRun")->type == LYN_NULL, "it runs, and as its function isn't there it has no next time");
        lyn_free(v);
        snprintf(p, sizeof(p), "%s/studio/schedule.lock", app->paths->cache);
        int fd = open(p, O_RDWR | O_CREAT, 0600);
        CHECK(fd >= 0 && flock(fd, LOCK_EX) == 0, "somebody has the lock");
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        lyn_activity_run_end(app, mark, 1, NULL);
        clock_gettime(CLOCK_MONOTONIC, &b);
        CHECK((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 < 3000, "the task isn't held up");
        close(fd);
        v = activity(app, "schedules", "", &status);
        t = lyn_arr_get(lyn_obj_get(v, "tasks"), 0);
        CHECK(!lyn_obj_get_bool(t, "running", true) && lyn_obj_get(t, "lastRun")->type == LYN_NULL, "that run isn't written down, and is over");
        lyn_free(v);
        lyn_activity_run_end(app, lyn_activity_run_start(app, 0), 2.5, "pwd=x");
        lyn_activity_run_end(app, NULL, 1, NULL);
        v = activity(app, "schedules", "", &status);
        t = lyn_obj_get(lyn_arr_get(lyn_obj_get(v, "tasks"), 0), "lastRun");
        CHECK(lyn_obj_get_double(t, "durationMs", 0) == 2.5 && strcmp(lyn_obj_get_str(t, "error", ""), "pwd=" M) == 0, "the next one is");
        lyn_free(v);
        /* Another program that writes its own run down on a busy computer */
        int ready[2];
        CHECK(pipe(ready) == 0, "a pipe");
        pid_t holder = fork();
        if (holder == 0) {
            struct timespec hold = {0, 200000000L};
            int l = open(p, O_RDWR);
            bool held = l >= 0 && flock(l, LOCK_EX) == 0 && write(ready[1], "1", 1) == 1;
            nanosleep(&hold, NULL);
            _exit(held ? 0 : 1);
        }
        char one_byte;
        CHECK(holder > 0 && read(ready[0], &one_byte, 1) == 1, "it has the lock");
        lyn_activity_run_end(app, lyn_activity_run_start(app, 0), 7.5, NULL);
        CHECK(waitpid(holder, &status, 0) == holder && status == 0, "for a moment");
        close(ready[0]);
        close(ready[1]);
        v = activity(app, "schedules", "", &status);
        t = lyn_obj_get(lyn_arr_get(lyn_obj_get(v, "tasks"), 0), "lastRun");
        CHECK(lyn_obj_get_double(t, "durationMs", 0) == 7.5, "the run is written down after it");
        lyn_free(v);
        /* One that this process runs, without a file that says so (its folder can't be used, or nothing is kept) */
        CHECK(lyn_schedule_take(&app->schedule, 0) && !lyn_schedule_take(&app->schedule, 0), "a task runs once at a time");
        v = activity(app, "schedules", "", &status);
        CHECK(lyn_obj_get_bool(lyn_arr_get(lyn_obj_get(v, "tasks"), 0), "running", false), "it is shown as running all the same");
        lyn_free(v);
        lyn_schedule_release(&app->schedule, 0);
        int one = lyn_activity_run_lock(app, 0), two = lyn_activity_run_lock(app, 0);
        CHECK(one >= 0 && two == -1, "one Run now at a time");
        close(one);
        v = activity(app, "mail/clear", "", &status);
        CHECK(lyn_obj_get_bool(v, "ok", false), "cleared");
        lyn_free(v);
        v = activity(app, "mail/message", id, &status);
        CHECK(status == 404, "and gone");
        lyn_free(v);
        free(id);
        lyn_mailer_free(&app->mailer);
        lyn_schedule_free(&app->schedule);
        char *argv[] = {"rm", "-r", app->paths->cache, NULL};
        pid_t pid = fork();
        if (pid == 0) { execvp("rm", argv); _exit(127); }
        waitpid(pid, &status, 0);
        app->paths->cache[0] = 0;
        CHECK(lyn_activity_run_lock(app, 0) == -2 && !lyn_activity_run_start(app, 0), "Without a cache folder there is no lock and no mark");
        lyn_free(app->env.vars);
        free(app->paths);
        free(app);
    }

    /* The address of a visitor, behind a proxy or not; one that isn't known is nobody's, and no proxy's */
    {
        static const char *const T[][4] = {
            {"203.0.113.5", "10.0.0.1", "", "203.0.113.5"}, {"127.0.0.1", "203.0.113.5, 10.0.0.2", "127.0.0.1, 10.0.0.2", "203.0.113.5"},
            {"127.0.0.1", NULL, "127.0.0.1", "127.0.0.1"}, {"", "127.0.0.1", "127.0.0.1", ""}, {NULL, NULL, "", ""}, {"", "203.0.113.5", "*", ""},
            {"127.0.0.1", "10.0.0.9, 10.0.0.2 ,, ", "127.0.0.1, 10.0.0.2, 10.0.0.9", "10.0.0.9"}, {"127.0.0.1", " , ", "127.0.0.1", "127.0.0.1"}, {"127.0.0.1", "1.1.1.1 , 203.0.113.5", "127.0.0.1", "203.0.113.5"}};
        static const char *const BY[][2] = {{"203.0.113.5", "203.0.113.5"}, {"203.0.113.5:4711", "203.0.113.5"}, {"::ffff:203.0.113.5", "203.0.113.5"}, {"2001:db8:1:2:3::9", "2001:db8:1:2::/64"}, {"[2001:db8:1:2::1]:80", "2001:db8:1:2::/64"},
            {"[2001:DB8:1:2::7]", "2001:db8:1:2::/64"}, {"fe80::1%en0", "fe80::/64"}, {"::1", "::/64"}, {"unknown", "unknown"}, {"", "?"}, {NULL, "?"}, {"[", "["}};
        for (size_t i = 0; i < sizeof(BY) / sizeof(*BY); i++) {
            char by[64];
            lyn_visitor_key(BY[i][0], by);
            CHECK(strcmp(by, BY[i][1]) == 0, by);
        }
        /* a visitor writes a long list himself: what the proxy added at its end counts */
        LynBuf many;
        lynbuf_init(&many);
        for (int i = 0; i < 200; i++) lynbuf_puts(&many, "198.51.100.1, ");
        lynbuf_puts(&many, "203.0.113.5");
        char *who = lyn_resolve_client_ip("127.0.0.1", many.data, "127.0.0.1");
        CHECK(strcmp(who, "203.0.113.5") == 0, who);
        free(who);
        lynbuf_free(&many);
        for (size_t i = 0; i < sizeof(T) / sizeof(*T); i++) {
            char *ip = lyn_resolve_client_ip(T[i][0], T[i][1], T[i][2]);
            CHECK(strcmp(ip, T[i][3]) == 0, ip);
            free(ip);
        }
    }

    /* A page that follows a table hears of what is written in it */
    {
        LynVal *seen = lyn_arr();
        LynDb *d = lyn_db_open(":memory:");
        lyn_free(lyn_db_query(d, "CREATE TABLE prices (id INTEGER PRIMARY KEY, n INTEGER)", NULL));
        lyn_db_set_hook(d, note_table, seen);
        lyn_free(lyn_db_query(d, "INSERT INTO prices VALUES (1, 2) ON CONFLICT(id) DO UPDATE SET n = excluded.n", NULL));
        lyn_free(lyn_db_query(d, "UPDATE prices SET n = 3", NULL));
        char *all = lyn_json_stringify(seen);
        CHECK(strcmp(all, "[\"prices\",\"prices\"]") == 0, all);
        free(all);
        lyn_db_close(d);
        lyn_free(seen);
    }

    /* Without its table a session isn't kept, the Admin Console's own sign-in excepted */
    {
        LynDb *d = lyn_db_open(":memory:");
        for (int console = 0; console < 2; console++) {
            LynSession one, two;
            lyn_session_init(&one, "app", "a secret of sixteen or more", false);
            lyn_session_use_store(&one, d);
            lyn_session_set(&one, console ? "_lyn_admin_mark" : "cart", lyn_str("kept"));
            char *header = lyn_session_cookie_header(&one);
            CHECK(header && strchr(header, '='), "a cookie goes out");
            char *value = lyn_strdup(strchr(header, '=') + 1);
            value[strcspn(value, ";")] = 0;
            lyn_session_init(&two, "app", "a secret of sixteen or more", false);
            lyn_session_use_store(&two, d);
            CHECK(lyn_session_load(&two, value) == (console == 1), console ? "the console's sign-in is found" : "another session isn't kept in memory");
            free(value); free(header);
            lyn_session_free(&one); lyn_session_free(&two);
        }
        lyn_db_close(d);
    }

    lyn_db_close(db);
    printf("PASS: %d/%d core & security checks passed!\n", g_pass, g_pass);
    return 0;
}
