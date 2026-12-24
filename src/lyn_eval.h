#ifndef LYN_EVAL_H
#define LYN_EVAL_H

#include "lyn_val.h"
#include "lyn_html.h"
#include "lyn_db.h"
#include "lyn_auth.h"
#include "lyn_batteries.h"
#include "lyn_compiler.h"
#include <pthread.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LynApp    LynApp;
typedef struct LynReqCtx LynReqCtx;

/* Native compiled C11 function signatures inside loaded app .dylib/.so */
typedef char   *(*LynCompFn)(LynReqCtx *rc, const LynVal *props, const char *children_html);
typedef LynVal *(*LynRpcFn)(LynReqCtx *rc, const LynVal *args);
typedef LynVal *(*LynEndpointFn)(LynReqCtx *rc);
typedef void    (*LynInitFn)(LynApp *app);
typedef LynVal *(*LynJobFn)(LynReqCtx *rc, const LynVal *payload, int64_t job_id, const char *lease);
typedef void    (*LynModuleRegisterFn)(LynApp *app);
typedef LynVal *(*LynAdminRun)(const LynVal *args);
typedef struct { LynAdminRun run; LynVal *(*run_with)(void *with, const LynVal *args); void *with; void (*drop)(void *with); } LynAdminCall;

typedef struct {
    char *name;
    void *fn;
} LynNativeSym;

/* Where the parts of a project are (docs/project-structure.md); every path is absolute. From lyn.json's keys, with
 * the standard defaults (ui/pages, ui/components, public, .lyn-cache, database/migrations) and the folders of older
 * projects (bootstrap.c, migrations/, data/, src/pages) still read. */
#define LYN_MAX_SOURCES 16
typedef struct {
    char   root[4096];
    char   sources[LYN_MAX_SOURCES][4096];
    size_t nsources;           /* 0: lyn.json names none, so every folder of the project counts */
    char   pages[4096];        /* "" when lyn.json says "pages": false */
    char   components[4096];
    char   public_dir[4096];
    char   cache[4096];
    char   migrations[4096];
    char   bootstrap[4096];    /* "" when there is none */
    char   database[4096];     /* "" for one in memory */
    char   storage[4096];      /* uploaded files */
    char   file_cache[4096];   /* CACHE_DRIVER=file */
    char   mail_log[4096];     /* MAIL_DRIVER=log */
    char   navigation[8];      /* "spa" or "mpa" */
    char   ext[12];            /* what a new source file ends in: LYN_EXT or LYN_EXT_SHORT */
    int    port;
} LynPaths;

/* Shared application runtime */
struct LynApp {
    char           *root_dir;
    LynVal         *config;       /* parsed lyn.json */
    LynPaths       *paths;        /* where pages, components, public files, migrations ... are */
    char            sdk[4096 + 32]; /* where the C++ compiler finds the headers of Lyn */
    LynVal         *last_compile; /* {durationMs, compiledFiles, totalFiles, time, timestamp}, for Studio */
    pthread_mutex_t mu;           /* profiler_reqs */
    LynEnv          env;
    LynDb          *db;
    LynPermissions *perms;
    LynRateLimiter  rl;
    LynCache        cache;
    LynDisk         disk;
    LynMailer       mailer;
    LynLive         live;
    LynQueue        queue;
    LynSchedule     schedule;
    LynLife        *life;         /* what the worker of `serve` tells its parent, or NULL */
    LynReplayCache  replay;
    bool            keeps_activity; /* lyn_activity_keep: this process is one of lync's own commands */

    /* Compiled native C11 shared library bundle */
    void           *native_dl;
    LynNativeSym   *comp_syms;
    size_t          comp_sym_count;
    LynNativeSym   *rpc_syms;
    size_t          rpc_sym_count;
    LynNativeSym   *ep_syms;
    size_t          ep_sym_count;
    LynNativeSym   *job_syms;
    size_t          job_sym_count;
    LynNativeSym   *init_syms;
    size_t          init_sym_count;

    /* Compiled registries */
    LynVal         *components;   /* CompName -> component metadata object */
    LynVal         *comp_js;      /* CompName -> { js, needs_blocks, needs_context, needs_server, needs_live, needs_call } */
    LynCompileResult **files;
    size_t          file_count;
    LynVal         *functions;    /* fnName -> function metadata */
    LynVal         *rpc;          /* wireName -> fnName */
    LynVal         *jobs;         /* jobType -> fnName */
    LynVal         *routes;       /* array of { path, component, file } */
    LynVal         *endpoints;    /* array of { method, path, fn, annotations, file } */
    LynVal         *admin_items;  /* auto-discovered @Admin views */
    LynVal         *admin_groups; /* admin_group(): its name in small letters -> {name, icon, order, description} */
    LynVal         *admin_own;    /* admin_register(): array of {id, title, params, ...}, and what runs, in the same order */
    LynAdminCall   *admin_runs;
    LynVal         *permission_uses; /* array of {key, kind, tag, component, file, line}, for Access Control */
    LynVal         *services;     /* auto-discovered @Service endpoints */
    char           *layout_comp;
    char           *notfound_comp;
    char           *error_page;   /* an app that doesn't compile: the page that says why, for the developer */
    char           *error_text;   /* the same as text, for code that asks */
    char            code_version[17];
    LynVal         *profiler_reqs;
};

void  lyn_app_register_comp(LynApp *app, const char *name, LynCompFn fn);
void  lyn_app_register_rpc(LynApp *app, const char *name, LynRpcFn fn);
void  lyn_app_register_endpoint(LynApp *app, const char *name, LynEndpointFn fn);
void  lyn_app_register_job(LynApp *app, const char *name, LynJobFn fn);
void  lyn_app_register_init(LynApp *app, const char *name, LynInitFn fn);

LynCompFn     lyn_app_find_comp(const LynApp *app, const char *name);
LynRpcFn      lyn_app_find_rpc(const LynApp *app, const char *name);
LynEndpointFn lyn_app_find_endpoint(const LynApp *app, const char *name);
LynJobFn      lyn_app_find_job(const LynApp *app, const char *name);

/* Per-request execution context */
struct LynReqCtx {
    LynApp     *app;
    LynPage     page;
    LynSession  session;
    LynContext  ctx;
    LynVal     *req;          /* { method, path, query, params, headers, cookies, body, raw_body, files, ip } */
    LynVal     *user;         /* authenticated user object or NULL */
    int64_t     live_from;    /* the number of the newest live event when the request came */
    int         island_seq;
    bool        needs_lyn;
    bool        needs_blocks;
    bool        needs_context;
    bool        needs_server;
    bool        needs_live;
    bool        needs_call;
    LynVal     *used_comps;   /* CompName -> js string */
    int         depth;
    bool        too_deep;
    bool        dev;
    LynVal     *route_info;   /* for Studio's profiler: {kind, pattern, handler, params} of what answers */
    int         retry_after;
    int         err_status;
    char        err_msg[512];
    char        err_what[600];  /* for Studio: the exception behind "Server error", "std::runtime_error: No ink" */
    bool        err_unexpected; /* err_what isn't meant for visitors: only the developer sees it (lyn_http_sees_errors) */
    char        err_file[512]; /* where it was thrown, when that is known: a file of the app, without the app's folder */
    int         err_line;
    LynVal     *err_fields;   /* {field: [message]} of lyn_throw_invalid, or NULL */

    /* Request-scoped pool (auto-freed in lyn_req_free) */
    LynVal    **pool_vals;
    size_t      pool_val_len;
    size_t      pool_val_cap;
    char      **pool_strs;
    size_t      pool_str_len;
    size_t      pool_str_cap;

    bool        inline_js;    /* the runtime's scripts stand in the page itself (Studio's demos: a frame without an address) */
};

void    lyn_req_init(LynReqCtx *rc, LynApp *app, LynVal *req_obj);
void    lyn_req_free(LynReqCtx *rc);

/* Who calls: the browser (/_lyn/rpc: only functions it may call, their guards, the types of the values), the Admin
 * Console (any function; the console has checked the guards and the values already) or the server itself */
enum { LYN_CALL_BROWSER = 1, LYN_CALL_ADMIN, LYN_CALL_SERVER };

LynVal *lyn_call_function(LynReqCtx *rc, const char *fn_name, const LynVal *args,
                          int from, int *http_status_out, char *err_buf, size_t err_cap);
LynVal *lyn_eval_function(LynReqCtx *rc, const char *fn_name, const LynVal *args,
                          bool is_rpc, int *http_status_out, char *err_buf, size_t err_cap);
LynVal *lyn_eval_endpoint(LynReqCtx *rc, const LynVal *ep_ast, int *status, char *err, size_t cap);
LynVal *lyn_run_job(LynReqCtx *rc, const LynVal *job, char *err, size_t cap);

int     lyn_guard(LynReqCtx *rc, const LynVal *annotations, const char *what, char *err, size_t cap);
bool    lyn_req_can(LynReqCtx *rc, const char *perm);
bool    lyn_req_login(LynReqCtx *rc, const LynVal *user);
void    lyn_req_logout(LynReqCtx *rc);
/* The account's row now, without looking at the session; NULL when it is gone or there is no table. mark: tells one
 * stored password from another */
LynVal *lyn_account_row(LynApp *app, const LynVal *id, char mark[17]);
/* The table with the accounts, for the Admin Console and Studio: "auth" in lyn.json, else a table users or members.
 * LYN_ACCOUNTS_UNKNOWN: the database can't be read, which isn't the same as an app without accounts */
enum { LYN_ACCOUNTS_UNKNOWN = -1, LYN_ACCOUNTS_NONE, LYN_ACCOUNTS_THERE };
int     lyn_app_accounts(const LynApp *app, char out[97]);
bool    lyn_app_accounts_table(const LynApp *app, char out[97]);

char   *lyn_app_css_version(const LynApp *app);
char   *lyn_render_component(LynReqCtx *rc, const char *comp_name, const LynVal *props, const char *children_html);
char   *lyn_render_page(LynReqCtx *rc, const char *comp_name, const LynVal *props, const char *children_html);
/* "navigation": "spa" in lyn.json; without the key every link loads a whole page */
bool    lyn_app_is_spa(const LynApp *app);
char   *lyn_render_document(LynReqCtx *rc, const char *body_html);

#ifdef __cplusplus
}
#endif

#endif /* LYN_EVAL_H */
