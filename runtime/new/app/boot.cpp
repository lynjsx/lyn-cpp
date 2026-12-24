#include <lyn/lyn.hpp>

// Runs once when the app starts, after the database is open ("bootstrap" in lyn.json names this file). For example:
//     lyn::Db::exec("INSERT INTO ...");
// More .cpp and .hpp files can stand in this folder: every .lyncpp file may include them.
void lyn_app_bootstrap(lyn::App& app) {
    (void)app;
}
