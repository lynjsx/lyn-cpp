#include "roster.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <ctime>
#include <format>
#include <limits>

namespace Db = lyn::Db;
namespace Date = lyn::Date;
using lyn::RpcError;

namespace roster {

/* ================= Days and hours ================= */

static constexpr int MINUTES_A_DAY = 24 * 60;

static std::chrono::sys_days to_day(const std::string& date) {
    const auto parts = lyn::split(date, "-");
    if (parts.size() != 3) return {};
    return std::chrono::year(static_cast<int>(lyn::toInt(parts[0]))) / static_cast<int>(lyn::toInt(parts[1])) /
           static_cast<int>(lyn::toInt(parts[2]));
}

/* The Monday of the week of a date; of this week when that is no date */
static std::string monday_of(const std::string& date) {
    return Date::monday(Date::addDays(date, 0));
}

static std::string week_label(const std::string& monday) {
    const std::chrono::year_month_day from = to_day(monday), to = to_day(Date::addDays(monday, 6));
    const bool one_month = from.month() == to.month();
    return std::format("{:%b %d}", from) + " – " + (one_month ? std::format("{:%d, %Y}", to) : std::format("{:%b %d, %Y}", to));
}

/* 07:30 is 450 */
static int minutes(const std::string& time) {
    const auto parts = lyn::split(time, ":");
    if (parts.size() < 2) return 0;
    return std::clamp(static_cast<int>(lyn::toInt(parts[0])), 0, 23) * 60 + std::clamp(static_cast<int>(lyn::toInt(parts[1])), 0, 59);
}

/* Minutes from start to end; a shift that ends before it starts goes on until the next day */
static int length(const std::string& start, const std::string& end) {
    const int worked = minutes(end) - minutes(start);
    return worked > 0 ? worked : worked + MINUTES_A_DAY;
}

static double round1(double x) { return std::floor(x * 10 + 0.5) / 10; }
static double round2(double x) { return std::floor(x * 100 + 0.5) / 100; }
static int64_t percent(double part, double whole) { return whole > 0 ? std::llround(part / whole * 100) : 0; }

static double paid_hours(const std::string& start, const std::string& end, int64_t break_mins) {
    const int64_t worked = length(start, end) - std::max<int64_t>(break_mins, 0);
    return round2(static_cast<double>(std::max<int64_t>(worked, 0)) / 60);
}

/* From when to when somebody works, in minutes since 1970 */
struct Span { int64_t from, to; };
static Span span_of(const std::string& date, const std::string& start, const std::string& end) {
    const int64_t from = int64_t{to_day(date).time_since_epoch().count()} * MINUTES_A_DAY + minutes(start);
    return {from, from + length(start, end)};
}

/* Dec 19, 08:15 */
static std::string clock_text(int64_t seconds) {
    const auto time = static_cast<std::time_t>(seconds);
    std::tm    local{};
    localtime_r(&time, &local);
    std::array<char, 32> text{};
    return {text.data(), std::strftime(text.data(), text.size(), "%b %d, %H:%M", &local)};
}

/* ================= The first start: tables, demo data, rights ================= */

static const std::string SCHEMA = R"(
CREATE TABLE IF NOT EXISTS departments (
  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, name TEXT NOT NULL,
  color TEXT NOT NULL DEFAULT '#3b82f6', min_daily_staff INTEGER NOT NULL DEFAULT 2, weekly_budget REAL NOT NULL DEFAULT 4500.0);
CREATE TABLE IF NOT EXISTS employees (
  id INTEGER PRIMARY KEY AUTOINCREMENT, department_id INTEGER NOT NULL, name TEXT NOT NULL,
  email TEXT UNIQUE NOT NULL, password_hash TEXT NOT NULL, role TEXT NOT NULL DEFAULT 'staff',
  title TEXT NOT NULL DEFAULT '', hourly_rate REAL NOT NULL DEFAULT 28.0, max_hours_week INTEGER NOT NULL DEFAULT 40,
  skills TEXT NOT NULL DEFAULT '', active INTEGER NOT NULL DEFAULT 1);
CREATE TABLE IF NOT EXISTS shifts (
  id INTEGER PRIMARY KEY AUTOINCREMENT, employee_id INTEGER, department_id INTEGER NOT NULL,
  work_date TEXT NOT NULL, start_time TEXT NOT NULL, end_time TEXT NOT NULL,
  break_mins INTEGER NOT NULL DEFAULT 30, shift_type TEXT NOT NULL DEFAULT 'morning',
  status TEXT NOT NULL DEFAULT 'draft', notes TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS swap_requests (
  id INTEGER PRIMARY KEY AUTOINCREMENT, shift_id INTEGER NOT NULL, requester_id INTEGER NOT NULL,
  target_employee_id INTEGER, reason TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT 'pending',
  reviewed_by TEXT, created_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS time_off (
  id INTEGER PRIMARY KEY AUTOINCREMENT, employee_id INTEGER NOT NULL, start_date TEXT NOT NULL,
  end_date TEXT NOT NULL, type TEXT NOT NULL DEFAULT 'pto', reason TEXT NOT NULL DEFAULT '',
  status TEXT NOT NULL DEFAULT 'pending', reviewed_by TEXT, created_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS audit_logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT, actor_name TEXT NOT NULL, action TEXT NOT NULL,
  summary TEXT NOT NULL, created_at INTEGER NOT NULL);
)";

static const std::string INSERT_SHIFT =
    "INSERT INTO shifts (employee_id,department_id,work_date,start_time,end_time,break_mins,shift_type,status,notes) "
    "VALUES (?,?,?,?,?,?,?,?,?)";
static const std::string INSERT_EMPLOYEE =
    "INSERT INTO employees (department_id,name,email,password_hash,role,title,hourly_rate,max_hours_week,skills,active) "
    "VALUES (?,?,?,?,?,?,?,?,?,1)";
static const std::string INSERT_TIME_OFF =
    "INSERT INTO time_off (employee_id,start_date,end_date,type,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,?,?,?,?)";
static const std::string INSERT_SWAP =
    "INSERT INTO swap_requests (shift_id,requester_id,target_employee_id,reason,status,reviewed_by,created_at) "
    "VALUES (?,?,?,?,'pending',NULL,?)";

/* A number of another row, or NULL */
static lyn::Json id_or_null(int64_t id) { return id > 0 ? lyn::Json(id) : lyn::Json(); }

static void audit(const std::string& actor, const std::string& action, const std::string& summary) {
    Db::exec("INSERT INTO audit_logs (actor_name,action,summary,created_at) VALUES (?,?,?,?)", {actor, action, summary, Date::now()});
}

/* In an empty database every table counts from 1: a department, an employee or a shift here has its place in the list as id */
static void seed_people() {
    const std::vector<Department> departments = {
        {1, "ER", "Emergency Care", "#ef4444", 3, 6200},
        {2, "ICU", "Intensive Care", "#6366f1", 2, 5400},
        {3, "DESK", "Front Desk & Intake", "#0ea5e9", 2, 3200},
        {4, "PHARM", "Pharmacy", "#10b981", 2, 4400},
        {5, "OPS", "Logistics & Dispatch", "#f59e0b", 1, 2800},
    };
    for (const Department& d : departments)
        Db::exec("INSERT INTO departments (id,code,name,color,min_daily_staff,weekly_budget) VALUES (?,?,?,?,?,?)",
                 {d.id, d.code, d.name, d.color, d.min_daily_staff, d.weekly_budget});

    const std::vector<Employee> staff = {
        {1, 1, "Elena Vance", "elena@shiftgrid.io", "manager", "Operations Manager", 48, 40, "ACLS,Triage,Scheduling"},
        {2, 1, "Marcus Reyes", "marcus@shiftgrid.io", "lead", "Charge Nurse", 42, 40, "ACLS,Trauma,PALS"},
        {3, 1, "Priya Nair", "priya@shiftgrid.io", "staff", "ER RN", 36, 36, "ACLS,Triage"},
        {4, 1, "Devon Brooks", "devon@shiftgrid.io", "staff", "ER Paramedic", 31, 40, "BLS,Trauma"},
        {5, 2, "Hannah Lind", "hannah@shiftgrid.io", "lead", "ICU Lead RN", 44, 40, "CCRN,Ventilator,ACLS"},
        {6, 2, "Kenji Sato", "kenji@shiftgrid.io", "staff", "Critical Care RN", 39, 36, "CCRN,ACLS"},
        {7, 2, "Sofia Morales", "sofia@shiftgrid.io", "staff", "Respiratory Therapist", 35, 40, "Ventilator,BLS"},
        {8, 3, "Liam O'Connor", "liam@shiftgrid.io", "staff", "Intake Coordinator", 24, 40, "Bilingual,EHR"},
        {9, 3, "Amara Okafor", "amara@shiftgrid.io", "staff", "Patient Access Lead", 27, 40, "EHR,Insurance"},
        {10, 4, "Claire Chen", "claire@shiftgrid.io", "lead", "Clinical Pharmacist", 56, 40, "PharmD,Compounding"},
        {11, 4, "Mateo Silva", "mateo@shiftgrid.io", "staff", "Pharmacy Tech", 26, 40, "CPhT,Inventory"},
        {12, 5, "Noah Keller", "noah@shiftgrid.io", "staff", "Supply Dispatcher", 25, 40, "ColdChain,Forklift"},
    };
    const std::string password = lyn::Auth::hash("demo1234");
    for (const Employee& e : staff)
        Db::exec(INSERT_EMPLOYEE, {e.department_id, e.name, e.email, password, e.role, e.title, e.hourly_rate, e.max_hours_week, e.skills});
}

static void seed_shifts(const std::string& monday) {
    struct Plan {
        int         employee, department, day;  // employee 0: open; day 0: Monday
        std::string start, end, type, status, notes;
    };
    const std::vector<Plan> plans = {
        {1, 1, 0, "07:00", "15:30", "morning", "published", "Ops review"},
        {1, 1, 1, "07:00", "15:30", "morning", "published", ""},
        {1, 1, 2, "08:00", "16:30", "morning", "published", ""},
        {1, 1, 3, "07:00", "15:30", "morning", "draft", ""},
        {2, 1, 0, "07:00", "19:30", "morning", "published", "12h Trauma"},
        {2, 1, 1, "07:00", "19:30", "morning", "published", "12h Trauma"},
        {2, 1, 2, "07:00", "19:30", "morning", "published", ""},
        {2, 1, 4, "07:00", "15:30", "morning", "draft", "Overtime alert"},
        {3, 1, 0, "15:00", "23:30", "afternoon", "published", ""},
        {3, 1, 1, "15:00", "23:30", "afternoon", "published", ""},
        {3, 1, 3, "15:00", "23:30", "afternoon", "published", ""},
        {3, 1, 5, "07:00", "15:30", "morning", "draft", ""},
        {4, 1, 0, "23:00", "07:30", "night", "published", "Night ER"},
        {4, 1, 2, "23:00", "07:30", "night", "published", "Night ER"},
        {4, 1, 4, "23:00", "07:30", "night", "draft", "Night ER"},
        {5, 2, 0, "07:00", "19:30", "morning", "published", "ICU Lead"},
        {5, 2, 2, "07:00", "19:30", "morning", "published", ""},
        {5, 2, 4, "07:00", "19:30", "morning", "draft", ""},
        {6, 2, 1, "19:00", "07:30", "night", "published", "ICU Night"},
        {6, 2, 3, "19:00", "07:30", "night", "published", "ICU Night"},
        {6, 2, 5, "19:00", "07:30", "night", "draft", ""},
        {7, 2, 0, "08:00", "16:30", "morning", "published", "Vent rounds"},
        {7, 2, 2, "08:00", "16:30", "morning", "published", ""},
        {7, 2, 3, "08:00", "16:30", "morning", "draft", ""},
        {8, 3, 0, "07:00", "15:30", "morning", "published", ""},
        {8, 3, 1, "07:00", "15:30", "morning", "published", ""},
        {8, 3, 2, "07:00", "15:30", "morning", "published", ""},
        {9, 3, 1, "13:00", "21:30", "afternoon", "published", ""},
        {9, 3, 3, "07:00", "15:30", "morning", "draft", ""},
        {9, 3, 4, "07:00", "15:30", "morning", "draft", ""},
        {10, 4, 0, "08:00", "16:30", "morning", "published", ""},
        {10, 4, 1, "08:00", "16:30", "morning", "published", ""},
        {10, 4, 2, "08:00", "16:30", "morning", "published", ""},
        {10, 4, 3, "08:00", "16:30", "morning", "draft", ""},
        {11, 4, 0, "10:00", "18:30", "afternoon", "published", ""},
        {11, 4, 2, "10:00", "18:30", "afternoon", "published", ""},
        {11, 4, 4, "10:00", "18:30", "afternoon", "draft", ""},
        {12, 5, 0, "06:00", "14:30", "morning", "published", "Cold-chain delivery"},
        {12, 5, 1, "06:00", "14:30", "morning", "published", ""},
        {12, 5, 3, "06:00", "14:30", "morning", "draft", ""},
        {12, 5, 4, "06:00", "14:30", "morning", "draft", ""},
        // open shifts, to claim or to fill
        {0, 1, 2, "15:00", "23:30", "afternoon", "open", "Urgent triage coverage"},
        {0, 1, 5, "15:00", "23:30", "afternoon", "open", "Weekend ER"},
        {0, 2, 6, "07:00", "19:30", "morning", "open", "Sunday ICU"},
        {0, 3, 5, "08:00", "16:30", "morning", "open", "Saturday intake"},
        {0, 4, 5, "09:00", "17:30", "morning", "open", "Weekend pharmacy"},
    };
    for (const Plan& p : plans)
        Db::exec(INSERT_SHIFT, {id_or_null(p.employee), p.department, Date::addDays(monday, p.day), p.start, p.end, 30, p.type, p.status, p.notes});
}

static void seed_requests(const std::string& monday) {
    const int64_t now = Date::now();
    const auto    day = [&](int n) { return Date::addDays(monday, n); };
    Db::exec(INSERT_TIME_OFF, {8, day(4), day(5), "pto", "Family wedding out of town", "approved", "Elena Vance", now - 3 * 86400});
    Db::exec(INSERT_TIME_OFF, {7, day(5), day(6), "pto", "Personal weekend travel", "pending", nullptr, now - 7200});
    Db::exec(INSERT_TIME_OFF, {11, day(8), day(9), "sick", "Dental surgery follow-up", "pending", nullptr, now - 3600});
    Db::exec(INSERT_SWAP, {11, 3, 4, "Childcare conflict Thursday evening", now - 5400});
    Db::exec(INSERT_SWAP, {28, 9, 8, "Evening certification class", now - 1800});
}

static void define_rights() {
    namespace Perms = lyn::Perms;
    Perms::define("roster.view", "Roster", "See the week, requests and colleagues; claim and swap own shifts");
    Perms::define("roster.manage", "Roster", "Plan, publish and delete shifts");
    Perms::define("roster.approve", "Roster", "Decide about swaps and time off");
    Perms::define("staff.manage", "Staff", "Add and edit employees, pay rates and roles");
    Perms::define("payroll.export", "Payroll", "Export and download the payroll");
    Perms::defineRole("manager", "Operations Manager (full access)");
    Perms::defineRole("lead", "Department Lead (manage roster & approvals)");
    Perms::defineRole("staff", "Staff Member (view schedule, claim open shifts, request swaps)");
    Perms::grantRole("manager", "*");
    Perms::grantRole("lead", {"roster.*", "payroll.export"});
    Perms::grantRole("staff", "roster.view");
    for (const Employee& e : accounts())
        if (e.active) Perms::assignRole(std::to_string(e.id), e.role);
}

static void start() {
    Db::execScript(SCHEMA);
    if (Db::scalarInt("SELECT COUNT(*) FROM departments") == 0) {
        Db::transaction([] {
            const std::string monday = Date::monday();
            seed_people();
            seed_shifts(monday);
            seed_requests(monday);
            audit("Elena Vance", "seed", "Initialized ShiftGrid workspace with 5 departments, 12 staff, and weekly schedule.");
        });
    }
    define_rights();
    for (const char* channel : {"shifts", "swap_requests", "time_off", "employees", "departments", "audit_logs", "job:*"})
        lyn::Live::allow(channel, "auth");
}

/* ================= Who is there ================= */

/* Every column but the password */
static const std::string EMPLOYEE_COLUMNS = "id,department_id,name,email,role,title,hourly_rate,max_hours_week,skills,active";

std::vector<Employee> accounts() { return Db::query<Employee>("SELECT " + EMPLOYEE_COLUMNS + " FROM employees ORDER BY id"); }

std::optional<Employee> current_user() {
    if (const lyn::Json user = lyn::Auth::user()) return lyn::fromJson<Employee>(user);
    // While developing, the demo starts signed in as the first manager until Sign Out
    if (!lyn::isDev() || lyn::Session::get("roster_signed_out")) return std::nullopt;
    auto first = Db::one<Employee>("SELECT " + EMPLOYEE_COLUMNS + " FROM employees ORDER BY role='manager' DESC, id LIMIT 1");
    if (first) lyn::Auth::login(*first);
    return first;
}

static Employee require_user() {
    const auto user = current_user();
    if (!user) throw RpcError("Please sign in first.", 401);
    return *user;
}

static Employee require_planner(const std::string& otherwise = "Manager or Lead role required.") {
    const auto user = current_user();
    if (!user || !user->plans()) throw RpcError(otherwise, 403);
    return *user;
}

Employee sign_in_as(int64_t employee_id) {
    const auto user = Db::one<Employee>("SELECT " + EMPLOYEE_COLUMNS + " FROM employees WHERE id=? AND active=1", {employee_id});
    if (!user) throw RpcError("Employee not found.", 404);
    lyn::Session::del("roster_signed_out");
    lyn::Auth::login(*user);
    return *user;
}

Employee sign_in(const std::string& email, const std::string& password) {
    if (email.empty() || password.size() < 4) throw RpcError("Email and password required.", 422);
    const lyn::Json row = Db::one("SELECT id,password_hash FROM employees WHERE LOWER(email)=LOWER(?) AND active=1", {email});
    if (!lyn::Auth::verify(password, row.str("password_hash")) || row.isNull())
        throw RpcError("Invalid email or password (demo password is demo1234).", 401);
    return sign_in_as(row.integer("id"));
}

void sign_out() {
    lyn::Auth::logout();
    lyn::Session::set("roster_signed_out", true);
}

/* ================= The week ================= */

static std::vector<Department> departments() {
    return Db::query<Department>("SELECT id,code,name,color,min_daily_staff,weekly_budget FROM departments ORDER BY id");
}

std::vector<Holiday> holidays(int year, const std::string& country) {
    struct Fixed { std::string day, name; };
    static const std::vector<Fixed> US = {
        {"01-01", "New Year's Day"}, {"05-25", "Memorial Day"}, {"06-19", "Juneteenth"}, {"07-04", "Independence Day"},
        {"09-07", "Labor Day"}, {"11-11", "Veterans Day"}, {"11-26", "Thanksgiving Day"}, {"12-25", "Christmas Day"},
    };
    static const std::vector<Fixed> PH = {
        {"01-01", "New Year's Day"}, {"04-09", "Araw ng Kagitingan"}, {"05-01", "Labor Day"}, {"06-12", "Independence Day"},
        {"11-30", "Bonifacio Day"}, {"12-25", "Christmas Day"}, {"12-30", "Rizal Day"},
    };
    static const std::vector<Fixed> GB = {
        {"01-01", "New Year's Day"}, {"05-04", "Early May Bank Holiday"}, {"08-31", "Summer Bank Holiday"},
        {"12-25", "Christmas Day"}, {"12-26", "Boxing Day"},
    };
    if (year < 2000 || year > 2100) year = 2026;
    const std::string code = lyn::upper(country);

    std::vector<Holiday> all;
    for (const Fixed& h : code == "PH" ? PH : code == "GB" ? GB : US)
        all.push_back({std::format("{}-{}", year, h.day), h.name, h.name});
    all.push_back({Date::addDays(Date::monday(), 2), "Facility Safety Day (1.5x)", "Facility Safety Day"});
    return all;
}

static std::vector<Day> days_of(const Week& week) {
    const auto        free = holidays(week.year, "US");
    const std::string today = Date::today();
    std::vector<Day>  days;
    for (int i = 0; i < 7; i++) {
        Day        day{.date = Date::addDays(week.week, i)};
        const auto date = to_day(day.date);
        day.dow = std::format("{:%a}", date);
        day.dayNum = std::to_string(static_cast<unsigned>(std::chrono::year_month_day(date).day()));
        day.label = std::format("{:%a, %b %d}", date);
        day.isWeekend = i >= 5;
        day.isToday = day.date == today;
        const auto holiday = std::ranges::find(free, day.date, &Holiday::date);
        if (holiday != free.end()) day.holiday = holiday->localName;
        for (const Shift& shift : week.shifts)
            if (shift.work_date == day.date) (shift.employee_id ? day.assignedCount : day.openCount)++;
        days.push_back(day);
    }
    return days;
}

struct Absence { int64_t employee_id = 0; std::string start_date, end_date; };
LYN_JSON(Absence, employee_id, start_date, end_date);

/* The hours of an employee, what they cost, and the days off */
static void add_hours(WeekEmployee& employee, Summary& total, const Week& week, const std::vector<Absence>& absences) {
    const double cap = static_cast<double>(std::max<int64_t>(employee.max_hours_week, 1));
    double       hours = 0;
    for (const Shift& shift : week.shifts)
        if (shift.employee_id == employee.id) hours += shift.hours;
    const double overtime = std::max(hours - cap, 0.0);
    const double cost = (hours - overtime) * employee.hourly_rate + overtime * employee.hourly_rate * 1.5;
    total.overtime += overtime;
    total.cost += cost;

    employee.week_hours = round1(hours);
    employee.overtime_hours = round1(overtime);
    employee.week_cost = round2(cost);
    employee.util_pct = percent(hours, cap);
    employee.bar_pct = std::min<int64_t>(employee.util_pct, 100);
    for (const Day& day : week.days) {
        const bool off = std::ranges::any_of(absences, [&](const Absence& a) {
            return a.employee_id == employee.id && a.start_date <= day.date && day.date <= a.end_date;
        });
        if (off) employee.off_dates.push_back(day.date);
    }
}

Week week(const std::string& date) {
    Week w;
    w.week = monday_of(date);
    const std::string sunday = Date::addDays(w.week, 6);
    w.weekLabel = week_label(w.week);
    w.year = static_cast<int>(lyn::toInt(w.week.substr(0, 4)));
    w.prevWeek = Date::addDays(w.week, -7);
    w.nextWeek = Date::addDays(w.week, 7);
    w.departments = departments();
    w.employees = Db::query<WeekEmployee>(
        "SELECT e.id,e.department_id,e.name,e.email,e.role,e.title,e.hourly_rate,e.max_hours_week,e.skills,e.active,"
        " d.code AS dept_code,d.name AS dept_name,d.color AS dept_color "
        "FROM employees e JOIN departments d ON d.id=e.department_id WHERE e.active=1 ORDER BY e.department_id, e.id");
    w.shifts = Db::query<Shift>(
        "SELECT s.*, d.code AS dept_code, d.color AS dept_color FROM shifts s JOIN departments d ON d.id=s.department_id "
        "WHERE s.work_date BETWEEN ? AND ? ORDER BY s.work_date, s.start_time",
        {w.week, sunday});

    for (Shift& shift : w.shifts) {
        shift.hours = paid_hours(shift.start_time, shift.end_time, shift.break_mins);
        if (shift.employee_id) w.summary.hours += shift.hours;
        (shift.employee_id ? w.summary.assigned : w.summary.open)++;
        if (shift.status == "draft") w.summary.draft++;
        if (shift.status == "published") w.summary.published++;
    }
    w.days = days_of(w);
    const auto absences = Db::query<Absence>(
        "SELECT employee_id,start_date,end_date FROM time_off WHERE status='approved' AND end_date>=? AND start_date<=?", {w.week, sunday});
    for (WeekEmployee& employee : w.employees) add_hours(employee, w.summary, w, absences);

    w.summary.costFormatted = lyn::Fmt::money(w.summary.cost);
    w.summary.hours = round1(w.summary.hours);
    w.summary.overtime = round1(w.summary.overtime);
    w.summary.cost = round2(w.summary.cost);
    return w;
}

/* ================= Shifts ================= */

/* What another shift of the same person says about this one */
static void compare(const ShiftForm& shift, const Shift& other, Conflicts& found) {
    const Span a = span_of(shift.work_date, shift.start_time, shift.end_time);
    const Span b = span_of(other.work_date, other.start_time, other.end_time);
    if (a.from < b.to && b.from < a.to) {
        found.hard.push_back(std::format("Overlaps existing shift on {} ({}–{}).", other.work_date, other.start_time, other.end_time));
        return;
    }
    const double rest = static_cast<double>(std::max(a.from - b.to, b.from - a.to)) / 60;
    if (rest < 10) found.warnings.push_back(std::format("Short turnaround ({:.1f}h rest vs 10h policy) near {}.", rest, other.work_date));
}

Conflicts conflicts(const ShiftForm& shift) {
    Conflicts found;
    found.hours = paid_hours(shift.start_time, shift.end_time, shift.break_mins);
    if (shift.employee_id <= 0) return found;

    const auto employee = Db::one<Employee>("SELECT id,name,max_hours_week,active FROM employees WHERE id=?", {shift.employee_id});
    if (!employee) {
        found.hard.push_back("Employee not found.");
        return found;
    }
    if (!employee->active) found.hard.push_back(employee->name + " is marked inactive.");
    const auto off = Db::one<TimeOff>(
        "SELECT type,start_date,end_date FROM time_off WHERE employee_id=? AND status='approved' AND start_date<=? AND end_date>=?",
        {shift.employee_id, shift.work_date, shift.work_date});
    if (off) found.hard.push_back(std::format("{} has approved {} ({} to {}).", employee->name, off->type, off->start_date, off->end_date));

    const auto others = [&](const std::string& from, const std::string& to) {
        return Db::query<Shift>("SELECT id,work_date,start_time,end_time,break_mins FROM shifts WHERE employee_id=? AND work_date BETWEEN ? AND ? AND id!=?",
                                {shift.employee_id, from, to, shift.id});
    };
    for (const Shift& other : others(Date::addDays(shift.work_date, -1), Date::addDays(shift.work_date, 1))) compare(shift, other, found);

    double            hours = found.hours;
    const std::string monday = monday_of(shift.work_date);
    for (const Shift& other : others(monday, Date::addDays(monday, 6))) hours += paid_hours(other.start_time, other.end_time, other.break_mins);
    const double over = hours - static_cast<double>(employee->max_hours_week);
    if (over > 0)
        found.warnings.push_back(std::format("Exceeds {}'s {}h weekly cap by {:.1f}h (1.5x overtime applies).", employee->name, employee->max_hours_week, over));
    return found;
}

static void refuse_conflicts(const Conflicts& found) {
    if (!found.hard.empty()) throw RpcError(found.hard.front(), 422);
}

static void insert_shift(const ShiftForm& s) {
    Db::exec(INSERT_SHIFT, {id_or_null(s.employee_id), s.department_id, s.work_date, s.start_time, s.end_time, s.break_mins, s.shift_type, s.status, s.notes});
}

SavedShift store_shift(const ShiftForm& form) {
    const Employee  user = require_planner();
    const Conflicts found = conflicts(form);
    refuse_conflicts(found);

    ShiftForm shift = form;
    if (shift.employee_id == 0) shift.status = "open";
    if (shift.status.empty()) shift.status = "draft";
    if (shift.shift_type.empty()) shift.shift_type = "morning";
    if (shift.id > 0) {
        Db::exec("UPDATE shifts SET employee_id=?,department_id=?,work_date=?,start_time=?,end_time=?,break_mins=?,shift_type=?,status=?,notes=? WHERE id=?",
                 {id_or_null(shift.employee_id), shift.department_id, shift.work_date, shift.start_time, shift.end_time, shift.break_mins,
                  shift.shift_type, shift.status, shift.notes, shift.id});
    } else {
        insert_shift(shift);
        shift.id = Db::lastId();
    }
    audit(user.name, "save_shift", std::format("Scheduled shift #{} on {} ({}–{})", shift.id, shift.work_date, shift.start_time, shift.end_time));
    lyn::Live::emit("shifts");
    return {shift.id, found.warnings};
}

void remove_shift(int64_t shift_id) {
    const Employee user = require_planner();
    Db::transaction([&] {
        Db::exec("DELETE FROM swap_requests WHERE shift_id=?", {shift_id});
        Db::exec("DELETE FROM shifts WHERE id=?", {shift_id});
    });
    audit(user.name, "delete_shift", std::format("Deleted shift #{}", shift_id));
    lyn::Live::emit("shifts");
}

int64_t publish(const std::string& date) {
    const Employee    user = require_planner();
    const std::string monday = monday_of(date);
    const int64_t     published = Db::exec(
        "UPDATE shifts SET status='published' WHERE work_date BETWEEN ? AND ? AND status='draft' AND employee_id IS NOT NULL",
        {monday, Date::addDays(monday, 6)});
    if (published == 0) return 0;
    audit(user.name, "publish_week", std::format("Published {} draft shift(s) for week of {}", published, monday));
    lyn::Live::emit("shifts");
    return published;
}

CopiedWeek copy_week_before(const std::string& date) {
    const Employee    user = require_planner();
    const std::string monday = monday_of(date);
    CopiedWeek        done;
    for (const Shift& old : Db::query<Shift>("SELECT * FROM shifts WHERE work_date BETWEEN ? AND ?", {Date::addDays(monday, -7), Date::addDays(monday, -1)})) {
        const ShiftForm copy{
            .employee_id = old.employee_id,
            .department_id = old.department_id,
            .work_date = Date::addDays(old.work_date, 7),
            .start_time = old.start_time,
            .end_time = old.end_time,
            .break_mins = old.break_mins,
            .shift_type = old.shift_type,
            .status = old.employee_id ? "draft" : "open",
            .notes = old.notes,
        };
        if (!conflicts(copy).hard.empty()) {
            done.skipped++;
            continue;
        }
        insert_shift(copy);
        done.copied++;
    }
    audit(user.name, "copy_week", std::format("Copied {} shift(s) into week of {}", done.copied, monday));
    lyn::Live::emit("shifts");
    return done;
}

/* The same shift with somebody to work it */
static ShiftForm shift_for(const Shift& open, int64_t employee_id) {
    return {
        .id = open.id,
        .employee_id = employee_id,
        .department_id = open.department_id,
        .work_date = open.work_date,
        .start_time = open.start_time,
        .end_time = open.end_time,
        .break_mins = open.break_mins,
    };
}

void claim(int64_t shift_id) {
    const Employee user = require_user();
    const auto     open = Db::one<Shift>("SELECT * FROM shifts WHERE id=? AND employee_id IS NULL", {shift_id});
    if (!open) throw RpcError("Shift is no longer open.", 409);
    refuse_conflicts(conflicts(shift_for(*open, user.id)));
    if (Db::exec("UPDATE shifts SET employee_id=?, status='published' WHERE id=? AND employee_id IS NULL", {user.id, shift_id}) < 1)
        throw RpcError("Shift is no longer open.", 409);
    audit(user.name, "claim_shift", std::format("{} claimed open shift on {} ({}–{})", user.name, open->work_date, open->start_time, open->end_time));
    lyn::Live::emit("shifts");
}

/* ================= Swaps and time off ================= */

int64_t pending_requests() {
    return Db::scalarInt("SELECT (SELECT COUNT(*) FROM swap_requests WHERE status='pending') + (SELECT COUNT(*) FROM time_off WHERE status='pending')");
}

Requests requests() {
    const auto user = current_user();
    return {
        .swaps = Db::query<Swap>(
            "SELECT r.id,r.shift_id,r.reason,r.status,r.reviewed_by,"
            " s.work_date AS shift_date, s.start_time || '–' || s.end_time AS shift_time,"
            " d.code AS dept_code, d.color AS dept_color,"
            " req.name AS requester_name, COALESCE(tgt.name,'Open Pool') AS target_name "
            "FROM swap_requests r JOIN shifts s ON s.id=r.shift_id JOIN departments d ON d.id=s.department_id "
            "JOIN employees req ON req.id=r.requester_id LEFT JOIN employees tgt ON tgt.id=r.target_employee_id "
            "ORDER BY r.created_at DESC"),
        .timeOff = Db::query<TimeOff>(
            "SELECT t.id,t.start_date,t.end_date,t.type,t.reason,t.status,t.reviewed_by,e.name AS employee_name "
            "FROM time_off t JOIN employees e ON e.id=t.employee_id ORDER BY t.created_at DESC"),
        .myShifts = Db::query<ShiftChoice>(
            "SELECT s.id, s.work_date || ' · ' || d.code || ' (' || s.start_time || '–' || s.end_time || ')' AS label "
            "FROM shifts s JOIN departments d ON d.id=s.department_id WHERE s.employee_id=? ORDER BY s.work_date LIMIT 20",
            {user ? user->id : 0}),
        .employees = Db::query<Colleague>("SELECT id,name,title FROM employees WHERE active=1 ORDER BY name"),
        .pendingCount = pending_requests(),
    };
}

void ask_swap(int64_t shift_id, int64_t target_id, const std::string& reason) {
    const Employee user = require_user();
    if (Db::one("SELECT id FROM shifts WHERE id=? AND employee_id=?", {shift_id, user.id}).isNull())
        throw RpcError("Select one of your own shifts to swap.", 422);
    Db::exec(INSERT_SWAP, {shift_id, user.id, id_or_null(target_id), reason, Date::now()});
    audit(user.name, "request_swap", std::format("Requested swap for shift #{}", shift_id));
    lyn::Live::emit("swap_requests");
}

void decide_swap(int64_t swap_id, const std::string& decision) {
    const Employee  user = require_planner();
    const lyn::Json swap = Db::one("SELECT shift_id,target_employee_id FROM swap_requests WHERE id=? AND status='pending'", {swap_id});
    if (swap.isNull()) throw RpcError("No pending swap request with this number.", 404);
    const bool approved = decision == "approved";
    Db::transaction([&] {
        Db::exec("UPDATE swap_requests SET status=?, reviewed_by=? WHERE id=?", {approved ? "approved" : "rejected", user.name, swap_id});
        if (!approved) return;
        const int64_t shift_id = swap.integer("shift_id"), target_id = swap.integer("target_employee_id");
        if (target_id > 0) Db::exec("UPDATE shifts SET employee_id=? WHERE id=?", {target_id, shift_id});
        else Db::exec("UPDATE shifts SET employee_id=NULL, status='open' WHERE id=?", {shift_id});
    });
    audit(user.name, "review_swap", std::format("{} swap request #{}", approved ? "Approved" : "Rejected", swap_id));
    if (approved) lyn::Live::emit("shifts");
    lyn::Live::emit("swap_requests");
}

void ask_time_off(const std::string& from, const std::string& to, const std::string& type, const std::string& reason) {
    const Employee user = require_user();
    if (from.empty() || to.empty()) throw RpcError("Dates required.", 422);
    const std::string kind = type.empty() ? "pto" : type;
    Db::exec(INSERT_TIME_OFF, {user.id, from, to, kind, reason, "pending", nullptr, Date::now()});
    audit(user.name, "request_time_off", std::format("Requested {} ({} to {})", kind, from, to));
    lyn::Live::emit("time_off");
}

void decide_time_off(int64_t time_off_id, const std::string& decision) {
    const Employee user = require_planner();
    const bool     approved = decision == "approved";
    if (Db::exec("UPDATE time_off SET status=?, reviewed_by=? WHERE id=? AND status='pending'", {approved ? "approved" : "rejected", user.name, time_off_id}) < 1)
        throw RpcError("No pending time off with this number.", 404);
    audit(user.name, "review_time_off", std::format("{} time-off #{}", approved ? "Approved" : "Rejected", time_off_id));
    lyn::Live::emit("time_off");
}

/* ================= Staff ================= */

Directory directory() {
    const std::string monday = Date::monday();
    const auto        shifts = Db::query<Shift>(
        "SELECT employee_id,start_time,end_time,break_mins FROM shifts WHERE work_date BETWEEN ? AND ? AND employee_id IS NOT NULL",
        {monday, Date::addDays(monday, 6)});
    Directory all{week_label(monday), departments(), Db::query<StaffMember>(
        "SELECT e.id,e.department_id,e.name,e.email,e.role,e.title,e.hourly_rate,e.max_hours_week,e.skills,e.active,"
        " d.code AS dept_code,d.color AS dept_color "
        "FROM employees e JOIN departments d ON d.id=e.department_id ORDER BY e.department_id, e.id")};

    for (StaffMember& member : all.employees) {
        double hours = 0;
        for (const Shift& shift : shifts)
            if (shift.employee_id == member.id) hours += paid_hours(shift.start_time, shift.end_time, shift.break_mins);
        member.initials = lyn::upper(member.name.substr(0, 2));
        member.rateFormatted = lyn::Fmt::money(member.hourly_rate);
        member.week_hours = round1(hours);
        member.util_pct = percent(hours, static_cast<double>(std::max<int64_t>(member.max_hours_week, 1)));
        member.bar_pct = std::min<int64_t>(member.util_pct, 100);
        for (const std::string& skill : lyn::split(member.skills, ","))
            if (const std::string name = lyn::trim(skill); !name.empty()) member.skill_list.push_back(name);
    }
    return all;
}

/* An employee has one role; somebody who was switched off has none: "" */
static void set_role(int64_t employee_id, const std::string& role) {
    const std::string id = std::to_string(employee_id);
    for (const std::string known : {"manager", "lead", "staff"})
        if (known != role) lyn::Perms::unassignRole(id, known);
    if (!role.empty()) lyn::Perms::assignRole(id, role);
}

int64_t store_employee(const EmployeeForm& form) {
    const Employee    user = require_planner("Manager role required.");
    const std::string role = form.role.empty() ? "staff" : form.role;
    if (form.name.size() < 2 || form.email.find('@') == std::string::npos) throw RpcError("Valid name and email required.", 422);
    if (role != "manager" && role != "lead" && role != "staff") throw RpcError("Unknown role.", 422);
    if (Db::one("SELECT id FROM employees WHERE LOWER(email)=LOWER(?) AND id!=?", {form.email, form.id}))
        throw RpcError("Another employee has this email.", 409);

    int64_t id = form.id;
    if (id > 0) {
        Db::exec("UPDATE employees SET department_id=?,name=?,email=?,role=?,title=?,hourly_rate=?,max_hours_week=?,skills=? WHERE id=?",
                 {form.department_id, form.name, form.email, role, form.title, form.hourly_rate, form.max_hours_week, form.skills, id});
    } else {
        Db::exec(INSERT_EMPLOYEE, {form.department_id, form.name, form.email, lyn::Auth::hash("demo1234"), role, form.title, form.hourly_rate,
                                   form.max_hours_week, form.skills});
        id = Db::lastId();
    }
    set_role(id, role);
    audit(user.name, "save_employee", "Saved employee " + form.name);
    lyn::Live::emit("employees");
    return id;
}

bool switch_employee(int64_t employee_id) {
    const Employee user = require_planner("Manager role required.");
    if (employee_id == user.id) throw RpcError("You can't switch yourself off.", 422);
    const auto employee = Db::one<Employee>("SELECT " + EMPLOYEE_COLUMNS + " FROM employees WHERE id=?", {employee_id});
    if (!employee) throw RpcError("Employee not found.", 404);
    const bool active = !employee->active;
    Db::exec("UPDATE employees SET active=? WHERE id=?", {active, employee_id});
    set_role(employee_id, active ? employee->role : "");
    audit(user.name, "toggle_employee", (active ? "Reactivated " : "Deactivated ") + employee->name);
    lyn::Live::emit("employees");
    return active;
}

/* ================= Budget and payroll ================= */

static DepartmentBudget budget_of(const Department& department, const std::vector<WeekEmployee>& employees) {
    DepartmentBudget budget{department};
    for (const WeekEmployee& e : employees) {
        if (e.department_id != department.id) continue;
        budget.hours += e.week_hours;
        budget.cost += e.week_cost;
    }
    budget.costFormatted = lyn::Fmt::money(budget.cost);
    budget.budgetFormatted = lyn::Fmt::money(department.weekly_budget);
    budget.pct = percent(budget.cost, department.weekly_budget);
    budget.bar_pct = std::min<int64_t>(budget.pct, 100);
    budget.hours = round1(budget.hours);
    budget.cost = std::floor(budget.cost + 0.5);
    return budget;
}

Analytics analytics(const std::string& date) {
    const Week w = week(date);
    Analytics  a{.week = w.week, .weekLabel = w.weekLabel, .prevWeek = w.prevWeek, .nextWeek = w.nextWeek, .summary = w.summary};
    for (const Department& department : w.departments) a.departments.push_back(budget_of(department, w.employees));
    for (const WeekEmployee& e : w.employees)
        if (e.overtime_hours > 0)
            a.overtimeList.push_back({e.name, e.dept_code, e.week_hours, e.max_hours_week, e.overtime_hours, lyn::Fmt::money(e.week_cost)});
    for (const lyn::Json& row : Db::query("SELECT id,actor_name,summary,created_at FROM audit_logs ORDER BY id DESC LIMIT 12"))
        a.audit.push_back({row.integer("id"), row.str("actor_name"), row.str("summary"), clock_text(row.integer("created_at"))});
    for (const lyn::Json& job : lyn::Queue::list(8)) {
        const std::string status = job.str("status", "queued");
        a.jobs.push_back({job.integer("id"), job.str("type"), status, job.integer("progress"), job.str("message", status)});
    }
    return a;
}

QueuedJob queue_week_job(const std::string& type, const std::string& date) {
    const Employee user = require_planner();
    const int64_t id = lyn::Queue::push(type, lyn::Json::object({{"week", monday_of(date)}, {"actor", user.name}}), {.priority = 10});
    lyn::Queue::work(3); /* now, so that the page has the result at once */
    return {id};
}

/* Who fits best into an open shift: somebody of the department, without warnings, and early in the list */
static std::optional<Employee> best_for(const Shift& open, const std::vector<Employee>& employees) {
    std::optional<Employee> best;
    double                  lowest = std::numeric_limits<double>::max(), place = 0;
    for (const Employee& employee : employees) {
        const Conflicts found = conflicts(shift_for(open, employee.id));
        const double    score = (employee.department_id == open.department_id ? 0 : 40) + 25.0 * static_cast<double>(found.warnings.size()) + place++;
        if (!found.hard.empty() || score >= lowest) continue;
        lowest = score;
        best = employee;
    }
    return best;
}

AutoSchedule auto_schedule(const lyn::Job& job) {
    AutoSchedule      done{.week = monday_of(job.payload.str("week"))};
    const std::string sunday = Date::addDays(done.week, 6);
    job.progress(15, std::format("Scanning open shifts for week of {}...", done.week));

    const auto open = Db::query<Shift>("SELECT * FROM shifts WHERE work_date BETWEEN ? AND ? AND employee_id IS NULL ORDER BY work_date, start_time", {done.week, sunday});
    const auto employees = Db::query<Employee>("SELECT " + EMPLOYEE_COLUMNS + " FROM employees WHERE active=1 ORDER BY id");
    for (size_t i = 0; i < open.size(); i++) {
        const Shift& shift = open[i];
        if (const auto best = best_for(shift, employees)) {
            Db::exec("UPDATE shifts SET employee_id=?, status='draft' WHERE id=?", {best->id, shift.id});
            done.assigned++;
            done.details.push_back(std::format("{} {}–{} -> {}", shift.work_date, shift.start_time, shift.end_time, best->name));
        } else {
            done.unfilled++;
        }
        job.progress(20 + static_cast<int>((i + 1) * 75 / open.size()), std::format("Evaluated {}/{} open shifts", i + 1, open.size()));
    }
    done.summary = std::format("Done: {} shift(s) assigned, {} left open.", done.assigned, done.unfilled);
    audit(job.payload.str("actor", "Auto-Scheduler"), "auto_schedule",
          std::format("Auto-filled {}/{} open shifts for week of {}", done.assigned, open.size(), done.week));
    job.progress(100, done.summary);
    lyn::Live::emit("shifts");
    return done;
}

struct PayrollRow {
    std::string employee, department;
    double      hourly_rate = 0, hours = 0, overtime_hours = 0, gross_pay = 0;
};
LYN_JSON(PayrollRow, employee, department, hourly_rate, hours, overtime_hours, gross_pay);

PayrollExport export_payroll(const lyn::Job& job) {
    const std::string monday = monday_of(job.payload.str("week"));
    job.progress(25, std::format("Aggregating payroll for week of {}...", monday));

    std::vector<PayrollRow> rows;
    for (const WeekEmployee& e : week(monday).employees)
        rows.push_back({e.name, e.dept_code, e.hourly_rate, e.week_hours, e.overtime_hours, e.week_cost});
    const std::string path = std::format("exports/payroll_{}_job_{}.csv", monday, job.id);
    lyn::Storage::put(path, lyn::Response::csv("payroll.csv", rows).body);

    audit(job.payload.str("actor", "Manager"), "export_payroll", "Exported payroll CSV for week of " + monday);
    job.progress(100, "Payroll CSV ready for download.");
    return {monday, path, std::format("/api/payroll/{}/download", job.id), std::format("Payroll CSV exported for week of {}.", monday)};
}

}  // namespace roster

void lyn_app_bootstrap(lyn::App&) { roster::start(); }
