#include "kanban.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <format>
#include <fstream>
#include <iterator>
#include <map>

namespace db = lyn::Db;

static std::string mailLog;  // where Lyn writes mail while developing

/* ================= Tables ================= */

static const char* const SCHEMA = R"(
CREATE TABLE IF NOT EXISTS users (
  id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, email TEXT UNIQUE NOT NULL,
  password_hash TEXT NOT NULL, role TEXT NOT NULL DEFAULT 'member', title TEXT NOT NULL DEFAULT '',
  avatar_color TEXT NOT NULL DEFAULT '#6366f1', capacity_pts INTEGER NOT NULL DEFAULT 20);
CREATE TABLE IF NOT EXISTS projects (
  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, name TEXT NOT NULL,
  description TEXT NOT NULL DEFAULT '', color TEXT NOT NULL DEFAULT '#6366f1',
  lead_id INTEGER, next_seq INTEGER NOT NULL DEFAULT 101, created_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS columns (
  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, slug TEXT NOT NULL,
  name TEXT NOT NULL, color TEXT NOT NULL DEFAULT '#64748b', wip_limit INTEGER NOT NULL DEFAULT 0,
  position INTEGER NOT NULL DEFAULT 0, is_done INTEGER NOT NULL DEFAULT 0);
CREATE TABLE IF NOT EXISTS sprints (
  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, name TEXT NOT NULL,
  goal TEXT NOT NULL DEFAULT '', start_date TEXT NOT NULL, end_date TEXT NOT NULL,
  status TEXT NOT NULL DEFAULT 'planned');
CREATE TABLE IF NOT EXISTS tasks (
  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, column_id INTEGER NOT NULL,
  sprint_id INTEGER, code TEXT UNIQUE NOT NULL, title TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',
  priority TEXT NOT NULL DEFAULT 'medium', type TEXT NOT NULL DEFAULT 'feature',
  story_points INTEGER NOT NULL DEFAULT 3, assignee_id INTEGER, reporter_id INTEGER,
  due_date TEXT, labels TEXT NOT NULL DEFAULT '', position INTEGER NOT NULL DEFAULT 0,
  checklist_json TEXT NOT NULL DEFAULT '[]', created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS task_comments (
  id INTEGER PRIMARY KEY AUTOINCREMENT, task_id INTEGER NOT NULL, user_id INTEGER NOT NULL,
  body TEXT NOT NULL, created_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS task_attachments (
  id INTEGER PRIMARY KEY AUTOINCREMENT, task_id INTEGER NOT NULL, user_id INTEGER NOT NULL,
  file_name TEXT NOT NULL, storage_path TEXT NOT NULL, mime_type TEXT NOT NULL,
  size_bytes INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS activities (
  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, task_id INTEGER,
  actor_name TEXT NOT NULL, action TEXT NOT NULL, summary TEXT NOT NULL, created_at INTEGER NOT NULL);
)";

/* ================= What the demo starts with ================= */

namespace {

using Ids = std::vector<int64_t>;  // of the rows, in the order in which they were written

struct SeedUser { const char *name, *email, *role, *title, *color; int capacity; };
struct SeedProject { const char *code, *name, *description, *color; size_t lead; int nextSeq, ageDays; };
struct SeedColumn { const char *slug, *name, *color; int wipLimit, position; bool done; };
struct SeedSprint { size_t project; const char *name, *goal, *status; int from, to; };  // days from today
struct SeedTask {
    size_t      project, column;
    int         sprint;  // -1: backlog
    const char *code, *title, *description, *priority, *type;
    int         points, assignee;  // -1: nobody
    size_t      reporter;
    int         due;
    const char* labels;
    int         position;
    const char* checklist;
};

const SeedUser USERS[] = {
    {"Maya Lin", "maya@sprintflow.io", "admin", "VP of Engineering", "#6366f1", 18},
    {"Jordan Cruz", "jordan@sprintflow.io", "lead", "Staff Backend Eng", "#0ea5e9", 24},
    {"Aisha Patel", "aisha@sprintflow.io", "lead", "Design Systems Lead", "#ec4899", 20},
    {"Lucas Meyer", "lucas@sprintflow.io", "member", "Full-Stack Engineer", "#10b981", 22},
    {"Nadia Kim", "nadia@sprintflow.io", "member", "Platform & SRE", "#f59e0b", 20},
    {"Rafael Silva", "rafael@sprintflow.io", "member", "QA & Automation", "#8b5cf6", 16},
};

const SeedProject PROJECTS[] = {
    {"SFL", "SprintFlow Core", "Core web platform, Kanban board, realtime sync, and billing workflows.", "#6366f1", 0, 117, 30},
    {"API", "Realtime API & Edge", "High-throughput pub-sub gateway, OAuth PKCE, and durable background workers.", "#0ea5e9", 1, 209, 20},
    {"MOB", "Mobile Companion", "Offline-first PWA, push notifications, and quick sprint triage.", "#10b981", 2, 305, 10},
};

const SeedColumn COLUMNS[] = {
    {"backlog", "Backlog", "#64748b", 0, 10, false},
    {"todo", "Ready", "#3b82f6", 5, 20, false},
    {"in_progress", "In Progress", "#f59e0b", 3, 30, false},
    {"review", "In Review", "#8b5cf6", 3, 40, false},
    {"done", "Done", "#10b981", 0, 50, true},
};

const SeedSprint SPRINTS[] = {
    {0, "Sprint 13 · Foundations", "Ship auth, migrations, and dark theme", "completed", -21, -8},
    {0, "Sprint 14 · Drag-and-Drop v1", "Zero-JS Kanban DnD, live WIP limits & attachment uploads", "active", -7, 6},
    {0, "Sprint 15 · Enterprise Scale", "S3 presigned uploads, OAuth SSO & custom workflows", "planned", 7, 20},
    {1, "Edge Sprint 4 · Live Push", "Sub-50ms realtime fan-out and SSE cursor resumption", "active", -5, 8},
    {2, "Mobile Sprint 2 · Triage UI", "Quick swipe actions & push digest", "active", -4, 9},
};

const SeedTask TASKS[] = {
    {0, 0, -1, "SFL-101", "Custom column color & WIP alert thresholds",
     "Allow project leads to customize column colors and configure soft vs hard WIP warnings.", "medium", "feature",
     5, -1, 0, 10, "ux,kanban", 10,
     R"([{"text":"Design color palette picker","done":true},{"text":"Persist WIP threshold rule","done":false}])"},
    {0, 0, 2, "SFL-102", "SAML / OIDC workspace SSO provisioning",
     "Support Okta and Microsoft Entra ID group mapping via Lyn OAuth PKCE.", "high", "feature", 8, -1, 0, 14,
     "auth,enterprise", 20,
     R"([{"text":"Configure PKCE S256 verifier","done":true},{"text":"Map group claims to roles","done":false}])"},
    {0, 0, -1, "SFL-103", "Keyboard shortcuts cheat sheet modal",
     "Press ? to show quick navigation & card triage shortcuts.", "low", "chore", 2, -1, 2, 12, "ux,a11y", 30, "[]"},
    {0, 1, 1, "SFL-104", "Live attachment progress bar in task drawer",
     "Stream upload status during multipart file uploads.", "high", "feature", 5, 3, 0, 2, "uploads,frontend", 10,
     R"([{"text":"Add file validation","done":true},{"text":"Render live progress bar","done":true},{"text":"Add download route","done":false}])"},
    {0, 1, 1, "SFL-105", "Fix duplicate history step on double-click filter",
     "Ensure clicking an already active priority chip replaces instead of pushing duplicate URL.", "urgent", "bug",
     3, 2, 5, 1, "routing,bugfix", 20,
     R"([{"text":"Reproduce in Chrome","done":true},{"text":"Add regression test","done":false}])"},
    {0, 1, 1, "SFL-106", "Scheduled overdue task digest via Mailer",
     "Send daily 08:30 summary email to team leads listing tasks due within 24h.", "medium", "chore", 3, -1, 0, 4,
     "mail,cron", 30, "[]"},
    {0, 1, 1, "SFL-107", "Audit trail filter by actor and action type",
     "Let admins filter Insights activity stream by task moves, uploads, and sprint completions.", "low", "feature",
     3, 5, 1, 5, "analytics", 40, "[]"},
    {0, 2, 1, "SFL-108", "Cross-column & vertical drag-and-drop reordering",
     "HTML5 draggable cards with drop insertion indicators and atomic SQLite position re-indexing.", "urgent",
     "feature", 8, 3, 0, 1, "kanban,core", 10,
     R"([{"text":"Column drop targets","done":true},{"text":"Card-over-card insertion line","done":true},{"text":"Atomic DB transaction re-index","done":true},{"text":"Browser E2E drag test","done":false}])"},
    {0, 2, 1, "SFL-109", "Prevent SQLite busy lock under concurrent drags",
     "Use BEGIN IMMEDIATE transaction + WAL mode when multiple users reorder cards simultaneously.", "high", "bug",
     5, 1, 4, -1, "database,perf", 20,
     R"([{"text":"Benchmark 32 concurrent workers","done":true},{"text":"Verify 0 lock errors","done":false}])"},
    {0, 2, 1, "SFL-110", "Dark mode token contrast audit (WCAG AA)",
     "Verify badges, drop highlights, and priority indicators exceed 4.5:1 contrast in dark theme.", "medium",
     "chore", 3, 2, 2, 3, "design,a11y", 30,
     R"([{"text":"Check card surfaces","done":true},{"text":"Tune amber WIP badge","done":false}])"},
    {0, 3, 1, "SFL-111", "Sprint capacity auto-balancer background job",
     "Queue handler that assigns unassigned tasks to the least-utilized engineer with live progress.", "high",
     "feature", 5, 1, 0, 2, "queue,planning", 10,
     R"([{"text":"Write balancing algorithm","done":true},{"text":"Stream job progress to UI","done":true}])"},
    {0, 3, 1, "SFL-112", "CSV export job with signed download link",
     "Generate RFC 4180 CSV in background queue and store on LocalDisk.", "medium", "feature", 3, 4, 0, 3,
     "export,storage", 20, R"([{"text":"CSV builder","done":true},{"text":"Download endpoint","done":true}])"},
    {0, 4, 1, "SFL-113", "Reactive Page title & dark theme tokens",
     "Update tab title with active filter and swap dark CSS tokens cleanly.", "medium", "feature", 3, 2, 0, -2,
     "core,ui", 10, R"([{"text":"Title binding","done":true},{"text":"Theme-color meta tag","done":true}])"},
    {0, 4, 1, "SFL-114", "Native C++20 .lyncpp compiler & zero-JS islands",
     "Compile .lyncpp components directly to C++20 shared libraries with fine-grained DOM reactivity.", "high",
     "spike", 5, 1, 0, -3, "compiler", 20,
     R"([{"text":"C++20 JSX compiler","done":true},{"text":"Zero-JS static pages","done":true}])"},
    {0, 4, 0, "SFL-115", "Subtask checklist & threaded comments",
     "Add inline checklists and live-synced task discussion inside the drawer.", "medium", "feature", 5, 3, 2, -9,
     "collaboration", 30,
     R"([{"text":"Checklist JSON schema","done":true},{"text":"Live comments feed","done":true}])"},
    {0, 4, 0, "SFL-116", "End-to-end HTTP, RPC & Browser verification suite",
     "Automated SSR, upload, RPC, and hydrated DOM regression checks.", "high", "chore", 5, 5, 0, -8, "testing,ci",
     40, R"([{"text":"HTTP & RPC assertions","done":true},{"text":"Headless DOM clicks","done":true}])"},
    // API project (6)
    {1, 0, -1, "API-201", "Rate-limit burst headers (X-RateLimit-Remaining)",
     "Expose remaining quota and reset epoch on all public REST endpoints.", "medium", "feature", 3, -1, 1, 8,
     "api,security", 10, "[]"},
    {1, 1, 3, "API-202", "Pub/Sub transport soak test at 10k msg/s",
     "Verify zero dropped cursor events under sustained live channel load.", "high", "spike", 5, 4, 1, 3,
     "realtime,perf", 10,
     R"([{"text":"Write load generator","done":true},{"text":"Capture p99 latency","done":false}])"},
    {1, 2, 3, "API-203", "Signed token JWT key rotation",
     "Support dual verification keys during zero-downtime secret rotation.", "urgent", "feature", 5, 1, 0, 1,
     "tokens,security", 10,
     R"([{"text":"Sign subscriber JWT","done":true},{"text":"Rotate key safely","done":false}])"},
    {1, 3, 3, "API-204", "AWS SigV4 presigned PUT upload verification",
     "Validate Content-Length & expiry on direct-to-R2 presigned URLs.", "high", "feature", 5, 4, 1, 2, "s3,storage",
     10, "[]"},
    {1, 4, 3, "API-205", "Native SSE stream mode on /_lyn/live?stream=1",
     "Return text/event-stream with Last-Event-ID cursor resumption.", "medium", "feature", 3, 1, 0, -1,
     "sse,realtime", 10, "[]"},
    {1, 4, 3, "API-206", "OAuth 2.0 PKCE S256 for GitHub & Google",
     "Stateless signed state cookie + private email fallback.", "high", "feature", 5, 3, 0, -2, "oauth,auth", 20,
     "[]"},
    // MOB project (4)
    {2, 1, 4, "MOB-301", "Touch-friendly quick move buttons on mobile cards",
     "Allow single-tap column transitions alongside desktop drag-and-drop.", "high", "feature", 3, 2, 0, 4,
     "mobile,ux", 10, "[]"},
    {2, 2, 4, "MOB-302", "Compact sprint burn widget for small viewports",
     "Collapse KPI strip cleanly into a 2x2 grid below 720px.", "medium", "feature", 3, 2, 2, 2, "responsive", 10,
     "[]"},
    {2, 3, 4, "MOB-303", "PWA manifest & theme-color sync",
     "Match dynamic light/dark theme-color meta tag on iOS & Android.", "low", "chore", 2, 3, 2, 5, "pwa", 10, "[]"},
    {2, 4, 4, "MOB-304", "Offline empty-state banner", "Surface clear retry button when network fails.", "medium",
     "bug", 2, 5, 2, -1, "offline", 10, "[]"},
};

Ids seedUsers() {
    const std::string password = lyn::Auth::hash("demo1234");
    Ids ids;
    for (const auto& u : USERS) {
        db::exec("INSERT INTO users (name,email,password_hash,role,title,avatar_color,capacity_pts) VALUES (?,?,?,?,?,?,?)",
                 {u.name, u.email, password, u.role, u.title, u.color, u.capacity});
        ids.push_back(db::lastId());
    }
    return ids;
}

Ids seedProjects(const Ids& users, int64_t now) {
    Ids ids;
    for (const auto& p : PROJECTS) {
        db::exec("INSERT INTO projects (code,name,description,color,lead_id,next_seq,created_at) VALUES (?,?,?,?,?,?,?)",
                 {p.code, p.name, p.description, p.color, users[p.lead], p.nextSeq, now - 86400 * p.ageDays});
        ids.push_back(db::lastId());
    }
    return ids;
}

Ids seedColumns(int64_t project) {
    Ids ids;
    for (const auto& c : COLUMNS) {
        db::exec("INSERT INTO columns (project_id,slug,name,color,wip_limit,position,is_done) VALUES (?,?,?,?,?,?,?)",
                 {project, c.slug, c.name, c.color, c.wipLimit, c.position, static_cast<int>(c.done)});
        ids.push_back(db::lastId());
    }
    return ids;
}

Ids seedSprints(const Ids& projects) {
    const std::string today = lyn::Date::today();
    Ids ids;
    for (const auto& s : SPRINTS) {
        db::exec("INSERT INTO sprints (project_id,name,goal,start_date,end_date,status) VALUES (?,?,?,?,?,?)",
                 {projects[s.project], s.name, s.goal, lyn::Date::addDays(today, s.from), lyn::Date::addDays(today, s.to), s.status});
        ids.push_back(db::lastId());
    }
    return ids;
}

std::map<std::string, int64_t> seedTasks(const Ids& users, const Ids& projects, int64_t now) {
    const std::string today = lyn::Date::today();
    std::vector<Ids> columns;
    for (const int64_t id : projects) columns.push_back(seedColumns(id));
    const Ids sprints = seedSprints(projects);

    std::map<std::string, int64_t> ids;
    int hours = 0;
    for (const auto& t : TASKS) {
        const lyn::Json sprint = t.sprint < 0 ? lyn::Json() : lyn::Json(sprints[static_cast<size_t>(t.sprint)]);
        const lyn::Json assignee = t.assignee < 0 ? lyn::Json() : lyn::Json(users[static_cast<size_t>(t.assignee)]);
        db::exec("INSERT INTO tasks (project_id,column_id,sprint_id,code,title,description,priority,type,story_points,"
                 "assignee_id,reporter_id,due_date,labels,position,checklist_json,created_at,updated_at) "
                 "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                 {projects[t.project], columns[t.project][t.column], sprint, t.code, t.title, t.description, t.priority,
                  t.type, t.points, assignee, users[t.reporter], lyn::Date::addDays(today, t.due), t.labels, t.position,
                  t.checklist, now - 86400 * 5, now - 3600 * ++hours});
        ids[t.code] = db::lastId();
    }
    return ids;
}

void seedTalk(const Ids& users, int64_t project, const std::map<std::string, int64_t>& tasks, int64_t now) {
    const auto comment = [&](const char* task, size_t user, const char* body, int64_t secondsAgo) {
        db::exec("INSERT INTO task_comments (task_id,user_id,body,created_at) VALUES (?,?,?,?)",
                 {tasks.at(task), users[user], body, now - secondsAgo});
    };
    comment("SFL-108", 0, "Drop indicators feel super snappy! Let's add WIP limit warning badges next.", 7200);
    comment("SFL-108", 3, "Atomic SQLite position re-indexing is wired up and tested across all 5 columns.", 3600);
    comment("SFL-109", 1, "WAL mode + busy_timeout=5000 eliminated lock contention completely.", 5400);

    const std::array<std::array<const char*, 3>, 4> activities = {{
        {"Maya Lin", "started_sprint", "Started Sprint 14 · Drag-and-Drop v1 (52 story points)"},
        {"Lucas Meyer", "moved_task", "Moved SFL-108 (Cross-column drag-and-drop) to In Progress"},
        {"Jordan Cruz", "moved_task", "Moved SFL-111 (Sprint capacity auto-balancer) to In Review"},
        {"Aisha Patel", "moved_task", "Completed SFL-113 (Reactive Page title & dark tokens)"},
    }};
    int64_t hoursAgo = 4;
    for (const auto& [actor, action, summary] : activities)
        db::exec("INSERT INTO activities (project_id,task_id,actor_name,action,summary,created_at) VALUES (?,NULL,?,?,?,?)",
                 {project, actor, action, summary, now - 3600 * hoursAgo--});
}

void seed() {
    if (db::scalarInt("SELECT COUNT(*) FROM users") > 0) return;
    db::transaction([] {
        const int64_t now = lyn::Date::now();
        const Ids users = seedUsers();
        const Ids projects = seedProjects(users, now);
        const auto tasks = seedTasks(users, projects, now);
        seedTalk(users, projects[0], tasks, now);
    });
}

void defineRoles() {
    namespace perms = lyn::Perms;
    perms::defineRole("admin", "Full unrestricted access to all workspace features and admin endpoints");
    perms::defineRole("lead", "Manage board columns, create/edit/delete tasks, export CSV, and run cron");
    perms::defineRole("member", "Create and edit tasks, view insights, and export CSV reports");
    perms::defineRole("viewer", "Browse boards and insights without write permissions");

    perms::define("tasks.create", "Tasks", "Create new tasks on board");
    perms::define("tasks.edit", "Tasks", "Edit and move tasks");
    perms::define("tasks.delete", "Tasks", "Delete tasks");
    perms::define("board.manage_columns", "Board", "Add and edit columns & WIP limits");
    perms::define("sprints.manage", "Sprints", "Create, start and complete sprints, balance the team");
    perms::define("insights.view", "Insights", "View sprint insights & activity");
    perms::define("insights.export_csv", "Insights", "Export project CSV via Queue");
    perms::define("insights.run_cron", "Insights", "Trigger scheduled cron tasks");
    perms::define("users.manage", "Users", "Create and manage workspace users");
    perms::define("admin.access", "Admin", "Access /_lyn/admin console");

    perms::grantRole("admin", "*");
    perms::grantRole("lead", {"tasks.create", "tasks.edit", "tasks.delete", "board.manage_columns", "sprints.manage",
                              "insights.view", "insights.export_csv", "insights.run_cron", "users.manage"});
    perms::grantRole("member", {"tasks.create", "tasks.edit", "insights.view", "insights.export_csv"});
    perms::grantRole("viewer", "insights.view");

    for (const auto& user : kanban::demoUsers()) perms::assignRole(std::to_string(user.id), user.role);
}

}  // namespace

void lyn_app_bootstrap(lyn::App& app) {
    db::execScript(SCHEMA);
    seed();
    defineRoles();
    for (const char* channel : {"projects", "columns", "sprints", "tasks", "users", "task_comments", "task_attachments", "activities", "job:*"})
        lyn::Live::allow(channel, "auth");
    mailLog = app.folder() + "/.lyn-cache/mail.log";
}

/* ================= Small things ================= */

static int64_t percent(int64_t part, int64_t whole) {
    return whole > 0 ? std::llround(static_cast<double>(part) * 100.0 / static_cast<double>(whole)) : 0;
}

static std::string shortTime(int64_t seconds) {  // Dec 30, 08:15
    const auto when = static_cast<std::time_t>(seconds);
    std::tm    parts{};
    char       text[32];
    localtime_r(&when, &parts);
    return std::string(text, std::strftime(text, sizeof text, "%b %d, %H:%M", &parts));
}

static std::string initials(const std::string& name) { return name.empty() ? "?" : lyn::upper(name.substr(0, 2)); }

static std::vector<kanban::CheckItem> parseChecklist(const std::string& json) {
    const auto items = lyn::Json::parse(json);
    return items && items->isArray() ? lyn::fromJson<std::vector<kanban::CheckItem>>(*items) : std::vector<kanban::CheckItem>();
}

lyn::Json kanban::orNull(int64_t id) { return id > 0 ? lyn::Json(id) : lyn::Json(); }

void kanban::logActivity(int64_t projectId, int64_t taskId, const std::string& actor, const std::string& action, const std::string& summary) {
    db::exec("INSERT INTO activities (project_id,task_id,actor_name,action,summary,created_at) VALUES (?,?,?,?,?,?)",
             {projectId, orNull(taskId), actor, action, summary, lyn::Date::now()});
}

/* ================= Who is there ================= */

namespace kanban {

static const std::string USER_COLUMNS = "SELECT id,name,email,role,title,avatar_color,capacity_pts FROM users ";

std::vector<Account> demoUsers() { return db::query<Account>(USER_COLUMNS + "ORDER BY id"); }

std::optional<Account> findUser(int64_t id) { return db::one<Account>(USER_COLUMNS + "WHERE id=?", {id}); }

std::optional<Account> currentUser() {
    if (lyn::Auth::check()) return findUser(lyn::Auth::user().integer("id"));
    // While developing, the demo starts signed in as Maya Lin (admin) until Sign Out
    if (!lyn::isDev() || lyn::Session::get("kanban_signed_out")) return std::nullopt;
    const auto first = db::one<Account>(USER_COLUMNS + "ORDER BY role='admin' DESC, id LIMIT 1");
    if (first) lyn::Auth::login(*first);
    return first;
}

Account requireUser() {
    const auto user = currentUser();
    if (!user) throw lyn::RpcError("Please sign in first.", 401);
    return *user;
}

/* ================= The board ================= */

std::vector<ProjectLink> listProjects() {
    return db::query<ProjectLink>(
        "SELECT p.id,p.code,p.name,p.description,p.color,p.lead_id,p.next_seq,p.created_at,"
        "  (SELECT COUNT(*) FROM tasks t JOIN columns c ON c.id=t.column_id WHERE t.project_id=p.id AND c.is_done=0) AS open_count,"
        "  (SELECT COUNT(*) FROM tasks t WHERE t.project_id=p.id) AS total_count "
        "FROM projects p ORDER BY p.id");
}

static std::optional<Project> findProject(const std::string& code) {
    return db::one<Project>("SELECT id,code,name,description,color,lead_id,next_seq,created_at FROM projects ORDER BY code=? DESC, id LIMIT 1",
                            {code.empty() ? "SFL" : lyn::upper(code)});
}

static std::vector<Column> loadColumns(int64_t project) {
    auto columns = db::query<Column>("SELECT id,slug,name,color,wip_limit,position,is_done FROM columns WHERE project_id=? ORDER BY position, id", {project});
    for (size_t i = 1; i < columns.size(); i++) {
        columns[i].prev_col_id = columns[i - 1].id;
        columns[i - 1].next_col_id = columns[i].id;
    }
    return columns;
}

static std::vector<Sprint> listSprints(int64_t project) {
    return db::query<Sprint>("SELECT id,name,goal,start_date,end_date,status FROM sprints WHERE project_id=? ORDER BY id DESC", {project});
}

static TaskCard toCard(const lyn::Json& row, const std::string& today) {
    auto card = lyn::fromJson<TaskCard>(row);
    card.assignee_initials = initials(row.str("aname"));
    card.due_short = card.due_date.size() >= 10 ? card.due_date.substr(5) : card.due_date;
    card.is_overdue = !card.due_date.empty() && card.due_date < today;
    for (const auto& part : lyn::split(card.labels_csv, ","))
        if (const auto label = lyn::trim(part); !label.empty()) card.labels.push_back(label);
    card.checklist = parseChecklist(row.str("checklist_json"));
    card.check_total = std::ssize(card.checklist);
    card.check_done = std::ranges::count_if(card.checklist, &CheckItem::done);
    return card;
}

static std::vector<TaskCard> loadCards(int64_t project) {
    const auto rows = db::query(
        "SELECT t.id,t.project_id,t.column_id,COALESCE(t.sprint_id,0) AS sprint_id,t.code,t.title,t.description,t.priority,t.type,"
        "  t.story_points,COALESCE(t.assignee_id,0) AS assignee_id,u.name AS aname,COALESCE(u.name,'Unassigned') AS assignee_name,"
        "  COALESCE(u.avatar_color,'#64748b') AS assignee_color,COALESCE(t.due_date,'') AS due_date,t.labels AS labels_csv,"
        "  t.position,t.checklist_json,"
        "  (SELECT COUNT(*) FROM task_comments tc WHERE tc.task_id=t.id) AS comments_count,"
        "  (SELECT COUNT(*) FROM task_attachments ta WHERE ta.task_id=t.id) AS attachments_count "
        "FROM tasks t LEFT JOIN users u ON u.id=t.assignee_id WHERE t.project_id=? ORDER BY t.position, t.id",
        {project});
    const std::string today = lyn::Date::today();
    return rows.map([&](const lyn::Json& row) { return toCard(row, today); });
}

Board loadBoard(const std::string& projectCode) {
    Board board{.projects = listProjects(), .project = findProject(projectCode)};
    if (!board.project) return board;
    const int64_t project = board.project->id;
    board.columns = loadColumns(project);
    board.sprints = listSprints(project);
    const auto active = std::ranges::find(board.sprints, "active", &Sprint::status);
    if (active != board.sprints.end()) board.activeSprintId = active->id;
    board.tasks = loadCards(project);
    board.users = demoUsers();
    return board;
}

Metrics loadMetrics(const std::string& projectCode) {
    const auto project = findProject(projectCode);
    if (!project) throw lyn::RpcError("No project found", 404);
    auto metrics = db::one<Metrics>(
        "SELECT COUNT(*) AS totalTasks, COALESCE(SUM(NOT c.is_done),0) AS openTasks, COALESCE(SUM(c.is_done),0) AS doneTasks,"
        "  COALESCE(SUM(t.story_points),0) AS totalPoints, COALESCE(SUM(t.story_points*c.is_done),0) AS donePoints,"
        "  COALESCE(SUM(NOT c.is_done AND t.due_date<>'' AND t.due_date<?),0) AS overdueTasks,"
        "  COALESCE(SUM(NOT c.is_done AND t.assignee_id IS NULL),0) AS unassignedTasks "
        "FROM tasks t JOIN columns c ON c.id=t.column_id WHERE t.project_id=?",
        {lyn::Date::today(), project->id}).value();
    metrics.projectCode = project->code;
    metrics.projectName = project->name;
    metrics.completionPct = percent(metrics.donePoints, metrics.totalPoints);
    metrics.columns = db::query<ColumnLoad>(
        "SELECT c.id,c.name,c.color,c.wip_limit AS wipLimit,(SELECT COUNT(*) FROM tasks t WHERE t.column_id=c.id) AS count "
        "FROM columns c WHERE c.project_id=? ORDER BY c.position", {project->id});
    for (auto& column : metrics.columns) column.exceeded = column.wipLimit > 0 && column.count > column.wipLimit;
    metrics.wipAlerts = std::ranges::count_if(metrics.columns, &ColumnLoad::exceeded);
    return metrics;
}

/* ================= One task ================= */

static std::vector<Comment> loadComments(int64_t task) {
    const auto rows = db::query(
        "SELECT c.id,COALESCE(u.name,'Member') AS author,COALESCE(u.avatar_color,'#64748b') AS avatar_color,c.body,c.created_at "
        "FROM task_comments c LEFT JOIN users u ON u.id=c.user_id WHERE c.task_id=? ORDER BY c.created_at, c.id", {task});
    return rows.map([](const lyn::Json& row) {
        auto comment = lyn::fromJson<Comment>(row);
        comment.at = shortTime(row.integer("created_at"));
        return comment;
    });
}

static std::vector<Attachment> loadAttachments(int64_t task) {
    auto files = db::query<Attachment>(
        "SELECT id,file_name,mime_type,MAX(1,(size_bytes+512)/1024) AS size_kb "
        "FROM task_attachments WHERE task_id=? ORDER BY created_at DESC", {task});
    for (auto& file : files) file.download_url = std::format("/api/attachments/{}/download", file.id);
    return files;
}

std::vector<CheckItem> loadChecklist(int64_t taskId) {
    const auto row = db::one("SELECT checklist_json FROM tasks WHERE id=?", {taskId});
    if (!row) throw lyn::RpcError("Task not found.", 404);
    return parseChecklist(row.str("checklist_json"));
}

TaskDetail loadTask(int64_t id) {
    auto task = db::one<TaskDetail>(
        "SELECT id,code,project_id,column_id,COALESCE(sprint_id,0) AS sprint_id,title,description,priority,type,story_points,"
        "  COALESCE(assignee_id,0) AS assignee_id,due_date,labels FROM tasks WHERE id=?", {id});
    if (!task) throw lyn::RpcError("Task not found.", 404);
    task->checklist = loadChecklist(id);
    task->comments = loadComments(id);
    task->attachments = loadAttachments(id);
    return *task;
}

/* ================= Sprints, team, insights ================= */

SprintOverview loadSprints(const std::string& projectCode) {
    SprintOverview view{.project = findProject(projectCode), .projects = listProjects()};
    if (!view.project) return view;
    for (const auto& sprint : listSprints(view.project->id)) {
        view.sprints.push_back({sprint});
        if (sprint.status == "active") view.activeSprintId = sprint.id;
    }
    const auto tasks = db::query<SprintTask>(
        "SELECT t.id,t.sprint_id,t.code,t.title,t.priority,t.story_points,c.is_done,COALESCE(u.name,'Unassigned') AS assignee_name "
        "FROM tasks t JOIN columns c ON c.id=t.column_id LEFT JOIN users u ON u.id=t.assignee_id "
        "WHERE t.project_id=? ORDER BY t.position, t.id", {view.project->id});
    for (const auto& task : tasks) {
        if (!task.sprint_id) {
            view.backlog.push_back(task);
            continue;
        }
        const auto sprint = std::ranges::find(view.sprints, *task.sprint_id, &SprintPlan::id);
        if (sprint == view.sprints.end()) continue;
        sprint->tasks.push_back(task);
        sprint->total_pts += task.story_points;
        if (task.is_done) sprint->done_pts += task.story_points;
    }
    for (auto& sprint : view.sprints) sprint.pct = percent(sprint.done_pts, sprint.total_pts);
    return view;
}

// How many digests are in the log, and the end of the last one
static void readMailLog(Team& team) {
    std::ifstream file(mailLog, std::ios::binary);
    if (!file) return;
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    for (size_t at = 0; (at = text.find("Subject:", at)) != std::string::npos; at++) team.sentDigestsCount++;
    team.lastDigest = text.size() > 900 ? text.substr(text.size() - 900) : text;
}

Team loadTeam() {
    Team team;
    team.members = db::query<Member>(
        "SELECT u.id,u.name,u.email,u.role,u.title,u.avatar_color,u.capacity_pts,"
        "  COALESCE(SUM(t.story_points*(NOT c.is_done)),0) AS open_pts, COALESCE(SUM(t.story_points*c.is_done),0) AS done_pts,"
        "  COALESCE(SUM(NOT c.is_done),0) AS open_tasks, COALESCE(SUM(NOT c.is_done AND t.priority='urgent'),0) AS urgent,"
        "  COALESCE(SUM(NOT c.is_done AND t.type='bug'),0) AS bugs "
        "FROM users u LEFT JOIN tasks t ON t.assignee_id=u.id LEFT JOIN columns c ON c.id=t.column_id GROUP BY u.id ORDER BY u.id");
    for (auto& m : team.members) {
        m.initials = initials(m.name);
        m.utilization_pct = percent(m.open_pts, std::max<int64_t>(m.capacity_pts, 1));
        m.bar_pct = std::min<int64_t>(m.utilization_pct, 100);
        m.status = m.utilization_pct > 100 ? "overloaded" : m.utilization_pct >= 55 ? "optimal" : "available";
    }
    const auto unassigned = db::one(
        "SELECT COUNT(*) AS n, COALESCE(SUM(t.story_points),0) AS pts FROM tasks t JOIN columns c ON c.id=t.column_id "
        "WHERE t.assignee_id IS NULL AND c.is_done=0");
    team.unassignedCount = unassigned.integer("n");
    team.unassignedPts = unassigned.integer("pts");
    readMailLog(team);
    return team;
}

static std::vector<PriorityBar> priorityBars(int64_t project, int64_t total) {
    std::vector<PriorityBar> bars{{"urgent", "Urgent"}, {"high", "High"}, {"medium", "Medium"}, {"low", "Low"}};
    for (auto& bar : bars) {
        bar.count = db::scalarInt("SELECT COUNT(*) FROM tasks WHERE project_id=? AND priority=?", {project, bar.key});
        bar.pct = percent(bar.count, total);
    }
    return bars;
}

static std::vector<Activity> recentActivities(int64_t project) {
    const auto rows = db::query("SELECT id,actor_name AS actor,summary,created_at FROM activities WHERE project_id=? ORDER BY id DESC LIMIT 12", {project});
    return rows.map([](const lyn::Json& row) {
        auto activity = lyn::fromJson<Activity>(row);
        activity.at = shortTime(row.integer("created_at"));
        return activity;
    });
}

static std::vector<JobLine> recentJobs() {
    return lyn::Queue::list(8).map([](const lyn::Json& job) {
        const std::string status = job.str("status", "queued");
        return JobLine{job.integer("id"), job.str("type"), status, job.integer("progress"), job.str("message", status)};
    });
}

Insights loadInsights(const std::string& projectCode) {
    Insights view{.project = findProject(projectCode), .projects = listProjects()};
    const int64_t project = view.project ? view.project->id : 0;
    view.totalTasks = db::scalarInt("SELECT COUNT(*) FROM tasks WHERE project_id=?", {project});
    view.priorityBars = priorityBars(project, view.totalTasks);
    view.scheduledTasks = {
        {"prune-live-events", "0 * * * *", "Prune expired realtime live() cursor events", "Top of next hour"},
        {"overdue-task-audit", "30 8 * * 1-5", "Log weekday morning overdue-task audit", "Next weekday 08:30"},
    };
    view.activities = recentActivities(project);
    view.recentJobs = recentJobs();
    return view;
}

}  // namespace kanban
