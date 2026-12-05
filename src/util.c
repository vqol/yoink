#include "yoink.h"

#include <ctype.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <dirent.h>
#include <pwd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

void vset(Val *v, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v->s, sizeof v->s, fmt, ap);
    va_end(ap);
}

void vcat(Val *v, const char *fmt, ...) {
    size_t l = strlen(v->s);
    if (l >= sizeof v->s - 1) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v->s + l, sizeof v->s - l, fmt, ap);
    va_end(ap);
}

long read_file(const char *path, char *buf, size_t n) {
#ifdef _WIN32
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t r = fread(buf, 1, n - 1, f);
    fclose(f);
#else
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t r = 0;
    while (r < n - 1) {
        ssize_t k = read(fd, buf + r, n - 1 - r);
        if (k <= 0) break;
        r += (size_t)k;
    }
    close(fd);
#endif
    buf[r] = 0;
    return (long)r;
}

bool read_line(const char *path, char *buf, size_t n) {
    if (read_file(path, buf, n) <= 0) return false;
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    trim(buf);
    return buf[0] != 0;
}

void trim(char *s) {
    size_t l = strlen(s), i = 0;
    while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
    while (isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, l - i + 1);
}

void squeeze_spaces(char *s) {
    char *w = s;
    bool sp = false;
    for (char *r = s; *r; r++) {
        if (isspace((unsigned char)*r)) {
            sp = true;
            continue;
        }
        if (sp && w != s) *w++ = ' ';
        sp = false;
        *w++ = *r;
    }
    *w = 0;
}

void strip_all(char *s, const char *needle) {
    size_t nl = strlen(needle);
    char *p;
    while ((p = strstr(s, needle))) memmove(p, p + nl, strlen(p + nl) + 1);
}

void fmt_bytes(char *out, size_t n, double b) {
    static const char *u[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB"};
    int i = 0;
    while (b >= 1024 && i < 5) b /= 1024, i++;
    snprintf(out, n, i ? "%.1f %s" : "%.0f %s", b, u[i]);
}

void fmt_pair(char *out, size_t n, double used, double total) {
    static const char *u[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB"};
    int i = 0;
    double t = total;
    while (t >= 1024 && i < 5) t /= 1024, i++;
    double d = 1;
    for (int k = 0; k < i; k++) d *= 1024;
    if (t >= 100)
        snprintf(out, n, "%.0f/%.0f %s", used / d, total / d, u[i]);
    else
        snprintf(out, n, "%.1f/%.1f %s", used / d, total / d, u[i]);
}

void fmt_duration(char *out, size_t n, long s) {
    long d = s / 86400, h = s / 3600 % 24, m = s / 60 % 60;
    if (d)
        snprintf(out, n, "%ldd %ldh %ldm", d, h, m);
    else if (h)
        snprintf(out, n, "%ldh %ldm", h, m);
    else
        snprintf(out, n, "%ldm", m);
}

void fmt_freq(char *out, size_t n, double hz) {
    if (hz >= 1e9)
        snprintf(out, n, "%.2f GHz", hz / 1e9);
    else
        snprintf(out, n, "%.0f MHz", hz / 1e6);
}

/* "Intel(R) Core(TM) i7-9700K CPU @ 3.60GHz" → "Intel Core i7-9700K" */
void clean_cpu_name(char *s) {
    char *at = strstr(s, " @ ");
    if (at) *at = 0;
    static const char *junk[] = {"(R)", "(r)", "(TM)", "(tm)", " CPU", " Processor", " with Radeon Graphics",
                                 " with Radeon Vega Mobile Gfx", " Technologies, Inc", ","};
    for (size_t i = 0; i < sizeof junk / sizeof *junk; i++) strip_all(s, junk[i]);
    /* "6-Core", "Eight-Core" etc. */
    char *c;
    while ((c = strstr(s, "-Core"))) {
        char *b = c;
        while (b > s && b[-1] != ' ') b--;
        memmove(b, c + 5, strlen(c + 5) + 1);
    }
    squeeze_spaces(s);
    trim(s);
}

#ifdef _WIN32
int count_dir(const char *path, bool dirs_only) {
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\*", path);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileExA(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int n = 0;
    do {
        if (fd.cFileName[0] == '.') continue;
        if (dirs_only && !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

const char *home_dir(void) {
    const char *h = getenv("USERPROFILE");
    return h ? h : "C:\\";
}

double now_sec(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

bool file_mtime_key(char *key, size_t n, const char *const *paths) {
    size_t l = 0;
    key[0] = 0;
    for (; *paths; paths++) {
        struct _stat64 st;
        long long t = _stat64(*paths, &st) == 0 ? (long long)st.st_mtime : 0;
        l += (size_t)snprintf(key + l, l < n ? n - l : 0, "%lld.", t);
    }
    return true;
}

int shell_version(const char *shell_path, char *out, size_t n) {
    (void)shell_path, (void)out, (void)n;
    return 0;
}
#else
int count_dir(const char *path, bool dirs_only) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
#ifdef DT_DIR
        if (dirs_only && e->d_type != DT_DIR && e->d_type != DT_UNKNOWN && e->d_type != DT_LNK) continue;
#endif
        n++;
    }
    closedir(d);
    return n;
}

const char *home_dir(void) {
    const char *h = getenv("HOME");
    if (h && *h) return h;
    struct passwd *pw = getpwuid(getuid());
    return pw ? pw->pw_dir : "/";
}

double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

bool file_mtime_key(char *key, size_t n, const char *const *paths) {
    size_t l = 0;
    key[0] = 0;
    for (; *paths; paths++) {
        struct stat st;
        long long t = stat(*paths, &st) == 0 ? (long long)st.st_mtime : 0;
        if (l < n) l += (size_t)snprintf(key + l, n - l, "%lld.", t);
    }
    return true;
}

/* Runs `<shell> --version` once (callers cache the result) and pulls out
 * the first dotted version number. Only for shells known to support it. */
int shell_version(const char *shell_path, char *out, size_t n) {
    const char *base = strrchr(shell_path, '/');
    base = base ? base + 1 : shell_path;
    static const char *ok[] = {"zsh", "bash", "fish", "nu", "elvish", "xonsh", "tcsh", "ksh", "mksh", "oksh"};
    bool known = false;
    for (size_t i = 0; i < sizeof ok / sizeof *ok; i++)
        if (!strcmp(base, ok[i])) known = true;
    if (!known) return 0;

    int fds[2];
    if (pipe(fds)) return 0;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    char *argv[] = {(char *)shell_path, (char *)"--version", NULL};
    pid_t pid;
    int rc = posix_spawn(&pid, shell_path, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    char buf[512];
    size_t r = 0;
    if (rc == 0) {
        ssize_t k;
        while (r < sizeof buf - 1 && (k = read(fds[0], buf + r, sizeof buf - 1 - r)) > 0) r += (size_t)k;
        waitpid(pid, NULL, 0);
    }
    close(fds[0]);
    buf[r] = 0;
    for (char *p = buf; *p; p++) {
        if (isdigit((unsigned char)*p) && p[1] == '.' && isdigit((unsigned char)p[2])) {
            size_t i = 0;
            while (i < n - 1 && (isdigit((unsigned char)p[i]) || p[i] == '.')) i++;
            memcpy(out, p, i);
            out[i] = 0;
            return 1;
        }
    }
    return 0;
}
#endif
