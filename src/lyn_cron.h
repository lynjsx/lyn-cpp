#ifndef LYN_CRON_H
#define LYN_CRON_H

#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

bool lyn_cron_matches(const char *expr, const struct tm *t);
bool lyn_cron_valid(const char *expr); /* the five fields are written right */

#ifdef __cplusplus
}
#endif

#endif
