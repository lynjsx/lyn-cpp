#ifndef LYN_PROJECT_H
#define LYN_PROJECT_H

#include "lyn_http.h"
#include "lyn_compiler.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

LynApp *lyn_app_load(const char *root_dir, LynVal **errors_out);
LynApp *lyn_app_broken(const char *root_dir, const LynVal *errors);
void    lyn_app_free(LynApp *app);
bool    lyn_app_build(const char *root_dir, LynVal **errors_out);
void    lyn_source_files(const char *dir, LynVal *out_paths);
void    lyn_c_helper_files(const char *dir, LynVal *out_paths);
bool    lyn_app_clear(const char *root_dir);          /* deletes .lyn-cache */
bool    lyn_app_scaffold_new(const char *target_dir, char *err, size_t cap);
/* The pages (routes: [{ path, component, file }]), the layout and the "not found" page of compiled .lyncpp files */
void    lyn_app_pages(const char *root, const LynVal *config, LynCompileResult *const *files, const char *const *paths, size_t n,
                      LynVal *routes, char **layout, char **notfound);
/* Studio's component graph: { components, contexts, problems }, read again from the files; config: lyn.json or NULL */
LynVal *lyn_app_graph(const char *root, const LynVal *config);

#ifdef __cplusplus
}
#endif

#endif /* LYN_PROJECT_H */
