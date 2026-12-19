#include "coop.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <random>

namespace Db = lyn::Db;
namespace Date = lyn::Date;
using lyn::RpcError;

namespace coop {

/* ================= The first start: tables, demo data, rights ================= */

static const std::string SCHEMA = R"(
CREATE TABLE IF NOT EXISTS members (
  id INTEGER PRIMARY KEY AUTOINCREMENT, member_code TEXT UNIQUE NOT NULL, name TEXT NOT NULL,
  email TEXT UNIQUE NOT NULL, password_hash TEXT NOT NULL, phone TEXT NOT NULL DEFAULT '',
  department TEXT NOT NULL DEFAULT '', address TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT 'pending',
  is_employee INTEGER NOT NULL DEFAULT 0, staff_role TEXT NOT NULL DEFAULT 'none', monthly_salary REAL NOT NULL DEFAULT 0,
  is_director INTEGER NOT NULL DEFAULT 0, board_role TEXT NOT NULL DEFAULT 'none',
  share_capital REAL NOT NULL DEFAULT 0, regular_savings REAL NOT NULL DEFAULT 0, time_deposit REAL NOT NULL DEFAULT 0,
  reward_points INTEGER NOT NULL DEFAULT 0, pledged_share_capital REAL NOT NULL DEFAULT 0);
CREATE TABLE IF NOT EXISTS loan_configs (
  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, name TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',
  interest_rate_annual REAL NOT NULL, interest_method TEXT NOT NULL DEFAULT 'diminishing',
  min_amount REAL NOT NULL, max_amount REAL NOT NULL, min_term_months INTEGER NOT NULL, max_term_months INTEGER NOT NULL,
  processing_fee_pct REAL NOT NULL, required_comakers INTEGER NOT NULL DEFAULT 1,
  min_share_capital_ratio REAL NOT NULL DEFAULT 0.1, board_approval_above REAL NOT NULL DEFAULT 50000,
  is_appliance INTEGER NOT NULL DEFAULT 0);
CREATE TABLE IF NOT EXISTS loans (
  id INTEGER PRIMARY KEY AUTOINCREMENT, loan_number TEXT UNIQUE NOT NULL, member_id INTEGER NOT NULL,
  config_id INTEGER NOT NULL, config_code TEXT NOT NULL, config_name TEXT NOT NULL,
  is_appliance INTEGER NOT NULL DEFAULT 0, appliance_name TEXT NOT NULL DEFAULT '',
  principal REAL NOT NULL, term_months INTEGER NOT NULL, interest_rate_annual REAL NOT NULL,
  interest_method TEXT NOT NULL, processing_fee REAL NOT NULL, net_proceeds REAL NOT NULL,
  monthly_payment REAL NOT NULL, total_interest REAL NOT NULL, total_payable REAL NOT NULL,
  remaining_balance REAL NOT NULL, paid_months INTEGER NOT NULL DEFAULT 0,
  purpose TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT 'pending_staff',
  staff_reviewed_by TEXT NOT NULL DEFAULT '', created_at TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS comaker_requests (
  id INTEGER PRIMARY KEY AUTOINCREMENT, loan_id INTEGER NOT NULL, loan_number TEXT NOT NULL,
  borrower_id INTEGER NOT NULL, borrower_name TEXT NOT NULL, comaker_id INTEGER NOT NULL, comaker_name TEXT NOT NULL,
  guaranteed_amount REAL NOT NULL, status TEXT NOT NULL DEFAULT 'pending', note TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS store_products (
  id INTEGER PRIMARY KEY AUTOINCREMENT, sku TEXT UNIQUE NOT NULL, name TEXT NOT NULL, category TEXT NOT NULL,
  retail_price REAL NOT NULL, member_price REAL NOT NULL, stock INTEGER NOT NULL DEFAULT 0,
  appliance_eligible INTEGER NOT NULL DEFAULT 0, warranty_months INTEGER NOT NULL DEFAULT 0, description TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS store_orders (
  id INTEGER PRIMARY KEY AUTOINCREMENT, order_number TEXT UNIQUE NOT NULL, member_id INTEGER NOT NULL, member_name TEXT NOT NULL,
  product_id INTEGER NOT NULL, product_name TEXT NOT NULL, qty INTEGER NOT NULL, total_amount REAL NOT NULL,
  pay_method TEXT NOT NULL DEFAULT 'savings', status TEXT NOT NULL DEFAULT 'pending', created_at TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS raffles (
  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, title TEXT NOT NULL, prize TEXT NOT NULL,
  ticket_price REAL NOT NULL, max_tickets INTEGER NOT NULL, draw_date TEXT NOT NULL,
  status TEXT NOT NULL DEFAULT 'open', winner_name TEXT NOT NULL DEFAULT '', winning_ticket TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS raffle_tickets (
  id INTEGER PRIMARY KEY AUTOINCREMENT, raffle_id INTEGER NOT NULL, member_id INTEGER NOT NULL,
  member_name TEXT NOT NULL, ticket_code TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS board_resolutions (
  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, title TEXT NOT NULL, summary TEXT NOT NULL,
  proposed_by TEXT NOT NULL, status TEXT NOT NULL DEFAULT 'open', created_at TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS board_votes (
  id INTEGER PRIMARY KEY AUTOINCREMENT, resolution_id INTEGER NOT NULL, member_id INTEGER NOT NULL,
  member_name TEXT NOT NULL, vote TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS loan_votes (
  id INTEGER PRIMARY KEY AUTOINCREMENT, loan_id INTEGER NOT NULL, member_id INTEGER NOT NULL,
  member_name TEXT NOT NULL, vote TEXT NOT NULL, note TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS petty_cash (
  id INTEGER PRIMARY KEY AUTOINCREMENT, voucher_no TEXT UNIQUE NOT NULL, kind TEXT NOT NULL, category TEXT NOT NULL,
  amount REAL NOT NULL, payee TEXT NOT NULL, purpose TEXT NOT NULL, recorded_by TEXT NOT NULL, created_at TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS transactions (
  id INTEGER PRIMARY KEY AUTOINCREMENT, member_id INTEGER NOT NULL, reference TEXT NOT NULL,
  account_type TEXT NOT NULL, kind TEXT NOT NULL, amount REAL NOT NULL, note TEXT NOT NULL, created_at TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS audit_logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT, actor_name TEXT NOT NULL, action TEXT NOT NULL, detail TEXT NOT NULL, created_at TEXT NOT NULL);)";

/* In an empty database every table counts from 1: the numbers of members, loans and raffles below are those ids */
static const std::string DEMO_DATA = R"sql(
INSERT INTO members (member_code,name,email,password_hash,phone,department,address,status,is_employee,staff_role,
monthly_salary,is_director,board_role,share_capital,regular_savings,time_deposit,reward_points,pledged_share_capital) VALUES
('COOP-2026-001','Elena Santos','elena@coop.local','','0917-555-0101','Executive Governance','14 Mabini St, Quezon City','active',0,'none',0,1,'chair',85000,42000,50000,420,0),
('COOP-2026-002','Marco Reyes','marco@coop.local','','0917-555-0102','Credit & Loans Desk','88 Rizal Ave, Pasig City','active',1,'loan_officer',38000,0,'none',45000,26500,15000,210,0),
('COOP-2026-003','Carla Mendoza','carla@coop.local','','0917-555-0103','Operations','22 Katipunan Rd, Quezon City','active',0,'none',0,0,'none',32000,19800,10000,185,0),
('COOP-2026-004','David Lim','david@coop.local','','0917-555-0104','Treasury & Audit','5 Ayala Ext, Makati City','active',1,'accountant',44000,1,'treasurer',72000,54000,40000,340,0),
('COOP-2026-005','Sofia Cruz','sofia@coop.local','','0917-555-0105','Coop Mart & Petty','41 Shaw Blvd, Mandaluyong','active',1,'store_clerk',29500,0,'none',28000,14200,0,160,0),
('COOP-2026-006','Ramon Torres','ramon@coop.local','','0917-555-0106','Engineering','9 Ortigas Ave, San Juan','active',0,'none',0,1,'director',60000,31000,25000,260,0),
('COOP-2026-007','Lia Navarro','lia@coop.local','','0917-555-0107','Customer Care','77 Taft Ave, Manila','pending',0,'none',0,0,'none',0,0,0,0,5000);

INSERT INTO loan_configs (code,name,description,interest_rate_annual,interest_method,min_amount,max_amount,min_term_months,
max_term_months,processing_fee_pct,required_comakers,min_share_capital_ratio,board_approval_above,is_appliance) VALUES
('REG','Regular Multi-Purpose Loan','Flexible member loan for education, home repair, or personal needs.',12,'diminishing',5000,150000,3,24,2,2,0.25,50000,0),
('EMG','Emergency Assistance Loan','Fast-track assistance for medical or urgent family needs.',6,'flat',2000,30000,3,12,1,1,0.10,25000,0),
('APP','Appliance & Gadget Loan','Zero-hassle financing for Coop Mart appliances and laptops.',10,'flat',5000,100000,6,24,1.5,1,0.15,40000,1),
('CAL','Calamity & Livelihood Loan','Low-rate recovery and small-enterprise support for active members.',4,'diminishing',5000,80000,6,36,0.5,1,0.10,50000,0);

INSERT INTO store_products (sku,name,category,retail_price,member_price,stock,appliance_eligible,warranty_months,description) VALUES
('APP-REF-230','FrostFree Inverter Refrigerator 8.2 cu.ft','Appliances',24990,22490,8,1,24,'Energy-saving dual-cooling inverter refrigerator with tempered glass shelves.'),
('APP-AC-150','EcoCool Split-Type Inverter Aircon 1.5HP','Appliances',32500,29500,6,1,36,'Whisper-quiet 1.5HP inverter air conditioner with fast cool mode.'),
('APP-WM-080','TurboWash Automatic Washing Machine 8.5kg','Appliances',18500,16800,10,1,24,'Top-load fully automatic washer with tub clean and air-dry spin.'),
('APP-TV-055','VisionPlus 55" 4K UHD Google Smart TV','Appliances',27900,24900,5,1,24,'4K HDR display with Dolby Audio and built-in streaming apps.'),
('TECH-LT-014','WorkPro 14" Ryzen 5 Laptop (16GB / 512GB)','Tech & Work',36900,33500,7,1,12,'Lightweight productivity laptop suitable for work-from-home & students.'),
('GRO-RICE-25','Dinorado Premium Rice (25kg Sack)','Groceries',1650,1480,65,0,0,'Fresh harvest aromatic white rice sourced directly from partner farmers.'),
('GRO-OIL-05','Coop Harvest Cooking Oil (5L)','Groceries',540,485,42,0,0,'Pure fortified vegetable cooking oil for household kitchens.'),
('HOM-FAN-016','BreezeMax DC Inverter Stand Fan 16"','Home & Living',2890,2490,18,0,12,'12-speed brushless DC stand fan with remote control and timer.');

INSERT INTO loans (loan_number,member_id,config_id,config_code,config_name,is_appliance,appliance_name,principal,term_months,
interest_rate_annual,interest_method,processing_fee,net_proceeds,monthly_payment,total_interest,total_payable,remaining_balance,
paid_months,purpose,status,staff_reviewed_by,created_at) VALUES
('LN-2026-0001',3,1,'REG','Regular Multi-Purpose Loan',0,'',30000,6,12,'diminishing',600,29400,5176.45,1058.70,31058.70,20705.80,2,'Tuition & semester books','active','Marco Reyes','2026-08-25'),
('LN-2026-0002',5,3,'APP','Appliance & Gadget Loan',1,'FrostFree Inverter Refrigerator 8.2 cu.ft',20000,12,10,'flat',300,19700,1833.33,2000,22000,22000,0,'Appliance Loan: FrostFree Inverter Refrigerator','awaiting_comakers','','2026-11-28'),
('LN-2026-0003',3,1,'REG','Regular Multi-Purpose Loan',0,'',65000,12,12,'diminishing',1300,63700,5775.17,4302.04,69302.04,69302.04,0,'Home solar backup installation','pending_board','Marco Reyes','2026-11-27');

INSERT INTO comaker_requests (loan_id,loan_number,borrower_id,borrower_name,comaker_id,comaker_name,guaranteed_amount,status,note) VALUES
(1,'LN-2026-0001',3,'Carla Mendoza',2,'Marco Reyes',15000,'accepted','Approved co-maker commitment.'),
(1,'LN-2026-0001',3,'Carla Mendoza',6,'Ramon Torres',15000,'accepted','Happy to co-make.'),
(2,'LN-2026-0002',5,'Sofia Cruz',3,'Carla Mendoza',20000,'pending',''),
(3,'LN-2026-0003',3,'Carla Mendoza',2,'Marco Reyes',32500,'accepted','Confirmed.'),
(3,'LN-2026-0003',3,'Carla Mendoza',1,'Elena Santos',32500,'pending','');

INSERT INTO store_orders (order_number,member_id,member_name,product_id,product_name,qty,total_amount,pay_method,status,created_at) VALUES
('ORD-2026-001',3,'Carla Mendoza',6,'Dinorado Premium Rice (25kg Sack)',2,2960,'savings','completed','2026-11-20'),
('ORD-2026-002',5,'Sofia Cruz',1,'FrostFree Inverter Refrigerator 8.2 cu.ft',1,22490,'appliance_loan','pending','2026-11-28');

INSERT INTO raffles (code,title,prize,ticket_price,max_tickets,draw_date,status,winner_name,winning_ticket) VALUES
('RAF-2026-DEC','Year-End BayaniCoop Grand Raffle','VisionPlus 55" 4K Smart TV + ₱15,000 Cash',100,200,'2026-12-28','open','',''),
('RAF-2026-Q4','Mid-Quarter Member Appreciation Draw','Dinorado Rice 1-Year Supply (6 Sacks)',50,150,'2026-12-22','open','','');

INSERT INTO raffle_tickets (raffle_id,member_id,member_name,ticket_code) VALUES
(1,1,'Elena Santos','RAF-2026-DEC-001'),(1,1,'Elena Santos','RAF-2026-DEC-002'),
(1,3,'Carla Mendoza','RAF-2026-DEC-003'),(1,2,'Marco Reyes','RAF-2026-DEC-004'),
(2,3,'Carla Mendoza','RAF-2026-Q4-001'),(2,5,'Sofia Cruz','RAF-2026-Q4-002');

INSERT INTO board_resolutions (code,title,summary,proposed_by,status,created_at) VALUES
('RES-2026-011','Annual 6.5% Patronage Refund & Share Dividend','Declare 6.5% dividend on Share Capital (CBU) and 3% patronage refund on Coop Mart purchases for FY 2026.','Elena Santos','open','2026-11-26'),
('RES-2026-012','Expand Solar & Green Appliance Loan Ceiling to ₱120,000','Raise Appliance & Gadget Loan cap for inverter appliances and residential solar kits.','David Lim','open','2026-11-29');

INSERT INTO board_votes (resolution_id,member_id,member_name,vote) VALUES
(1,1,'Elena Santos','approve'),(1,4,'David Lim','approve'),(2,4,'David Lim','approve');

INSERT INTO loan_votes (loan_id,member_id,member_name,vote,note) VALUES
(3,1,'Elena Santos','approve','Good standing & ample CBU.');

INSERT INTO petty_cash (voucher_no,kind,category,amount,payee,purpose,recorded_by,created_at) VALUES
('PC-2026-001','replenish','Fund Replenishment',25000,'Treasury Vault','Opening Monthly Petty Cash Imprest Fund','David Lim','2026-11-01'),
('PC-2026-002','disburse','Office Supplies',1850,'National Book Store','Passbooks, thermal receipt rolls & ledger folders','Sofia Cruz','2026-11-12'),
('PC-2026-003','disburse','Utilities & Logistics',2400,'Metro Courier Express','Appliance delivery fuel & branch dispatch','Sofia Cruz','2026-11-21'),
('PC-2026-004','disburse','Member Assembly',3200,'Kainan ng Bayan','Refreshments for General Assembly orientation','Sofia Cruz','2026-11-27');

INSERT INTO transactions (member_id,reference,account_type,kind,amount,note,created_at) VALUES
(1,'TXN-1001','shareCapital','deposit',15000,'Q4 Share Capital (CBU) top-up','2026-11-05'),
(1,'TXN-1002','regularSavings','deposit',8000,'Monthly payroll savings deposit','2026-11-15'),
(3,'TXN-1003','regularSavings','deposit',5000,'Monthly cooperative savings','2026-11-01'),
(3,'TXN-1004','loan','payment',-5176.45,'Installment #2 for LN-2026-0001','2026-11-01'),
(3,'TXN-1005','regularSavings','purchase',-2960,'Coop Mart Order ORD-2026-001','2026-11-20'),
(4,'TXN-1006','timeDeposit','deposit',20000,'6-Month Coop Time Deposit placement','2026-11-10');

INSERT INTO audit_logs (actor_name,action,detail,created_at) VALUES
('Elena Santos','BOARD_VOTE','Voted APPROVE on LN-2026-0003 (₱65,000.00)','2026-11-30'),
('Marco Reyes','LOAN_ENDORSED','Endorsed Carla Mendoza loan LN-2026-0003 to Board of Directors','2026-11-28'),
('Sofia Cruz','PETTY_CASH','Recorded voucher PC-2026-004 (₱3,200.00) for Member Assembly','2026-11-27'),
('Carla Mendoza','STORE_ORDER','Placed Coop Mart order ORD-2026-001 (₱2,960.00)','2026-11-20');
)sql";

static void define_rights() {
    namespace Perms = lyn::Perms;
    Perms::define("coop.member", "Members", "Own savings, loans, orders and raffle tickets");
    Perms::define("coop.manage", "Staff", "Approvals, employees, petty cash, orders and raffle draws");
    Perms::define("coop.board", "Board", "Vote on loans and resolutions");
    Perms::defineRole("chair", "Board Chairperson");
    Perms::defineRole("director", "Board Director");
    Perms::defineRole("staff", "Cooperative Staff");
    Perms::defineRole("member", "Regular Member");
    Perms::grantRole("chair", "*");
    Perms::grantRole("director", "coop.*");
    Perms::grantRole("staff", {"coop.manage", "coop.member"});
    Perms::grantRole("member", "coop.member");

    // Who still waits for approval gets no role, and so no right to anything
    for (const Member& m : Db::query<Member>("SELECT id,is_director,board_role,is_employee FROM members WHERE status='active'")) {
        const std::string role = m.board_role == "chair" ? "chair" : m.is_director ? "director" : m.is_employee ? "staff" : "member";
        Perms::assignRole(std::to_string(m.id), role);
    }
}

static void start() {
    Db::execScript(SCHEMA);
    if (Db::scalarInt("SELECT COUNT(*) FROM members") == 0) {
        Db::execScript(DEMO_DATA);
        Db::exec("UPDATE members SET password_hash=?", {lyn::Auth::hash("coop1234")});
    }
    define_rights();
    for (const char* channel : {"coop", "loans", "savings", "store", "raffles", "board", "petty_cash"})
        lyn::Live::allow(channel, "auth");
}

/* ================= Money and the books ================= */

static double      round2(double x) { return std::floor(x * 100 + 0.5) / 100; }
static std::string peso(double amount) { return "₱" + lyn::Fmt::money(amount, ""); }

static void audit(const std::string& actor, const std::string& action, const std::string& detail) {
    Db::exec("INSERT INTO audit_logs (actor_name,action,detail,created_at) VALUES (?,?,?,?)", {actor, action, detail, Date::today()});
}

/* A line in the ledger of a member; what goes out is below zero */
static void post(int64_t member_id, const std::string& account, const std::string& kind, double amount, const std::string& note) {
    const std::string reference = std::format("TXN-{}", Date::now() % 1000000);
    Db::exec("INSERT INTO transactions (member_id,reference,account_type,kind,amount,note,created_at) VALUES (?,?,?,?,?,?,?)",
             {member_id, reference, account, kind, round2(amount), note, Date::today()});
}

static void set_savings(int64_t member_id, double savings) {
    Db::exec("UPDATE members SET regular_savings=? WHERE id=?", {round2(savings), member_id});
}

/* The number of the next row of a table: LN-2026-0004 */
static int64_t next_number(const std::string& table) { return Db::scalarInt("SELECT COUNT(*) FROM " + table) + 1; }

/* The total of a statement that sums; 0 for no rows */
static double total(const std::string& sql, const lyn::Args& args) { return Db::one(sql, args).num("total"); }

/* ================= Who is there ================= */

/* Every column but the password */
static const std::string MEMBER =
    "SELECT id,member_code,name,email,phone,department,address,status,is_employee,staff_role,monthly_salary,is_director,"
    "board_role,share_capital,regular_savings,time_deposit,reward_points,pledged_share_capital FROM members ";

static std::string role_label(const Member& m) {
    if (m.isDirector && m.isEmployee) return "Board Treasurer & Staff";
    if (m.isDirector) {
        if (m.board_role == "chair") return "Board Chairperson";
        return m.board_role == "treasurer" ? "Board Treasurer" : "Board Director";
    }
    if (m.isEmployee) {
        if (m.staff_role == "loan_officer") return "Employee · Loan Officer";
        if (m.staff_role == "store_clerk") return "Store Clerk & Petty Cash";
        return m.staff_role == "accountant" ? "Employee · Accountant" : "Cooperative Employee";
    }
    return m.active() ? "Active Member" : "Pending Approval";
}

/* One member, with what the pages show beside the columns */
static std::optional<Member> find_member(const std::string& where, const lyn::Args& args) {
    auto m = Db::one<Member>(MEMBER + where, args);
    if (!m) return m;
    const double savings = m->share_capital + m->regular_savings + m->time_deposit;
    m->isEmployee = m->is_employee != 0;
    m->isDirector = m->is_director != 0;
    m->memberCode = m->member_code;
    m->staffRole = m->staff_role;
    m->boardRole = m->board_role;
    m->shareCapital = m->share_capital;
    m->regularSavings = m->regular_savings;
    m->timeDeposit = m->time_deposit;
    m->totalSavings = round2(savings);
    m->rewardPoints = m->reward_points;
    m->shareCapitalFmt = peso(m->share_capital);
    m->regularSavingsFmt = peso(m->regular_savings);
    m->timeDepositFmt = peso(m->time_deposit);
    m->totalSavingsFmt = peso(savings);
    m->roleLabel = role_label(*m);
    return m;
}

static void log_in(const Member& member) {
    lyn::Session::del("coop_signed_out");
    lyn::Auth::login(member);
}

std::optional<Member> current_member() {
    if (const lyn::Json user = lyn::Auth::user())
        if (auto member = find_member("WHERE id=?", {user.integer("id")})) return member;
    // While developing, the demo starts signed in as Elena Santos (Board Chairperson) until Sign Out
    if (!lyn::isDev() || lyn::Session::get("coop_signed_out")) return std::nullopt;
    auto elena = find_member("WHERE email='elena@coop.local'", {});
    if (elena) lyn::Auth::login(*elena);
    return elena;
}

std::optional<Member> page_member(bool staff_only) {
    auto member = current_member();
    if (member && member->active() && (!staff_only || lyn::can("coop.manage"))) return member;
    lyn::Page::redirect(!member ? "/login" : !member->active() ? "/pending" : "/");
    return std::nullopt;
}

static Member require_member() {
    const auto member = current_member();
    if (!member) throw RpcError("Sign in required.", 401);
    if (!member->active()) throw RpcError("Membership pending approval.", 403);
    return *member;
}

static Member require_staff(const std::string& otherwise = "Staff or Board access required.") {
    const Member member = require_member();
    if (!member.staff()) throw RpcError(otherwise, 403);
    return member;
}

static Member require_director(const std::string& otherwise = "Board of Directors role required.") {
    const Member member = require_member();
    if (!member.isDirector) throw RpcError(otherwise, 403);
    return member;
}

SignedIn sign_in(const std::string& email, const std::string& password) {
    if (email.empty() || password.size() < 4) throw RpcError("Email and password required.", 422);
    const lyn::Json row = Db::one("SELECT id,password_hash FROM members WHERE LOWER(email)=LOWER(?)", {email});
    if (!lyn::Auth::verify(password, row.str("password_hash")) || row.isNull())
        throw RpcError("Invalid email or password (demo password: coop1234).", 401);
    const Member member = *find_member("WHERE id=?", {row.integer("id")});
    log_in(member);
    return {member.active() ? "/" : "/pending", member};
}

Redirect sign_in_demo(const std::string& email) {
    const auto member = find_member("WHERE LOWER(email)=LOWER(?)", {email});
    if (!member) throw RpcError("Demo account not found.", 404);
    log_in(*member);
    return {member->active() ? "/" : "/pending"};
}

void sign_out() {
    lyn::Auth::logout();
    lyn::Session::set("coop_signed_out", true);
}

Redirect sign_up(const SignUpForm& form) {
    if (form.name.size() < 2 || form.email.find('@') == std::string::npos || form.password.size() < 4)
        throw RpcError("Name, valid email, and password (min 4 chars) are required.", 422);
    if (Db::scalarInt("SELECT COUNT(*) FROM members WHERE LOWER(email)=LOWER(?)", {form.email}) > 0)
        throw RpcError("An account with that email already exists.", 409);

    const std::string code = std::format("COOP-2026-{:03}", next_number("members"));
    Db::exec("INSERT INTO members (member_code,name,email,password_hash,phone,department,address,status,pledged_share_capital) "
             "VALUES (?,?,?,?,?,?,?,'pending',?)",
             {code, form.name, form.email, lyn::Auth::hash(form.password), form.phone, form.department, form.address,
              form.pledge >= 500 ? form.pledge : 5000});
    const int64_t id = Db::lastId();
    audit(form.name, "MEMBER_SIGNUP", std::format("Submitted membership application ({}, pledged {})", code, peso(form.pledge)));
    log_in(*find_member("WHERE id=?", {id}));
    return {"/pending"};
}

/* ================= Dashboard, balances and savings ================= */

Badges badges() {
    const auto count = [](const std::string& rows, const lyn::Args& args = {}) {
        return Db::scalarInt("SELECT COUNT(*) FROM " + rows, args);
    };
    const auto member = current_member();
    return {
        .pendingCoMaker = count("comaker_requests WHERE comaker_id=? AND status='pending'", {member ? member->id : 0}),
        .pendingOrders = count("store_orders WHERE status='pending'"),
        .pendingApprovals = count("members WHERE status='pending'") + count("loans WHERE status IN ('pending_staff','awaiting_comakers')"),
        .pendingBoard = count("loans WHERE status='pending_board'") + count("board_resolutions WHERE status='open'"),
    };
}

static void fill(Dashboard& d) {
    d.member = require_member();
    d.badges = badges();
    const lyn::Args me = {d.member.id};
    d.loanBalance = total("SELECT SUM(remaining_balance) AS total FROM loans WHERE member_id=? AND status='active'", me);
    d.loanBalanceFmt = peso(d.loanBalance);
    d.netEquityFmt = peso(d.member.totalSavings - d.loanBalance);
    d.coMakerExposureFmt =
        peso(total("SELECT SUM(guaranteed_amount) AS total FROM comaker_requests WHERE comaker_id=? AND status='accepted'", me));
    d.myTicketCount = Db::scalarInt("SELECT COUNT(*) FROM raffle_tickets WHERE member_id=?", me);

    d.pendingCoMakerList = Db::query<Invitation>(
        "SELECT id,loan_id,loan_number,borrower_name,guaranteed_amount FROM comaker_requests "
        "WHERE comaker_id=? AND status='pending' ORDER BY id DESC", me);
    for (Invitation& i : d.pendingCoMakerList) i.guaranteedFmt = peso(i.guaranteed_amount);
    d.pendingCoMakerCount = std::ssize(d.pendingCoMakerList);

    d.openResolutions = Db::query<OpenResolution>(
        "SELECT r.id,r.code,r.title,(SELECT COUNT(*) FROM board_votes v WHERE v.resolution_id=r.id) AS vote_count "
        "FROM board_resolutions r WHERE r.status='open' ORDER BY r.id DESC");
    d.recentTxns = Db::query<Movement>(
        "SELECT reference,account_type,kind,amount,note,created_at FROM transactions WHERE member_id=? ORDER BY id DESC LIMIT 8", me);
    for (Movement& m : d.recentTxns) m.amountFmt = peso(m.amount);
    d.recentAudit = Db::query<AuditEntry>("SELECT actor_name,action,detail,created_at FROM audit_logs ORDER BY id DESC LIMIT 8");
}

Dashboard dashboard() {
    Dashboard d;
    fill(d);
    return d;
}

Balances balances() {
    Balances b;
    fill(b);
    b.allTxns = Db::query<LedgerEntry>(
        "SELECT id,reference,account_type,kind,amount,note,created_at FROM transactions WHERE member_id=? ORDER BY id DESC LIMIT 50",
        {b.member.id});
    for (LedgerEntry& entry : b.allTxns) entry.amountFmt = peso(entry.amount);
    return b;
}

/* Takes an amount from a balance, or says that there isn't enough */
static void take(double& balance, double amount, const std::string& otherwise) {
    if (balance < amount) throw RpcError(otherwise, 422);
    balance = round2(balance - amount);
}

Balances move_savings(const std::string& kind, const std::string& account, double amount, const std::string& note) {
    Member m = require_member();
    if (!(amount > 0 && amount <= 5'000'000)) throw RpcError("Enter a valid positive amount.", 422);
    amount = round2(amount);
    double& balance = account == "shareCapital" ? m.share_capital : account == "timeDeposit" ? m.time_deposit : m.regular_savings;
    const auto words = [&](const std::string& otherwise) { return note.empty() ? otherwise : note; };

    Db::transaction([&] {
        if (kind == "deposit") {
            balance = round2(balance + amount);
            post(m.id, account, "deposit", amount, words("Member deposit"));
        } else if (kind == "withdraw") {
            if (account == "shareCapital") throw RpcError("Share Capital (CBU) cannot be withdrawn while active.", 422);
            take(balance, amount, std::format("Insufficient {} balance.", account == "timeDeposit" ? "Time Deposit" : "Regular Savings"));
            post(m.id, account, "withdraw", -amount, words("Member withdrawal"));
        } else if (kind == "transfer_to_cbu") {
            take(m.regular_savings, amount, "Insufficient Regular Savings balance for CBU transfer.");
            m.share_capital = round2(m.share_capital + amount);
            post(m.id, "shareCapital", "transfer", amount, words("Transferred from Regular Savings to CBU"));
        } else {
            throw RpcError("Unknown savings operation.", 422);
        }
        Db::exec("UPDATE members SET share_capital=?, regular_savings=?, time_deposit=? WHERE id=?",
                 {m.share_capital, m.regular_savings, m.time_deposit, m.id});
        audit(m.name, "SAVINGS_TX", std::format("{} {} on {}", kind, peso(amount), account));
    });
    lyn::Live::emit("savings");
    return balances();
}

/* ================= Loans and co-makers ================= */

static std::vector<Product> products(const std::string& where = "") {
    auto list = Db::query<Product>("SELECT * FROM store_products " + where + " ORDER BY id");
    for (Product& p : list) {
        p.retailFmt = peso(p.retail_price);
        p.memberFmt = peso(p.member_price);
    }
    return list;
}

Loans loans() {
    const int64_t me = require_member().id;
    Loans         all;
    all.configs = Db::query<LoanConfig>("SELECT * FROM loan_configs ORDER BY id");
    all.myLoans = Db::query<MyLoan>("SELECT * FROM loans WHERE member_id=? ORDER BY id DESC", {me});
    for (MyLoan& loan : all.myLoans) {
        loan.principalFmt = peso(loan.principal);
        loan.monthlyFmt = peso(loan.monthly_payment);
        loan.remainingFmt = peso(loan.remaining_balance);
    }
    all.coMakerRequests = Db::query<CoMakerRequest>("SELECT * FROM comaker_requests WHERE comaker_id=? ORDER BY id DESC", {me});
    for (CoMakerRequest& request : all.coMakerRequests) request.guaranteedFmt = peso(request.guaranteed_amount);
    all.eligibleCoMakers =
        Db::query<CoMaker>("SELECT id,name,member_code,share_capital FROM members WHERE status='active' AND id!=? ORDER BY name", {me});
    all.appliances = products("WHERE appliance_eligible=1");
    return all;
}

/* Asks the co-makers, each for the same share */
static void invite_comakers(const Member& borrower, int64_t loan_id, const std::string& number, const LoanForm& form) {
    std::vector<int64_t> ids;
    if (form.comaker1 > 0) ids.push_back(form.comaker1);
    if (form.comaker2 > 0 && form.comaker2 != form.comaker1) ids.push_back(form.comaker2);
    for (const int64_t id : ids) {
        const auto comaker = Db::one<CoMaker>("SELECT id,name FROM members WHERE id=?", {id});
        if (!comaker) continue;
        Db::exec("INSERT INTO comaker_requests (loan_id,loan_number,borrower_id,borrower_name,comaker_id,comaker_name,guaranteed_amount) "
                 "VALUES (?,?,?,?,?,?,?)",
                 {loan_id, number, borrower.id, borrower.name, id, comaker->name, round2(form.principal / static_cast<double>(ids.size()))});
    }
}

NewLoan apply_for_loan(const LoanForm& wanted) {
    const Member me = require_member();
    const auto   config = Db::one<LoanConfig>("SELECT * FROM loan_configs WHERE id=?", {wanted.config_id});
    if (!config) throw RpcError("Loan product not found.", 404);

    LoanForm    form = wanted;
    std::string appliance;
    if (form.appliance_id > 0) {
        const auto product = Db::one<Product>("SELECT * FROM store_products WHERE id=?", {form.appliance_id});
        if (!product) throw RpcError("Appliance not found.", 404);
        appliance = product->name;
        form.principal = round2(product->member_price - std::max(form.down_payment, 0.0));
    }
    if (!(form.principal >= config->min_amount && form.principal <= config->max_amount))
        throw RpcError(std::format("Loan amount must be between {} and {}.", peso(config->min_amount), peso(config->max_amount)), 422);
    if (form.term_months < config->min_term_months || form.term_months > config->max_term_months)
        throw RpcError(std::format("Term must be between {} and {} months.", config->min_term_months, config->max_term_months), 422);
    if (form.purpose.empty()) form.purpose = appliance.empty() ? "Member loan" : appliance;

    const auto terms = lyn::Finance::amortCalc(form.principal, config->interest_rate_annual, static_cast<int>(form.term_months),
                                               config->processing_fee_pct, config->interest_method == "flat");
    const std::string number = std::format("LN-2026-{:04}", next_number("loans"));
    const bool        asks = form.comaker1 > 0 || form.comaker2 > 0;
    Db::transaction([&] {
        Db::exec("INSERT INTO loans (loan_number,member_id,config_id,config_code,config_name,is_appliance,appliance_name,principal,"
                 "term_months,interest_rate_annual,interest_method,processing_fee,net_proceeds,monthly_payment,total_interest,"
                 "total_payable,remaining_balance,purpose,status,created_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                 {number, me.id, config->id, config->code, config->name, config->is_appliance || !appliance.empty() ? 1 : 0, appliance,
                  form.principal, form.term_months, config->interest_rate_annual, config->interest_method, terms.processingFee,
                  terms.netProceeds, terms.monthlyPayment, terms.totalInterest, terms.totalPayable, terms.totalPayable, form.purpose,
                  asks ? "awaiting_comakers" : "pending_staff", Date::today()});
        invite_comakers(me, Db::lastId(), number, form);
        audit(me.name, "LOAN_APPLIED", std::format("Applied for {} ({}, {} mos)", number, peso(form.principal), form.term_months));
    });
    lyn::Live::emit("loans");
    return {.loanNumber = number};
}

void answer_comaker(int64_t request_id, const std::string& decision, const std::string& note) {
    const Member me = require_member();
    const auto   request = Db::one<CoMakerRequest>("SELECT * FROM comaker_requests WHERE id=? AND comaker_id=?", {request_id, me.id});
    if (!request) throw RpcError("Co-maker request not found.", 404);
    const bool accepts = decision == "accept";

    Db::transaction([&] {
        Db::exec("UPDATE comaker_requests SET status=?, note=? WHERE id=?", {accepts ? "accepted" : "declined", note, request_id});
        // One no ends it; the last yes sends the loan on to staff
        const auto open = Db::scalarInt("SELECT COUNT(*) FROM comaker_requests WHERE loan_id=? AND status!='accepted'", {request->loan_id});
        if (!accepts || open == 0)
            Db::exec("UPDATE loans SET status=? WHERE id=? AND status='awaiting_comakers'",
                     {accepts ? "pending_staff" : "rejected", request->loan_id});
        audit(me.name, "COMAKER_RESPONSE",
              std::format("{} co-maker guarantee for {}", accepts ? "Accepted" : "Declined", request->loan_number));
    });
    lyn::Live::emit("loans");
}

Payment pay_installment(int64_t loan_id) {
    const Member me = require_member();
    const auto   loan = Db::one<Loan>("SELECT * FROM loans WHERE id=? AND member_id=? AND status='active'", {loan_id, me.id});
    if (!loan) throw RpcError("Active loan not found.", 404);
    const double pays = std::min(loan->monthly_payment, loan->remaining_balance);
    if (me.regular_savings < pays) throw RpcError("Insufficient Regular Savings to pay installment.", 422);

    const double  left = round2(loan->remaining_balance - pays);
    const int64_t month = loan->paid_months + 1;
    Db::transaction([&] {
        Db::exec("UPDATE loans SET remaining_balance=?, paid_months=?, status=? WHERE id=?",
                 {left, month, left > 0 ? "active" : "paid", loan_id});
        set_savings(me.id, me.regular_savings - pays);
        post(me.id, "loan", "payment", -pays, std::format("Installment #{} for {}", month, loan->loan_number));
        audit(me.name, "LOAN_PAYMENT", std::format("Paid {} installment #{} on {}", peso(pays), month, loan->loan_number));
    });
    lyn::Live::emit("loans");
    return {.remaining = left};
}

/* ================= The store ================= */

Store store() {
    const Member me = require_member();
    Store        s{.products = products()};
    s.orders = me.staff() ? Db::query<Order>("SELECT * FROM store_orders ORDER BY id DESC LIMIT 30")
                          : Db::query<Order>("SELECT * FROM store_orders WHERE member_id=? ORDER BY id DESC LIMIT 30", {me.id});
    for (Order& o : s.orders) o.totalFmt = peso(o.total_amount);
    return s;
}

NewOrder order(int64_t product_id, int64_t qty, const std::string& pay_method) {
    const Member me = require_member();
    if (qty < 1 || qty > 20) throw RpcError("Quantity must be between 1 and 20.", 422);
    const auto product = Db::one<Product>("SELECT * FROM store_products WHERE id=?", {product_id});
    if (!product) throw RpcError("Product not found.", 404);
    if (product->stock < qty) throw RpcError("Not enough stock available.", 422);

    const double      price = round2(product->member_price * static_cast<double>(qty));
    const std::string method = pay_method.empty() ? "savings" : pay_method;
    const bool        from_savings = method == "savings";
    if (from_savings && me.regular_savings < price) throw RpcError("Insufficient Regular Savings balance.", 422);

    const std::string number = std::format("ORD-2026-{:03}", next_number("store_orders"));
    Db::transaction([&] {
        Db::exec("UPDATE store_products SET stock=stock-? WHERE id=?", {qty, product_id});
        Db::exec("INSERT INTO store_orders (order_number,member_id,member_name,product_id,product_name,qty,total_amount,pay_method,created_at) "
                 "VALUES (?,?,?,?,?,?,?,?,?)",
                 {number, me.id, me.name, product_id, product->name, qty, price, method, Date::today()});
        if (from_savings) {
            set_savings(me.id, me.regular_savings - price);
            Db::exec("UPDATE members SET reward_points=reward_points+? WHERE id=?", {static_cast<int64_t>(price / 100), me.id});
            post(me.id, "regularSavings", "purchase", -price, "Coop Mart Order " + number);
        }
        audit(me.name, "STORE_ORDER", std::format("Ordered {}x {} ({})", qty, product->name, peso(price)));
    });
    lyn::Live::emit("store");
    return {.orderNumber = number};
}

void set_order_status(int64_t order_id, const std::string& status) {
    const Member me = require_staff("Staff access required.");
    Db::exec("UPDATE store_orders SET status=? WHERE id=?", {status, order_id});
    audit(me.name, "ORDER_STATUS", std::format("Updated order #{} to {}", order_id, status));
    lyn::Live::emit("store");
}

/* ================= Raffles ================= */

Raffles raffles() {
    const int64_t me = require_member().id;
    Raffles       all;
    all.raffles = Db::query<Raffle>(
        "SELECT r.*,(SELECT COUNT(*) FROM raffle_tickets t WHERE t.raffle_id=r.id) AS soldCount,"
        "(SELECT COUNT(*) FROM raffle_tickets t WHERE t.raffle_id=r.id AND t.member_id=?) AS myTickets FROM raffles r ORDER BY r.id",
        {me});
    for (Raffle& raffle : all.raffles) raffle.priceFmt = peso(raffle.ticket_price);
    all.myTickets = Db::query<Ticket>(
        "SELECT t.ticket_code,r.title AS raffle_title,r.draw_date FROM raffle_tickets t JOIN raffles r ON r.id=t.raffle_id "
        "WHERE t.member_id=? ORDER BY t.id DESC", {me});
    return all;
}

void buy_tickets(int64_t raffle_id, int64_t qty) {
    const Member me = require_member();
    if (qty < 1 || qty > 10) throw RpcError("Buy between 1 and 10 tickets.", 422);
    const auto raffle = Db::one<Raffle>("SELECT * FROM raffles WHERE id=? AND status='open'", {raffle_id});
    if (!raffle) throw RpcError("Open raffle not found.", 404);
    const double price = round2(raffle->ticket_price * static_cast<double>(qty));
    if (me.regular_savings < price) throw RpcError("Insufficient Regular Savings.", 422);

    Db::transaction([&] {
        set_savings(me.id, me.regular_savings - price);
        const int64_t sold = Db::scalarInt("SELECT COUNT(*) FROM raffle_tickets WHERE raffle_id=?", {raffle_id});
        for (int64_t i = 1; i <= qty; i++)
            Db::exec("INSERT INTO raffle_tickets (raffle_id,member_id,member_name,ticket_code) VALUES (?,?,?,?)",
                     {raffle_id, me.id, me.name, std::format("{}-{:03}", raffle->code, sold + i)});
        post(me.id, "regularSavings", "raffle", -price, std::format("Bought {} ticket(s) for {}", qty, raffle->code));
        audit(me.name, "RAFFLE_TICKETS", std::format("Purchased {} ticket(s) for {}", qty, raffle->code));
    });
    lyn::Live::emit("raffles");
}

Winner draw(int64_t raffle_id) {
    const Member me = require_staff("Staff or Board access required to draw winner.");
    const auto   tickets = Db::query<Winner>(
        "SELECT t.member_name AS winner,t.ticket_code AS ticket FROM raffle_tickets t JOIN raffles r ON r.id=t.raffle_id "
        "WHERE t.raffle_id=? AND r.status='open'", {raffle_id});
    if (tickets.empty()) throw RpcError("No open raffle with sold tickets.", 422);

    // The random numbers of the system, so nobody can work out who wins; every ticket has the same chance
    std::random_device random;
    const Winner&      drawn = tickets[std::uniform_int_distribution<std::size_t>(0, tickets.size() - 1)(random)];
    Db::exec("UPDATE raffles SET status='drawn', winner_name=?, winning_ticket=? WHERE id=?", {drawn.winner, drawn.ticket, raffle_id});
    audit(me.name, "RAFFLE_DRAW", std::format("Drew winner {} ({})", drawn.winner, drawn.ticket));
    lyn::Live::emit("raffles");
    return drawn;
}

/* ================= Approvals and employees ================= */

static const std::string LOANS_WITH_NAMES = "SELECT l.*,m.name AS member_name FROM loans l JOIN members m ON m.id=l.member_id ";

Approvals approvals() {
    Approvals all;
    all.pendingMembers = Db::query<Applicant>(
        "SELECT id,member_code,name,email,department,pledged_share_capital FROM members WHERE status='pending' ORDER BY id");
    for (Applicant& a : all.pendingMembers) a.pledgeFmt = peso(a.pledged_share_capital);
    all.pendingLoans = Db::query<PendingLoan>(
        LOANS_WITH_NAMES + "WHERE l.status IN ('pending_staff','awaiting_comakers','pending_board') ORDER BY l.id DESC");
    for (PendingLoan& loan : all.pendingLoans) loan.principalFmt = peso(loan.principal);
    return all;
}

void review_member(int64_t member_id, const std::string& decision) {
    const Member me = require_staff();
    const auto   applicant = Db::one<Applicant>(
        "SELECT id,name,pledged_share_capital FROM members WHERE id=? AND status='pending'", {member_id});
    if (!applicant) throw RpcError("No pending applicant with this number.", 404);
    const bool   approves = decision == "approve";
    const double pledge = applicant->pledged_share_capital;

    Db::transaction([&] {
        if (approves) {
            Db::exec("UPDATE members SET status='active', share_capital=share_capital+? WHERE id=?", {pledge, member_id});
            post(member_id, "shareCapital", "deposit", pledge, "Initial Share Capital (CBU) upon approval");
        } else {
            Db::exec("UPDATE members SET status='rejected' WHERE id=?", {member_id});
        }
        audit(me.name, "MEMBER_REVIEW", std::format("{} membership for {}", approves ? "Approved" : "Rejected", applicant->name));
    });
    if (approves) lyn::Perms::assignRole(std::to_string(member_id), "member");
    lyn::Live::emit("coop");
}

/* The money of an approved loan goes to the savings of the borrower; an appliance is paid for by the co-op */
static void pay_out(const Loan& loan) {
    if (loan.is_appliance) return;
    Db::exec("UPDATE members SET regular_savings=regular_savings+? WHERE id=?", {loan.net_proceeds, loan.member_id});
    post(loan.member_id, "regularSavings", "disbursement", loan.net_proceeds, "Loan proceeds for " + loan.loan_number);
}

void review_loan(int64_t loan_id, const std::string& decision) {
    const Member me = require_staff();
    const auto   loan = Db::one<Loan>("SELECT * FROM loans WHERE id=?", {loan_id});
    if (!loan) throw RpcError("Loan not found.", 404);
    const bool at_board = loan->status == "pending_board";
    if (!at_board && loan->status != "pending_staff" && loan->status != "awaiting_comakers")
        throw RpcError("This loan has been decided.", 409);
    if (at_board && !me.isDirector) throw RpcError("The Board decides about this loan.", 403);
    if (decision != "approve" && decision != "endorse" && decision != "reject")
        throw RpcError("Choose approve, endorse or reject.", 422);

    Db::transaction([&] {
        const std::string status = decision == "approve" ? "active" : decision == "endorse" ? "pending_board" : "rejected";
        Db::exec("UPDATE loans SET status=?, staff_reviewed_by=? WHERE id=?", {status, me.name, loan_id});
        if (decision == "approve") pay_out(*loan);
        audit(me.name, "LOAN_REVIEW", std::format("{} loan {}", decision, loan->loan_number));
    });
    lyn::Live::emit("loans");
}

Employees employees() {
    Employees all;
    all.employees = Db::query<Employee>(
        "SELECT id,member_code,name,email,department,staff_role,monthly_salary,is_director,board_role "
        "FROM members WHERE is_employee=1 ORDER BY id");
    for (Employee& e : all.employees) e.salaryFmt = peso(e.monthly_salary);
    all.loanConfigs = Db::query<LoanProduct>("SELECT * FROM loan_configs ORDER BY id");
    for (LoanProduct& product : all.loanConfigs) product.maxFmt = peso(product.max_amount);
    return all;
}

void set_loan_config(int64_t config_id, double rate, double max_amount, int64_t max_term) {
    const Member me = require_staff();
    if (rate < 0 || rate > 36 || max_amount < 1000 || max_term < 1) throw RpcError("Invalid loan config values.", 422);
    Db::exec("UPDATE loan_configs SET interest_rate_annual=?, max_amount=?, max_term_months=? WHERE id=?",
             {rate, max_amount, max_term, config_id});
    audit(me.name, "CONFIG_UPDATE", std::format("Updated loan product #{} ({:.1f}% p.a.)", config_id, rate));
}

/* ================= The board ================= */

static constexpr int QUORUM = 2;  // so many votes for it decide

Board board() {
    Board all;
    all.boardLoans = Db::query<BoardLoan>(LOANS_WITH_NAMES + "WHERE l.status='pending_board' ORDER BY l.id DESC");
    for (BoardLoan& loan : all.boardLoans) {
        loan.principalFmt = peso(loan.principal);
        loan.votes = Db::query<LoanVote>("SELECT member_name,vote,note FROM loan_votes WHERE loan_id=?", {loan.id});
    }
    all.resolutions = Db::query<Resolution>("SELECT * FROM board_resolutions ORDER BY id DESC");
    for (Resolution& r : all.resolutions) {
        r.votes = Db::query<Vote>("SELECT member_name,vote FROM board_votes WHERE resolution_id=?", {r.id});
        r.yesCount = std::ranges::count(r.votes, "approve", &Vote::vote);
        r.noCount = std::ranges::count(r.votes, "reject", &Vote::vote);
    }
    all.directors = Db::query<Director>("SELECT id,name,board_role,department FROM members WHERE is_director=1 ORDER BY id");
    return all;
}

void vote_on_loan(int64_t loan_id, const std::string& vote, const std::string& note) {
    const Member me = require_director("Board of Directors role required to vote.");
    Db::exec("DELETE FROM loan_votes WHERE loan_id=? AND member_id=?", {loan_id, me.id});
    Db::exec("INSERT INTO loan_votes (loan_id,member_id,member_name,vote,note) VALUES (?,?,?,?,?)",
             {loan_id, me.id, me.name, vote, note});
    if (Db::scalarInt("SELECT COUNT(*) FROM loan_votes WHERE loan_id=? AND vote='approve'", {loan_id}) >= QUORUM)
        review_loan(loan_id, "approve");
    audit(me.name, "BOARD_LOAN_VOTE", std::format("Voted {} on loan #{}", vote, loan_id));
    lyn::Live::emit("board");
}

NewResolution propose(const std::string& title, const std::string& summary) {
    const Member me = require_director();
    if (title.size() < 4) throw RpcError("Resolution title required.", 422);
    // The first resolution of the demo has number 11
    const std::string code = std::format("RES-2026-{:03}", next_number("board_resolutions") + 10);
    Db::exec("INSERT INTO board_resolutions (code,title,summary,proposed_by,created_at) VALUES (?,?,?,?,?)",
             {code, title, summary, me.name, Date::today()});
    audit(me.name, "BOARD_RESOLUTION", std::format("Proposed {}: {}", code, title));
    lyn::Live::emit("board");
    return {.code = code};
}

void vote_on_resolution(int64_t resolution_id, const std::string& vote) {
    const Member me = require_director();
    Db::exec("DELETE FROM board_votes WHERE resolution_id=? AND member_id=?", {resolution_id, me.id});
    Db::exec("INSERT INTO board_votes (resolution_id,member_id,member_name,vote) VALUES (?,?,?,?)",
             {resolution_id, me.id, me.name, vote});
    if (Db::scalarInt("SELECT COUNT(*) FROM board_votes WHERE resolution_id=? AND vote='approve'", {resolution_id}) >= QUORUM)
        Db::exec("UPDATE board_resolutions SET status='passed' WHERE id=?", {resolution_id});
    audit(me.name, "RESOLUTION_VOTE", std::format("Voted {} on resolution #{}", vote, resolution_id));
    lyn::Live::emit("board");
}

/* ================= Petty cash ================= */

PettyCash petty_cash() {
    PettyCash cash{.vouchers = Db::query<Voucher>("SELECT * FROM petty_cash ORDER BY id DESC")};
    double    in = 0, out = 0;
    for (Voucher& v : cash.vouchers) {
        (v.kind == "replenish" ? in : out) += v.amount;
        v.amountFmt = peso(v.amount);
    }
    cash.balance = round2(in - out);
    cash.balanceFmt = peso(in - out);
    cash.totalInFmt = peso(in);
    cash.totalOutFmt = peso(out);
    return cash;
}

PettyCash record_voucher(const std::string& kind, const std::string& category, double amount, const std::string& payee,
                         const std::string& purpose) {
    const Member me = require_staff("Staff or Treasurer access required.");
    if (!(amount > 0)) throw RpcError("Amount must be positive.", 422);
    if (kind == "disburse" && amount > petty_cash().balance) throw RpcError("Insufficient petty cash fund balance.", 422);
    const std::string number = std::format("PC-2026-{:03}", next_number("petty_cash"));
    Db::exec("INSERT INTO petty_cash (voucher_no,kind,category,amount,payee,purpose,recorded_by,created_at) VALUES (?,?,?,?,?,?,?,?)",
             {number, kind, category.empty() ? "General" : category, round2(amount), payee.empty() ? "Payee" : payee, purpose, me.name,
              Date::today()});
    audit(me.name, "PETTY_CASH", std::format("{} {} ({})", number, peso(amount), purpose));
    lyn::Live::emit("petty_cash");
    return petty_cash();
}

}  // namespace coop

void lyn_app_bootstrap(lyn::App&) { coop::start(); }
