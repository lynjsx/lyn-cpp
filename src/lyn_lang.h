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
#define LYN_FILES_UPPER true               /* do the files of pages begin with a capital? */
#define LYN_LANG       "cpp20"
#define LYN_VERSION    "lyncpp 0.4.0"

#endif
