#ifndef LYN_LANG_H
#define LYN_LANG_H

/* What differs between the languages that share this core: the two ends of their file names (both mean the same; new files
 * get the first unless lyn.json says "extension"), the command, the version. */
#define LYN_EXT_NAME       "lyncpp"             /* as "extension" in lyn.json has them: without the dot */
#define LYN_EXT_SHORT_NAME "lcpp"
#define LYN_EXT            "." LYN_EXT_NAME
#define LYN_EXT_SHORT      "." LYN_EXT_SHORT_NAME
#define LYN_SRC_EXT    ".cpp"
#define LYN_TOOL       "lyncpp"
#define LYN_BOOTSTRAP  1       /* lyn.json has "bootstrap" */
/* What the compiler writes in the cache folder (lyn_clear.c says how to read it). A new name there belongs in this list:
 * `clear` deletes nothing else in a folder that the app shares with others. */
#define LYN_CACHE_NAMES "bin/app_#.*", "bin/obj_#.o", "bin/pre_#.hpp", "bin/pre_#.hpp.gch", "bin/new_%.gch", "bin/new_%_%.o", "bin/new_%_#.*", \
    "bin/new_%-*.tmp", "bin/new_%_%-*.tmp", "gen/mod_%.cpp\n/* Made by lyncpp", "gen/lyn_manifest.cpp\n/* Made by lyncpp", "sdk/#/"
#define LYN_FILES_UPPER true               /* do the files of pages begin with a capital? */
#define LYN_LANG       "cpp20"
#define LYN_VERSION    "lyncpp 0.4.0"

#endif
