#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include "threads.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>

/* The functions of the C runtime are needed here. */
#undef stat
#undef access
#undef unlink
#undef mkdir

static wchar_t *to_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? (wchar_t *)malloc((size_t)n * sizeof(*w)) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n);
    else errno = n > 0 ? ENOMEM : EINVAL;
    return w;
}

static char *to_utf8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = n > 0 ? (char *)malloc((size_t)n) : NULL;
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

char *ll_win32_strndup(const char *s, size_t n) {
    size_t len = strnlen(s, n);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

void *ll_win32_memmem(const void *hay, size_t hay_len, const void *needle, size_t needle_len) {
    const char *p = (const char *)hay;
    if (needle_len == 0) return (void *)p;
    while (hay_len >= needle_len) {
        const char *q = (const char *)memchr(p, *(const char *)needle, hay_len - needle_len + 1);
        if (!q) return NULL;
        if (memcmp(q, needle, needle_len) == 0) return (void *)q;
        hay_len -= (size_t)(q + 1 - p);
        p = q + 1;
    }
    return NULL;
}

struct tm *ll_win32_localtime(const time_t *t, struct tm *out) {
    return localtime_s(out, t) == 0 ? out : NULL;
}

FILE *ll_win32_fopen(const char *path, const char *mode) {
    wchar_t *wpath = to_wide(path), *wmode = to_wide(mode);
    FILE *f = wpath && wmode ? _wfopen(wpath, wmode) : NULL;
    free(wpath);
    free(wmode);
    return f;
}

int ll_win32_stat(const char *path, struct stat *out) {
    wchar_t *w = to_wide(path);
    struct _stat64 st;
    int rc = w ? _wstat64(w, &st) : -1;
    free(w);
    if (rc != 0) return -1;
    memset(out, 0, sizeof(*out));
    out->st_mode = st.st_mode;
    out->st_size = st.st_size;
    out->st_mtime = st.st_mtime;
    return 0;
}

int ll_win32_access(const char *path, int mode) {
    wchar_t *w = to_wide(path);
    int rc = w ? _waccess(w, mode) : -1;
    free(w);
    return rc;
}

int ll_win32_unlink(const char *path) {
    wchar_t *w = to_wide(path);
    int rc = w ? _wunlink(w) : -1;
    free(w);
    return rc;
}

int ll_win32_mkdir(const char *path) {
    wchar_t *w = to_wide(path);
    int rc = w ? _wmkdir(w) : -1;
    free(w);
    return rc;
}

int ll_win32_temp_file(const char *prefix, char *path, size_t size) {
    wchar_t dir[MAX_PATH + 1], file[MAX_PATH + 64];
    wchar_t *wprefix = to_wide(prefix);
    DWORD n = GetTempPathW(MAX_PATH + 1, dir); /* ends with a backslash */
    int fd = -1;
    if (wprefix && n > 0 && n <= MAX_PATH) {
        static volatile LONG counter;
        for (int tries = 0; tries < 100 && fd < 0; tries++) {
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            if (_snwprintf(file, MAX_PATH + 64, L"%ls%.20ls-%lx-%lx-%llx", dir, wprefix,
                           GetCurrentProcessId(), (unsigned long)InterlockedIncrement(&counter),
                           (unsigned long long)now.QuadPart) < 0)
                break;
            fd = _wopen(file, _O_RDWR | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                        _S_IREAD | _S_IWRITE);
            if (fd < 0 && errno != EEXIST) break;
        }
    }
    free(wprefix);
    if (fd < 0) return -1;
    if (WideCharToMultiByte(CP_UTF8, 0, file, -1, path, (int)size, NULL, NULL) == 0) {
        _close(fd);
        _wunlink(file);
        return -1;
    }
    return fd;
}

/* ------------------------------------------------------------- threads.h */

static BOOL CALLBACK once_callback(PINIT_ONCE once, PVOID func, PVOID *context) {
    (void)once;
    (void)context;
    ((void (*)(void))func)();
    return TRUE;
}

void ll_win32_call_once(once_flag *flag, void (*func)(void)) {
    _Static_assert(sizeof(once_flag) == sizeof(INIT_ONCE), "once_flag is an INIT_ONCE");
    InitOnceExecuteOnce((PINIT_ONCE)flag, once_callback, (PVOID)func, NULL);
}

int ll_win32_tss_create(tss_t *key, tss_dtor_t destructor) {
    /* The destructor runs when a thread ends: the library must still be there. */
    HMODULE self;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       (LPCWSTR)(void *)ll_win32_tss_create, &self);
    *key = FlsAlloc((PFLS_CALLBACK_FUNCTION)destructor);
    return *key == FLS_OUT_OF_INDEXES ? thrd_error : thrd_success;
}

int ll_win32_tss_set(tss_t key, void *value) {
    return FlsSetValue(key, value) ? thrd_success : thrd_error;
}

/* -------------------------------------------------------------- Hunspell */

static void *load_library(const wchar_t *path) {
    return (void *)LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                                  LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
}

void *ll_win32_load_hunspell(void) {
    static const wchar_t *const names[] = {L"libhunspell-1.7-0.dll", L"libhunspell.dll",
                                           L"hunspell-1.7-0.dll"};
    wchar_t path[1024];
    DWORD n = GetEnvironmentVariableW(L"LIBLANGUAGE_HUNSPELL_LIBRARY", path, 1024);
    if (n > 0 && n < 1024) {
        void *lib = load_library(path);
        if (lib) return lib;
    }
    HMODULE self;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(void *)ll_win32_load_hunspell, &self))
        return NULL;
    n = GetModuleFileNameW(self, path, 1024);
    if (n == 0 || n >= 1024 - 32) return NULL;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash) return NULL;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        wcscpy(slash + 1, names[i]);
        void *lib = load_library(path);
        if (lib) return lib;
    }
    return NULL;
}

void *ll_win32_symbol(void *lib, const char *name) {
    return (void *)GetProcAddress((HMODULE)lib, name);
}

char *ll_win32_long_path(const char *path) {
    wchar_t *w = to_wide(path), *full = w ? _wfullpath(NULL, w, 0) : NULL;
    char *p = full ? to_utf8(full) : NULL;
    free(w);
    free(full);
    if (!p || p[0] == '\\') return p; /* has the prefix, or is a network path */
    char *out = (char *)malloc(strlen(p) + 5);
    if (out) {
        memcpy(out, "\\\\?\\", 4);
        strcpy(out + 4, p);
    }
    free(p);
    return out;
}

/* -------------------------------------------------------------- programs */

void ll_win32_init_program(int *argc, char ***argv) {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    int n = 0;
    LPWSTR *wide = CommandLineToArgvW(GetCommandLineW(), &n);
    char **out = wide ? (char **)calloc((size_t)n + 1, sizeof(*out)) : NULL;
    int ok = out != NULL;
    for (int i = 0; ok && i < n; i++) ok = (out[i] = to_utf8(wide[i])) != NULL;
    LocalFree(wide);
    if (!ok) return;
    *argc = n; /* kept until the program ends */
    *argv = out;
}
