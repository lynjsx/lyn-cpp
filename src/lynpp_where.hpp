#pragma once
/* Where an exception was thrown (lynpp_where.cpp) */
#include <exception>
#include <string>
namespace lyn::rt {
/* The first file of the app under `root` on the way to the throw, without root in front. False: not known. */
bool where_thrown(const std::exception_ptr &e, const char *root, std::string *file, int *line);
}
