#pragma once
#include <lyn/lyn.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kanban {

/* ---- What the pages show. The password never is in any of these. ---- */

struct Account {
    int64_t     id = 0;
    std::string name, email, role, title, avatar_color;
    int64_t     capacity_pts = 20;

    bool leads() const { return role == "admin" || role == "lead"; }
};
LYN_JSON(Account, id, name, email, role, title, avatar_color, capacity_pts);

struct Project {
    int64_t     id = 0;
    std::string code, name, description, color;
    int64_t     lead_id = 0, next_seq = 101, created_at = 0;
};
LYN_JSON(Project, id, code, name, description, color, lead_id, next_seq, created_at);

struct ProjectLink : Project {  // with the numbers for the sidebar
    int64_t open_count = 0, total_count = 0;
};
LYN_JSON(ProjectLink, id, code, name, description, color, lead_id, next_seq, created_at, open_count, total_count);

struct Column {
    int64_t     id = 0;
    std::string slug, name, color;
    int64_t     wip_limit = 0, position = 0;
    bool        is_done = false;
    int64_t     prev_col_id = 0, next_col_id = 0;  // 0: there is none
};
LYN_JSON(Column, id, slug, name, color, wip_limit, position, is_done, prev_col_id, next_col_id);

struct Sprint {
    int64_t     id = 0;
    std::string name, goal, start_date, end_date, status;
};
LYN_JSON(Sprint, id, name, goal, start_date, end_date, status);

struct CheckItem {
    std::string text;
    bool        done = false;
};
LYN_JSON(CheckItem, text, done);

struct TaskCard {
    int64_t                  id = 0, project_id = 0, column_id = 0, sprint_id = 0;
    std::string              code, title, description, priority, type;
    int64_t                  story_points = 0, assignee_id = 0;
    std::string              assignee_name, assignee_initials, assignee_color, due_date, due_short;
    bool                     is_overdue = false;
    std::vector<std::string> labels;
    std::string              labels_csv;
    int64_t                  position = 0;
    std::vector<CheckItem>   checklist;
    int64_t                  check_total = 0, check_done = 0, comments_count = 0, attachments_count = 0;
};
LYN_JSON(TaskCard, id, project_id, column_id, sprint_id, code, title, description, priority, type, story_points,
         assignee_id, assignee_name, assignee_initials, assignee_color, due_date, due_short, is_overdue, labels,
         labels_csv, position, checklist, check_total, check_done, comments_count, attachments_count);

struct Board {
    std::vector<ProjectLink> projects;
    std::optional<Project>   project;
    std::vector<Column>      columns;
    std::vector<Sprint>      sprints;
    int64_t                  activeSprintId = 0;
    std::vector<TaskCard>    tasks;
    std::vector<Account>        users;
};
LYN_JSON(Board, projects, project, columns, sprints, activeSprintId, tasks, users);

struct ColumnLoad {
    int64_t     id = 0;
    std::string name, color;
    int64_t     count = 0, wipLimit = 0;
    bool        exceeded = false;
};
LYN_JSON(ColumnLoad, id, name, color, count, wipLimit, exceeded);

struct Metrics {
    std::string             projectCode, projectName;
    int64_t                 totalTasks = 0, openTasks = 0, doneTasks = 0, totalPoints = 0, donePoints = 0;
    int64_t                 completionPct = 0, overdueTasks = 0, unassignedTasks = 0, wipAlerts = 0;
    std::vector<ColumnLoad> columns;
};
LYN_JSON(Metrics, projectCode, projectName, totalTasks, openTasks, doneTasks, totalPoints, donePoints, completionPct,
         overdueTasks, unassignedTasks, wipAlerts, columns);

struct Comment {
    int64_t     id = 0;
    std::string author, avatar_color, body, at;
};
LYN_JSON(Comment, id, author, avatar_color, body, at);

struct Attachment {
    int64_t     id = 0;
    std::string file_name, mime_type;
    int64_t     size_kb = 0;
    std::string download_url;
};
LYN_JSON(Attachment, id, file_name, mime_type, size_kb, download_url);

struct TaskDetail {  // what the drawer edits
    int64_t                 id = 0;
    std::string             code;
    int64_t                 project_id = 0, column_id = 0, sprint_id = 0;
    std::string             title, description, priority = "medium", type = "feature";
    int64_t                 story_points = 3, assignee_id = 0;
    std::string             due_date, labels;
    std::vector<CheckItem>  checklist;
    std::vector<Comment>    comments;
    std::vector<Attachment> attachments;
};
LYN_JSON(TaskDetail, id, code, project_id, column_id, sprint_id, title, description, priority, type, story_points,
         assignee_id, due_date, labels, checklist, comments, attachments);

struct SprintTask {
    int64_t                id = 0;
    std::optional<int64_t> sprint_id;
    std::string            code, title, priority;
    int64_t                story_points = 0;
    bool                   is_done = false;
    std::string            assignee_name;
};
LYN_JSON(SprintTask, id, sprint_id, code, title, priority, story_points, is_done, assignee_name);

struct SprintPlan : Sprint {
    std::vector<SprintTask> tasks;
    int64_t                 total_pts = 0, done_pts = 0, pct = 0;
};
LYN_JSON(SprintPlan, id, name, goal, start_date, end_date, status, tasks, total_pts, done_pts, pct);

struct SprintOverview {
    std::optional<Project>   project;
    std::vector<ProjectLink> projects;
    std::vector<SprintPlan>  sprints;
    std::vector<SprintTask>  backlog;
    int64_t                  activeSprintId = 0;
};
LYN_JSON(SprintOverview, project, projects, sprints, backlog, activeSprintId);

struct Member : Account {
    std::string initials;
    int64_t     open_pts = 0, done_pts = 0, open_tasks = 0, urgent = 0, bugs = 0, utilization_pct = 0, bar_pct = 0;
    std::string status;
};
LYN_JSON(Member, id, name, email, role, title, avatar_color, capacity_pts, initials, open_pts, done_pts, open_tasks,
         urgent, bugs, utilization_pct, bar_pct, status);

struct Team {
    std::vector<Member> members;
    int64_t             unassignedCount = 0, unassignedPts = 0, sentDigestsCount = 0;
    std::string         lastDigest;
};
LYN_JSON(Team, members, unassignedCount, unassignedPts, sentDigestsCount, lastDigest);

struct PriorityBar {
    std::string key, label;
    int64_t     count = 0, pct = 0;
};
LYN_JSON(PriorityBar, key, label, count, pct);

struct CronTask {
    std::string name, expression, description, nextRun;
};
LYN_JSON(CronTask, name, expression, description, nextRun);

struct Activity {
    int64_t     id = 0;
    std::string actor, summary, at;
};
LYN_JSON(Activity, id, actor, summary, at);

struct JobLine {
    int64_t     jobId = 0;
    std::string type, status;
    int64_t     progress = 0;
    std::string step;
};
LYN_JSON(JobLine, jobId, type, status, progress, step);

struct Insights {
    std::optional<Project>   project;
    std::vector<ProjectLink> projects;
    int64_t                  totalTasks = 0;
    std::vector<PriorityBar> priorityBars;
    std::vector<CronTask>    scheduledTasks;
    std::vector<Activity>    activities;
    std::vector<JobLine>     recentJobs;
};
LYN_JSON(Insights, project, projects, totalTasks, priorityBars, scheduledTasks, activities, recentJobs);

/* ---- What the functions for the browser answer ---- */

struct MoveResult {
    bool        moved = true, wipExceeded = false;
    int64_t     wipLimit = 0, columnCount = 0;
    std::string columnName;
};
LYN_JSON(MoveResult, moved, wipExceeded, wipLimit, columnCount, columnName);

struct CreatedTask {
    int64_t     id = 0;
    std::string code;
};
LYN_JSON(CreatedTask, id, code);

struct RowId {
    int64_t id = 0;
};
LYN_JSON(RowId, id);

struct SprintChange {
    int64_t rolledOver = 0;
};
LYN_JSON(SprintChange, rolledOver);

struct DigestReceipt {
    std::string to;
    int64_t     jobId = 0;
};
LYN_JSON(DigestReceipt, to, jobId);

struct CronRun {
    std::vector<std::string> ran;
    int64_t                  overdue = 0;
};
LYN_JSON(CronRun, ran, overdue);

struct QueuedJob {
    int64_t jobId = 0;
};
LYN_JSON(QueuedJob, jobId);

struct ProcessedJobs {
    int64_t processed = 0;
};
LYN_JSON(ProcessedJobs, processed);

struct BalanceResult {
    int64_t     assigned = 0, projectId = 0;
    std::string summary;
};
LYN_JSON(BalanceResult, assigned, projectId, summary);

struct ExportResult {
    std::string projectCode;
    int64_t     rows = 0;
    std::string storagePath, downloadUrl, summary;
};
LYN_JSON(ExportResult, projectCode, rows, storagePath, downloadUrl, summary);

struct Health {
    bool        ok = true;
    std::string app = "SprintFlow (Lyn-C++)";
    int64_t     projects = 0, tasks = 0, users = 0;
};
LYN_JSON(Health, ok, app, projects, tasks, users);

/* ---- Who is there ---- */

std::optional<Account> currentUser();
Account                requireUser();  // throws 401 for a visitor
std::optional<Account> findUser(int64_t id);
std::vector<Account>   demoUsers();

/* ---- What the pages load. A project code that isn't there gives the first project. ---- */

std::vector<ProjectLink> listProjects();
Board                    loadBoard(const std::string& projectCode);
Metrics                  loadMetrics(const std::string& projectCode);
TaskDetail               loadTask(int64_t id);  // throws 404
SprintOverview           loadSprints(const std::string& projectCode);
Team                     loadTeam();
Insights                 loadInsights(const std::string& projectCode);
std::vector<CheckItem>   loadChecklist(int64_t taskId);  // throws 404

/* ---- Small things ---- */

void      logActivity(int64_t projectId, int64_t taskId, const std::string& actor, const std::string& action, const std::string& summary);
lyn::Json orNull(int64_t id);  // 0 is NULL in the database

}
