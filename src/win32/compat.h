/* What MinGW lacks of the POSIX functions that the sources use. CMake includes
 * this file before each source file. Paths are UTF-8 here, as in the API of the
 * library: the functions of the C runtime take them in the ANSI code page. */
#ifndef LL_WIN32_COMPAT_H
#define LL_WIN32_COMPAT_H

#include <direct.h>
#include <io.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

char *ll_win32_strndup(const char *s, size_t n);
void *ll_win32_memmem(const void *hay, size_t hay_len, const void *needle, size_t needle_len);
struct tm *ll_win32_localtime(const time_t *t, struct tm *out);
FILE *ll_win32_fopen(const char *path, const char *mode);
int ll_win32_stat(const char *path, struct stat *out);
int ll_win32_access(const char *path, int mode);
int ll_win32_unlink(const char *path);
int ll_win32_mkdir(const char *path);

#define strndup ll_win32_strndup
#define memmem ll_win32_memmem
#undef localtime_r
#define localtime_r ll_win32_localtime
#undef fopen
#define fopen ll_win32_fopen
#define stat(path, out) ll_win32_stat((path), (out))
#define access(path, mode) ll_win32_access((path), (mode))
#define unlink(path) ll_win32_unlink(path)
#define mkdir(path, mode) ll_win32_mkdir(path)

/* Creates an empty file in the temporary directory; see ll_temp_file(). */
int ll_win32_temp_file(const char *prefix, char *path, size_t size);

/* The Hunspell library: that of LIBLANGUAGE_HUNSPELL_LIBRARY, or the one next
 * to this library. PATH and the current directory are not searched. */
void *ll_win32_load_hunspell(void);
void *ll_win32_symbol(void *lib, const char *name);
/* The path in the form that Hunspell takes as UTF-8 (\\?\C:\...); malloc'd. */
char *ll_win32_long_path(const char *path);

/* For the programs: arguments and console in UTF-8, and no conversion of line
 * ends in the standard streams. */
void ll_win32_init_program(int *argc, char ***argv);

#endif
