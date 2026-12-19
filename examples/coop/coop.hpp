#pragma once
#include <lyn/lyn.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop {

/* ---- members ---- */

/* A row of members without the password, and the same in words for the pages */
struct Member {
    int64_t     id = 0;
    std::string member_code, name, email, phone, department, address, status;
    int         is_employee = 0;
    std::string staff_role = "none";
    double      monthly_salary = 0;
    int         is_director = 0;
    std::string board_role = "none";
    double      share_capital = 0, regular_savings = 0, time_deposit = 0;
    int64_t     reward_points = 0;
    double      pledged_share_capital = 0;

    bool        isEmployee = false, isDirector = false;
    std::string memberCode, staffRole, boardRole;
    double      shareCapital = 0, regularSavings = 0, timeDeposit = 0, totalSavings = 0;
    int64_t     rewardPoints = 0;
    std::string shareCapitalFmt, regularSavingsFmt, timeDepositFmt, totalSavingsFmt, roleLabel;

    bool active() const { return status == "active"; }
    bool staff() const { return isEmployee || isDirector; }
};
LYN_JSON(Member, id, member_code, name, email, phone, department, address, status, is_employee, staff_role,
         monthly_salary, is_director, board_role, share_capital, regular_savings, time_deposit, reward_points,
         pledged_share_capital, isEmployee, isDirector, memberCode, staffRole, boardRole, shareCapital,
         regularSavings, timeDeposit, totalSavings, rewardPoints, shareCapitalFmt, regularSavingsFmt,
         timeDepositFmt, totalSavingsFmt, roleLabel);

struct SignedIn {
    std::string redirect;
    Member      member;
};
LYN_JSON(SignedIn, redirect, member);

struct Redirect { std::string redirect; };
LYN_JSON(Redirect, redirect);

struct SignUpForm {
    std::string name, email, phone, department, address;
    double      pledge = 5000;
    std::string password;
};

struct Done { bool ok = true; };
LYN_JSON(Done, ok);

/* ---- dashboard and balances ---- */

struct Badges { int64_t pendingCoMaker = 0, pendingOrders = 0, pendingApprovals = 0, pendingBoard = 0; };
LYN_JSON(Badges, pendingCoMaker, pendingOrders, pendingApprovals, pendingBoard);

struct Invitation {
    int64_t     id = 0, loan_id = 0;
    std::string loan_number, borrower_name;
    double      guaranteed_amount = 0;
    std::string guaranteedFmt;
};
LYN_JSON(Invitation, id, loan_id, loan_number, borrower_name, guaranteed_amount, guaranteedFmt);

struct OpenResolution {
    int64_t     id = 0;
    std::string code, title;
    int64_t     vote_count = 0;
};
LYN_JSON(OpenResolution, id, code, title, vote_count);

struct Movement {
    std::string reference, account_type, kind;
    double      amount = 0;
    std::string note, created_at, amountFmt;
};
LYN_JSON(Movement, reference, account_type, kind, amount, note, created_at, amountFmt);

struct LedgerEntry : Movement { int64_t id = 0; };
LYN_JSON(LedgerEntry, id, reference, account_type, kind, amount, note, created_at, amountFmt);

struct AuditEntry { std::string actor_name, action, detail, created_at; };
LYN_JSON(AuditEntry, actor_name, action, detail, created_at);

struct Dashboard {
    Member                      member;
    Badges                      badges;
    double                      loanBalance = 0;
    std::string                 loanBalanceFmt, netEquityFmt, coMakerExposureFmt;
    int64_t                     pendingCoMakerCount = 0, myTicketCount = 0;
    std::vector<Invitation>     pendingCoMakerList;
    std::vector<OpenResolution> openResolutions;
    std::vector<Movement>       recentTxns;
    std::vector<AuditEntry>     recentAudit;
};
LYN_JSON(Dashboard, member, badges, loanBalance, loanBalanceFmt, netEquityFmt, coMakerExposureFmt, pendingCoMakerCount,
         myTicketCount, pendingCoMakerList, openResolutions, recentTxns, recentAudit);

/* The dashboard with the whole ledger */
struct Balances : Dashboard { std::vector<LedgerEntry> allTxns; };
LYN_JSON(Balances, member, badges, loanBalance, loanBalanceFmt, netEquityFmt, coMakerExposureFmt, pendingCoMakerCount,
         myTicketCount, pendingCoMakerList, openResolutions, recentTxns, recentAudit, allTxns);

/* ---- the store ---- */

struct Product {
    int64_t     id = 0;
    std::string sku, name, category;
    double      retail_price = 0, member_price = 0;
    int64_t     stock = 0;
    int         appliance_eligible = 0, warranty_months = 0;
    std::string description, retailFmt, memberFmt;
};
LYN_JSON(Product, id, sku, name, category, retail_price, member_price, stock, appliance_eligible, warranty_months,
         description, retailFmt, memberFmt);

struct Order {
    int64_t     id = 0;
    std::string order_number;
    int64_t     member_id = 0;
    std::string member_name;
    int64_t     product_id = 0;
    std::string product_name;
    int64_t     qty = 0;
    double      total_amount = 0;
    std::string pay_method, status, created_at, totalFmt;
};
LYN_JSON(Order, id, order_number, member_id, member_name, product_id, product_name, qty, total_amount, pay_method,
         status, created_at, totalFmt);

struct Store {
    std::vector<Product> products;
    std::vector<Order>   orders;
};
LYN_JSON(Store, products, orders);

struct NewOrder {
    bool        ok = true;
    std::string orderNumber;
};
LYN_JSON(NewOrder, ok, orderNumber);

/* ---- loans and co-makers ---- */

struct LoanConfig {
    int64_t     id = 0;
    std::string code, name, description;
    double      interest_rate_annual = 10;
    std::string interest_method = "diminishing";
    double      min_amount = 2000, max_amount = 150000;
    int64_t     min_term_months = 3, max_term_months = 24;
    double      processing_fee_pct = 1.5;
    int         required_comakers = 1;
    double      min_share_capital_ratio = 0.1, board_approval_above = 50000;
    int         is_appliance = 0;
};
LYN_JSON(LoanConfig, id, code, name, description, interest_rate_annual, interest_method, min_amount, max_amount,
         min_term_months, max_term_months, processing_fee_pct, required_comakers, min_share_capital_ratio,
         board_approval_above, is_appliance);

struct Loan {
    int64_t     id = 0;
    std::string loan_number;
    int64_t     member_id = 0, config_id = 0;
    std::string config_code, config_name;
    int         is_appliance = 0;
    std::string appliance_name;
    double      principal = 0;
    int64_t     term_months = 0;
    double      interest_rate_annual = 0;
    std::string interest_method;
    double      processing_fee = 0, net_proceeds = 0, monthly_payment = 0, total_interest = 0, total_payable = 0;
    double      remaining_balance = 0;
    int64_t     paid_months = 0;
    std::string purpose, status, staff_reviewed_by, created_at;
    std::string principalFmt;
};
LYN_JSON(Loan, id, loan_number, member_id, config_id, config_code, config_name, is_appliance, appliance_name, principal,
         term_months, interest_rate_annual, interest_method, processing_fee, net_proceeds, monthly_payment,
         total_interest, total_payable, remaining_balance, paid_months, purpose, status, staff_reviewed_by, created_at,
         principalFmt);

struct MyLoan : Loan { std::string monthlyFmt, remainingFmt; };
LYN_JSON(MyLoan, id, loan_number, member_id, config_id, config_code, config_name, is_appliance, appliance_name,
         principal, term_months, interest_rate_annual, interest_method, processing_fee, net_proceeds, monthly_payment,
         total_interest, total_payable, remaining_balance, paid_months, purpose, status, staff_reviewed_by, created_at,
         principalFmt, monthlyFmt, remainingFmt);

/* A loan that staff look at, with the name of who asks for it */
struct PendingLoan : Loan { std::string member_name; };
LYN_JSON(PendingLoan, id, loan_number, member_id, config_id, config_code, config_name, is_appliance, appliance_name,
         principal, term_months, interest_rate_annual, interest_method, processing_fee, net_proceeds, monthly_payment,
         total_interest, total_payable, remaining_balance, paid_months, purpose, status, staff_reviewed_by, created_at,
         member_name, principalFmt);

struct CoMakerRequest {
    int64_t     id = 0, loan_id = 0;
    std::string loan_number;
    int64_t     borrower_id = 0;
    std::string borrower_name;
    int64_t     comaker_id = 0;
    std::string comaker_name;
    double      guaranteed_amount = 0;
    std::string status, note, guaranteedFmt;
};
LYN_JSON(CoMakerRequest, id, loan_id, loan_number, borrower_id, borrower_name, comaker_id, comaker_name,
         guaranteed_amount, status, note, guaranteedFmt);

struct CoMaker {
    int64_t     id = 0;
    std::string name, member_code;
    double      share_capital = 0;
};
LYN_JSON(CoMaker, id, name, member_code, share_capital);

struct Loans {
    std::vector<LoanConfig>     configs;
    std::vector<MyLoan>         myLoans;
    std::vector<CoMakerRequest> coMakerRequests;
    std::vector<CoMaker>        eligibleCoMakers;
    std::vector<Product>        appliances;
};
LYN_JSON(Loans, configs, myLoans, coMakerRequests, eligibleCoMakers, appliances);

/* For an appliance the principal is its price without the down payment */
struct LoanForm {
    int64_t     config_id = 1;
    double      principal = 0;
    int64_t     term_months = 12;
    std::string purpose;
    int64_t     comaker1 = 0, comaker2 = 0, appliance_id = 0;
    double      down_payment = 0;
};

struct NewLoan {
    bool        ok = true;
    std::string loanNumber;
};
LYN_JSON(NewLoan, ok, loanNumber);

struct Payment {
    bool   ok = true;
    double remaining = 0;
};
LYN_JSON(Payment, ok, remaining);

/* ---- raffles ---- */

struct Raffle {
    int64_t     id = 0;
    std::string code, title, prize;
    double      ticket_price = 0;
    int64_t     max_tickets = 0;
    std::string draw_date, status, winner_name, winning_ticket, priceFmt;
    int64_t     soldCount = 0, myTickets = 0;
};
LYN_JSON(Raffle, id, code, title, prize, ticket_price, max_tickets, draw_date, status, winner_name, winning_ticket,
         priceFmt, soldCount, myTickets);

struct Ticket { std::string ticket_code, raffle_title, draw_date; };
LYN_JSON(Ticket, ticket_code, raffle_title, draw_date);

struct Raffles {
    std::vector<Raffle> raffles;
    std::vector<Ticket> myTickets;
};
LYN_JSON(Raffles, raffles, myTickets);

struct Winner { std::string winner, ticket; };
LYN_JSON(Winner, winner, ticket);

/* ---- approvals and employees ---- */

struct Applicant {
    int64_t     id = 0;
    std::string member_code, name, email, department;
    double      pledged_share_capital = 0;
    std::string pledgeFmt;
};
LYN_JSON(Applicant, id, member_code, name, email, department, pledged_share_capital, pledgeFmt);

struct Approvals {
    std::vector<Applicant>   pendingMembers;
    std::vector<PendingLoan> pendingLoans;
};
LYN_JSON(Approvals, pendingMembers, pendingLoans);

struct Employee {
    int64_t     id = 0;
    std::string member_code, name, email, department, staff_role;
    double      monthly_salary = 0;
    int         is_director = 0;
    std::string board_role, salaryFmt;
};
LYN_JSON(Employee, id, member_code, name, email, department, staff_role, monthly_salary, is_director, board_role, salaryFmt);

struct LoanProduct : LoanConfig { std::string maxFmt; };
LYN_JSON(LoanProduct, id, code, name, description, interest_rate_annual, interest_method, min_amount, max_amount,
         min_term_months, max_term_months, processing_fee_pct, required_comakers, min_share_capital_ratio,
         board_approval_above, is_appliance, maxFmt);

struct Employees {
    std::vector<Employee>    employees;
    std::vector<LoanProduct> loanConfigs;
};
LYN_JSON(Employees, employees, loanConfigs);

/* ---- the board ---- */

struct Vote { std::string member_name, vote; };
LYN_JSON(Vote, member_name, vote);

struct LoanVote : Vote { std::string note; };
LYN_JSON(LoanVote, member_name, vote, note);

struct BoardLoan : PendingLoan { std::vector<LoanVote> votes; };
LYN_JSON(BoardLoan, id, loan_number, member_id, config_id, config_code, config_name, is_appliance, appliance_name,
         principal, term_months, interest_rate_annual, interest_method, processing_fee, net_proceeds, monthly_payment,
         total_interest, total_payable, remaining_balance, paid_months, purpose, status, staff_reviewed_by, created_at,
         member_name, principalFmt, votes);

struct Resolution {
    int64_t           id = 0;
    std::string       code, title, summary, proposed_by, status, created_at;
    std::vector<Vote> votes;
    int64_t           yesCount = 0, noCount = 0;
};
LYN_JSON(Resolution, id, code, title, summary, proposed_by, status, created_at, votes, yesCount, noCount);

struct Director {
    int64_t     id = 0;
    std::string name, board_role, department;
};
LYN_JSON(Director, id, name, board_role, department);

struct Board {
    std::vector<BoardLoan>  boardLoans;
    std::vector<Resolution> resolutions;
    std::vector<Director>   directors;
};
LYN_JSON(Board, boardLoans, resolutions, directors);

struct NewResolution {
    bool        ok = true;
    std::string code;
};
LYN_JSON(NewResolution, ok, code);

/* ---- petty cash ---- */

struct Voucher {
    int64_t     id = 0;
    std::string voucher_no, kind, category;
    double      amount = 0;
    std::string payee, purpose, recorded_by, created_at, amountFmt;
};
LYN_JSON(Voucher, id, voucher_no, kind, category, amount, payee, purpose, recorded_by, created_at, amountFmt);

struct PettyCash {
    double               balance = 0;
    std::string          balanceFmt, totalInFmt, totalOutFmt;
    std::vector<Voucher> vouchers;
};
LYN_JSON(PettyCash, balance, balanceFmt, totalInFmt, totalOutFmt, vouchers);

/* ================= What the app can do. What a visitor does wrong throws lyn::RpcError.
 * Everything is about the member who is signed in. ================= */

std::optional<Member> current_member();
std::optional<Member> page_member(bool staff_only = false);  // for pages: sends others where they belong
SignedIn              sign_in(const std::string& email, const std::string& password);
Redirect              sign_in_demo(const std::string& email);
Redirect              sign_up(const SignUpForm& form);
void                  sign_out();

Badges    badges();
Dashboard dashboard();
Balances  balances();
Balances  move_savings(const std::string& kind, const std::string& account, double amount, const std::string& note);

Loans   loans();
NewLoan apply_for_loan(const LoanForm& form);
void    answer_comaker(int64_t request_id, const std::string& decision, const std::string& note);
Payment pay_installment(int64_t loan_id);

Store    store();
NewOrder order(int64_t product_id, int64_t qty, const std::string& pay_method);
void     set_order_status(int64_t order_id, const std::string& status);

Raffles raffles();
void    buy_tickets(int64_t raffle_id, int64_t qty);
Winner  draw(int64_t raffle_id);

Approvals approvals();
void      review_member(int64_t member_id, const std::string& decision);
void      review_loan(int64_t loan_id, const std::string& decision);

Employees employees();
void      set_loan_config(int64_t config_id, double rate, double max_amount, int64_t max_term);

Board         board();
void          vote_on_loan(int64_t loan_id, const std::string& vote, const std::string& note);
NewResolution propose(const std::string& title, const std::string& summary);
void          vote_on_resolution(int64_t resolution_id, const std::string& vote);

PettyCash petty_cash();
PettyCash record_voucher(const std::string& kind, const std::string& category, double amount, const std::string& payee,
                         const std::string& purpose);

}  // namespace coop
