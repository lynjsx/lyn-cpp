#ifndef LYN_CORE_H
#define LYN_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "lyn_lang.h"
#define LYN_C_VERSION LYN_VERSION

/* Recursive runtime lock guarding request execution / hot-reload shutdown */
void lyn_rt_lock(void);
void lyn_rt_unlock(void);

/* Framework version string */
void lyn_version_str(char *buf, size_t cap);

/* Pure C11 byte-level security checks (H-01, H-08, H-09, H-12) */
int lyn_html_needs_escape(const char *s, size_t len);
int lyn_has_crlf(const char *s, size_t len);
int lyn_redirect_is_safe(const char *url, size_t len, int allow_external);
int lyn_path_has_dotfile(const char *path, size_t len);

/* Exact integer-cent financial & payroll math helpers */
typedef struct {
    double processing_fee;
    double net_proceeds;
    double monthly_payment;
    double total_interest;
    double total_payable;
} LynAmortResult;

typedef struct {
    double regular_pay;
    double overtime_pay;
    double total_pay;
} LynPayrollResult;

void lyn_fmt_money_cents(int64_t cents, char *buf, size_t cap);
void lyn_amort_calc(double principal, double annual_rate_pct, int months,
                    double fee_pct, int is_flat, LynAmortResult *out);
void lyn_payroll_calc(double hours, double regular_cap, double hourly_rate,
                      LynPayrollResult *out);

#ifdef __cplusplus
}
#endif

#endif /* LYN_CORE_H */
