#ifndef LYN_COMPILER_H
#define LYN_COMPILER_H

#include "lyn_val.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    LynVal *ast;       /* { file, namespace, components[], functions[], endpoints[], inits[], jobs[], scheduled[], permissions[], permissionUses[], admin[] } */
    char   *c_src;     /* generated C++20 source */
    char   *js_src;    /* generated reactive JS (empty for static-only files) */
    bool    ok;
    LynVal *errors;    /* array of { file, line, col, code, message } */
} LynCompileResult;

/* One file alone: what is in other files isn't known, so unknown names are no error */
LynCompileResult *lyn_compile_source(const char *source, const char *filename);
LynCompileResult *lyn_compile_file(const char *filepath);
void              lyn_compile_free(LynCompileResult *res);

/* All .lyncpp files of an app together: names, permissions and who calls what are checked across them. sources may be
 * NULL (read from disk); helpers: the .cpp files of the app, for the permissions its roles get. */
LynCompileResult **lyn_compile_files(const char *root, const char *const *paths, const char *const *sources, size_t n,
                                     const char *const *helpers, size_t nh);

/* source with the namespace of its first component called ns ("app::components"); one without a namespace gets it. To
 * free; NULL with why in err. */
char *lyn_move_to_namespace(const char *source, const char *filename, const char *ns, char *err, size_t cap);

/* Start the C++ compiler without a shell; captures stdout/stderr in out */
const char *lyn_cc_bin(void);
bool        lyn_run_cc(char *const argv[], LynBuf *out);
void        lyn_run_ccs(char *const *const *argvs, size_t n, int at_once, LynBuf *outs, bool *oks); /* several, at_once at a time */
void        lyn_cc_file_limit(long long bytes); /* the compiler may write files up to this size, also where this process may not (0: as this process) */
void        lyn_cc_reads_only(const char *dir); /* the compiler reads dir, the system's folders and its own (NULL: as this process) */
char       *lyn_cc_name(const char *sym);   /* the name in C++ of a name in a library; to free */
bool        lyn_cc_errors(const char *said, LynVal *errors);

#ifdef __cplusplus
}
#endif

#endif /* LYN_COMPILER_H */
