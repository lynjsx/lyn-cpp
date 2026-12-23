/* Where an exception was thrown: the file and the line of the app that a developer has to look at.
 *
 * An exception carries no address, and when it is caught its stack is gone. So the function that every `throw` calls
 * notes the stack here first, in development only. The addresses become lines with the tool that comes with the
 * compiler (atos on macOS, addr2line elsewhere), once an error is shown. */
#include "lyn_eval.h"
#include "lyn_runtime.h"
#include "lyn_compiler.h"
#include "lynpp_where.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <typeinfo>
#include <dlfcn.h>
#include <execinfo.h>

namespace {
struct Thrown { void *what; int n; void *at[48]; };
/* an exception can be thrown and caught while another one is on its way (a destructor) */
thread_local Thrown last[4];
thread_local unsigned turn;

/* The app's library, and not the server or a library of the system */
bool of_the_app(void *pc, Dl_info *in) {
    if (!dladdr(pc, in) || !in->dli_fname) return false;
    const char *base = strrchr(in->dli_fname, '/');
    return base && strncmp(base, "/app_", 5) == 0;
}
}

namespace lyn::rt {
/* "file\nline of it\n..." as the tool says it -> the first place in a file of the app */
static bool first_place(const char *said, const std::string &root, std::string *file, int *line) {
    for (const char *p = said; p && *p;) {
        const char *nl = strchr(p, '\n');
        std::string s(p, nl ? size_t(nl - p) : strlen(p));
        p = nl ? nl + 1 : nullptr;
        size_t from = s.find(root + "/");
        if (from == std::string::npos) continue;
        size_t colon = s.find(':', from + root.size());
        if (colon == std::string::npos) continue;
        int n = atoi(s.c_str() + colon + 1);
        std::string rel = s.substr(from + root.size() + 1, colon - from - root.size() - 1);
        if (n < 1 || rel.empty() || rel[0] == '.') continue; /* (.lyn-cache: a file that was made) */
        *file = rel;
        *line = n;
        return true;
    }
    return false;
}

bool where_thrown(const std::exception_ptr &e, const char *root, std::string *file, int *line) {
    if (!e || !root || !*root) return false;
    void *what;
    static_assert(sizeof(what) == sizeof(e), "an exception_ptr is one pointer, to what was thrown");
    memcpy(&what, &e, sizeof(what));
    const Thrown *t = nullptr;
    for (unsigned i = 1; i <= 4 && !t; i++) { /* the newest first: memory of an exception that is over is used again */
        const Thrown &x = last[(turn - i) % 4];
        if (x.what == what && x.n) t = &x;
    }
    if (!t) return false;
    std::string base, lib;
    char *argv[64];
    std::string words[48];
    int n = 0;
    for (int i = 0; i < t->n && n < 32; i++) {
        Dl_info in;
        void *pc = (char *)t->at[i] - 1; /* what is noted is where it goes on after the call */
        if (!of_the_app(pc, &in)) continue;
        if (lib.empty()) { char b[32]; lib = in.dli_fname; snprintf(b, sizeof(b), "%p", in.dli_fbase); base = b; }
        else if (lib != in.dli_fname) continue;
        char b[32];
#if defined(__APPLE__)
        snprintf(b, sizeof(b), "%p", pc);
#else
        snprintf(b, sizeof(b), "0x%lx", (unsigned long)((char *)pc - (char *)in.dli_fbase));
#endif
        words[n++] = b;
    }
    if (!n) return false;
    int k = 0;
#if defined(__APPLE__)
    for (const char *a : {"/usr/bin/atos", "-fullPath", "-i", "-o", lib.c_str(), "-l", base.c_str()}) argv[k++] = const_cast<char *>(a);
#else
    for (const char *a : {"addr2line", "-i", "-e", lib.c_str()}) argv[k++] = const_cast<char *>(a);
#endif
    for (int i = 0; i < n; i++) argv[k++] = words[i].data();
    argv[k] = nullptr;
    LynBuf said;
    lynbuf_init(&said);
    bool ok = lyn_run_cc(argv, &said) && first_place(said.data, root, file, line);
    lynbuf_free(&said);
    return ok;
}
}

extern "C" __attribute__((noreturn, visibility("default"))) void __cxa_throw(void *what, std::type_info *type, void (*drop)(void *)) {
    using Next = void (*)(void *, std::type_info *, void (*)(void *));
    static const Next next = reinterpret_cast<Next>(dlsym(RTLD_NEXT, "__cxa_throw"));
    const LynReqCtx *c = lyn_cur_rc();
    if (c && c->app && !lyn_env_is_prod(&c->app->env)) {
        Thrown &t = last[turn++ % 4];
        t.what = what;
        t.n = backtrace(t.at, 48);
    }
    if (next) next(what, type, drop);
    abort();
}
