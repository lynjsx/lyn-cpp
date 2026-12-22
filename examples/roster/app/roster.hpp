#pragma once
#include <lyn/lyn.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace roster {

/* ---- people and departments ---- */

struct Department {
    int64_t     id = 0;
    std::string code, name, color;
    int64_t     min_daily_staff = 2;
    double      weekly_budget = 0;
};
LYN_JSON(Department, id, code, name, color, min_daily_staff, weekly_budget);

struct Employee {
    int64_t     id = 0, department_id = 0;
    std::string name, email, role, title;
    double      hourly_rate = 0;
    int64_t     max_hours_week = 40;
    std::string skills;  // ACLS,Triage
    int         active = 1;

    bool plans() const { return role == "manager" || role == "lead"; }
};
LYN_JSON(Employee, id, department_id, name, email, role, title, hourly_rate, max_hours_week, skills, active);

/* An employee with the hours of one week */
struct WeekEmployee : Employee {
    std::string              dept_code, dept_name, dept_color;
    double                   week_hours = 0, overtime_hours = 0, week_cost = 0;
    int64_t                  util_pct = 0, bar_pct = 0;
    std::vector<std::string> off_dates;
};
LYN_JSON(WeekEmployee, id, department_id, name, email, role, title, hourly_rate, max_hours_week, skills, active,
         dept_code, dept_name, dept_color, week_hours, overtime_hours, week_cost, util_pct, bar_pct, off_dates);

/* A card on the staff page */
struct StaffMember {
    int64_t                  id = 0, department_id = 0;
    std::string              name, email, role, title;
    double                   hourly_rate = 0;
    int64_t                  max_hours_week = 40;
    std::string              skills;
    bool                     active = true;
    std::string              dept_code, dept_color, initials, rateFormatted;
    double                   week_hours = 0;
    int64_t                  util_pct = 0, bar_pct = 0;
    std::vector<std::string> skill_list;
};
LYN_JSON(StaffMember, id, department_id, name, email, role, title, hourly_rate, max_hours_week, skills, active,
         dept_code, dept_color, initials, rateFormatted, week_hours, util_pct, bar_pct, skill_list);

struct Directory {
    std::string              weekLabel;
    std::vector<Department>  departments;
    std::vector<StaffMember> employees;
};
LYN_JSON(Directory, weekLabel, departments, employees);

/* What the form of an employee sends; id 0 is a new one */
struct EmployeeForm {
    int64_t     id = 0;
    std::string name, email;
    int64_t     department_id = 1;
    std::string role = "staff", title;
    double      hourly_rate = 32;
    int64_t     max_hours_week = 40;
    std::string skills;
};
LYN_JSON(EmployeeForm, id, name, email, department_id, role, title, hourly_rate, max_hours_week, skills);

struct SavedEmployee { int64_t id = 0; };
LYN_JSON(SavedEmployee, id);

/* ---- the week ---- */

struct Shift {
    int64_t     id = 0, employee_id = 0, department_id = 0;  // employee_id 0: an open shift
    std::string work_date, start_time, end_time;
    int64_t     break_mins = 30;
    std::string shift_type, status, notes, dept_code, dept_color;
    double      hours = 0;
};
LYN_JSON(Shift, id, employee_id, department_id, work_date, start_time, end_time, break_mins, shift_type, status,
         notes, dept_code, dept_color, hours);

/* What the form of a shift sends; id 0 is a new one */
struct ShiftForm {
    int64_t     id = 0, employee_id = 0, department_id = 1;
    std::string work_date, start_time = "08:00", end_time = "16:30";
    int64_t     break_mins = 30;
    std::string shift_type = "morning", status = "draft", notes;
};
LYN_JSON(ShiftForm, id, employee_id, department_id, work_date, start_time, end_time, break_mins, shift_type, status, notes);

struct Day {
    std::string date, dow, dayNum, label;
    bool        isWeekend = false, isToday = false;
    std::string holiday;
    int64_t     assignedCount = 0, openCount = 0;
};
LYN_JSON(Day, date, dow, dayNum, label, isWeekend, isToday, holiday, assignedCount, openCount);

struct Summary {
    double      hours = 0, overtime = 0, cost = 0;
    std::string costFormatted;
    int64_t     open = 0, draft = 0, published = 0, assigned = 0;
};
LYN_JSON(Summary, hours, overtime, cost, costFormatted, open, draft, published, assigned);

struct Week {
    std::string               week, weekLabel;
    int                       year = 0;
    std::string               prevWeek, nextWeek;
    std::vector<Day>          days;
    std::vector<Department>   departments;
    std::vector<WeekEmployee> employees;
    std::vector<Shift>        shifts;
    Summary                   summary;
};
LYN_JSON(Week, week, weekLabel, year, prevWeek, nextWeek, days, departments, employees, shifts, summary);

/* hard: the shift can't be. warnings: it can, but somebody should know. */
struct Conflicts {
    std::vector<std::string> hard, warnings;
    double                   hours = 0;
};
LYN_JSON(Conflicts, hard, warnings, hours);

struct SavedShift {
    int64_t                  id = 0;
    std::vector<std::string> warnings;
};
LYN_JSON(SavedShift, id, warnings);

struct CopiedWeek { int64_t copied = 0, skipped = 0; };
LYN_JSON(CopiedWeek, copied, skipped);

struct Holiday { std::string date, localName, name; };
LYN_JSON(Holiday, date, localName, name);

/* ---- swaps and time off ---- */

struct Swap {
    int64_t     id = 0, shift_id = 0;
    std::string reason, status, reviewed_by, shift_date, shift_time, dept_code, dept_color, requester_name, target_name;
};
LYN_JSON(Swap, id, shift_id, reason, status, reviewed_by, shift_date, shift_time, dept_code, dept_color, requester_name, target_name);

struct TimeOff {
    int64_t     id = 0;
    std::string start_date, end_date, type, reason, status, reviewed_by, employee_name;
};
LYN_JSON(TimeOff, id, start_date, end_date, type, reason, status, reviewed_by, employee_name);

struct ShiftChoice { int64_t id = 0; std::string label; };
LYN_JSON(ShiftChoice, id, label);

struct Colleague { int64_t id = 0; std::string name, title; };
LYN_JSON(Colleague, id, name, title);

struct Requests {
    std::vector<Swap>        swaps;
    std::vector<TimeOff>     timeOff;
    std::vector<ShiftChoice> myShifts;
    std::vector<Colleague>   employees;
    int64_t                  pendingCount = 0;
};
LYN_JSON(Requests, swaps, timeOff, myShifts, employees, pendingCount);

/* ---- budget and payroll ---- */

struct DepartmentBudget : Department {
    double      hours = 0, cost = 0;
    std::string costFormatted, budgetFormatted;
    int64_t     pct = 0, bar_pct = 0;
};
LYN_JSON(DepartmentBudget, id, code, name, color, min_daily_staff, weekly_budget, hours, cost, costFormatted,
         budgetFormatted, pct, bar_pct);

struct Overtime {
    std::string name, dept_code;
    double      hours = 0;
    int64_t     cap = 40;
    double      overtime = 0;
    std::string costFormatted;
};
LYN_JSON(Overtime, name, dept_code, hours, cap, overtime, costFormatted);

struct AuditEntry { int64_t id = 0; std::string actor, summary, time; };
LYN_JSON(AuditEntry, id, actor, summary, time);

struct JobEntry {
    int64_t     jobId = 0;
    std::string name, status;
    int64_t     progress = 0;
    std::string message;
};
LYN_JSON(JobEntry, jobId, name, status, progress, message);

struct Analytics {
    std::string                   week, weekLabel, prevWeek, nextWeek;
    Summary                       summary;
    std::vector<DepartmentBudget> departments;
    std::vector<Overtime>         overtimeList;
    std::vector<AuditEntry>       audit;
    std::vector<JobEntry>         jobs;
};
LYN_JSON(Analytics, week, weekLabel, prevWeek, nextWeek, summary, departments, overtimeList, audit, jobs);

struct QueuedJob { int64_t jobId = 0; };
LYN_JSON(QueuedJob, jobId);

struct Processed { int64_t processed = 0; };
LYN_JSON(Processed, processed);

struct PayrollExport { std::string week, storagePath, downloadUrl, summary; };
LYN_JSON(PayrollExport, week, storagePath, downloadUrl, summary);

struct AutoSchedule {
    std::string              week;
    int64_t                  assigned = 0, unfilled = 0;
    std::string              summary;
    std::vector<std::string> details;
};
LYN_JSON(AutoSchedule, week, assigned, unfilled, summary, details);

/* ================= What the app can do. What a visitor does wrong throws lyn::RpcError. ================= */

std::optional<Employee> current_user();
std::vector<Employee>   accounts();
Employee                sign_in(const std::string& email, const std::string& password);
Employee                sign_in_as(int64_t employee_id);
void                    sign_out();

Week                 week(const std::string& date);
std::vector<Holiday> holidays(int year, const std::string& country);
Conflicts            conflicts(const ShiftForm& shift);
SavedShift           store_shift(const ShiftForm& shift);
void                 remove_shift(int64_t shift_id);
int64_t              publish(const std::string& date);
CopiedWeek           copy_week_before(const std::string& date);
void                 claim(int64_t shift_id);

Requests requests();
int64_t  pending_requests();
void     ask_swap(int64_t shift_id, int64_t target_id, const std::string& reason);
void     decide_swap(int64_t swap_id, const std::string& decision);
void     ask_time_off(const std::string& from, const std::string& to, const std::string& type, const std::string& reason);
void     decide_time_off(int64_t time_off_id, const std::string& decision);

Directory directory();
int64_t   store_employee(const EmployeeForm& form);
bool      switch_employee(int64_t employee_id);  // gives whether the employee is active now

Analytics     analytics(const std::string& date);
QueuedJob     queue_week_job(const std::string& type, const std::string& date);
AutoSchedule  auto_schedule(const lyn::Job& job);
PayrollExport export_payroll(const lyn::Job& job);

}  // namespace roster
