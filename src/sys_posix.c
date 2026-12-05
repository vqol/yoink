/* Fallback for other Unixes (FreeBSD, OpenBSD, NetBSD, DragonFly, illumos,
 * Haiku, ...): uname + sysconf/sysctl where they agree. Modules with no
 * portable source just hide themselves. */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__linux__)
#include "yoink.h"

#include <sys/types.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#if defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
#include <sys/sysctl.h>
#include <sys/time.h>
#define HAVE_SYSCTL 1
#endif

void sys_init(void) {}
const char *sys_logo(void) {
#ifdef HAVE_SYSCTL
    return "bsd";
#else
    return "generic";
#endif
}
bool proc_info(int pid, char *name, size_t n, int *ppid) { return (void)pid, (void)name, (void)n, (void)ppid, false; }

static bool boottime(time_t *t) {
#ifdef HAVE_SYSCTL
    struct timeval bt;
    size_t len = sizeof bt;
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (sysctl(mib, 2, &bt, &len, NULL, 0) == 0) return *t = bt.tv_sec, true;
#endif
    (void)t;
    return false;
}

bool k_hw(char *key, size_t n) {
    struct utsname u;
    uname(&u);
    time_t bt = 0;
    boottime(&bt);
    snprintf(key, n, "%lld:%s", (long long)bt, u.version);
    return true;
}

bool k_packages(char *key, size_t n) {
    static const char *const paths[] = {"/var/db/pkg", "/usr/pkg/pkgdb", "/usr/local/var/db/pkg", NULL};
    return file_mtime_key(key, n, paths);
}

bool m_os(Val *v) {
    struct utsname u;
    if (uname(&u)) return false;
    vset(v, "%s %s " DIM_ON "%s" DIM_OFF, u.sysname, u.release, u.machine);
    return true;
}

bool m_host(Val *v) {
#ifdef HAVE_SYSCTL
    char buf[128];
    size_t len = sizeof buf;
    if (sysctlbyname("hw.product", buf, &len, NULL, 0) == 0 && len > 1) return vset(v, "%s", buf), true;
#endif
    (void)v;
    return false;
}

bool m_kernel(Val *v) {
    struct utsname u;
    if (uname(&u)) return false;
    vset(v, "%s %s", u.sysname, u.release);
    return true;
}

bool m_uptime(Val *v) {
    time_t bt;
    if (!boottime(&bt)) return false;
    fmt_duration(v->s, sizeof v->s, (long)(time(NULL) - bt));
    return true;
}

bool m_packages(Val *v) {
    int k = count_dir("/var/db/pkg", true); /* OpenBSD */
    if (k <= 0) k = count_dir("/usr/pkg/pkgdb", true); /* NetBSD pkgsrc */
    if (k <= 0) return false;
    vset(v, "%d " DIM_ON "pkg" DIM_OFF, k);
    return true;
}

bool m_cpu(Val *v) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
#ifdef HAVE_SYSCTL
    char buf[160];
    size_t len = sizeof buf;
    if (sysctlbyname("hw.model", buf, &len, NULL, 0) == 0 && len > 1) {
        clean_cpu_name(buf);
        vset(v, "%s " DIM_ON "(%ld)" DIM_OFF, buf, n);
        return true;
    }
#endif
    if (n <= 0) return false;
    vset(v, "%ld cores", n);
    return true;
}

bool m_gpu(Val *v) { return (void)v, false; }
bool m_display(Val *v) { return (void)v, false; }

bool m_memory(Val *v) {
    long pages = sysconf(_SC_PHYS_PAGES), psz = sysconf(_SC_PAGESIZE);
#ifdef _SC_AVPHYS_PAGES
    long avail = sysconf(_SC_AVPHYS_PAGES);
#else
    long avail = -1;
#endif
    if (pages <= 0 || psz <= 0 || avail < 0) return false;
    double total = (double)pages * psz, used = total - (double)avail * psz;
    fmt_pair(v->s, sizeof v->s, used, total);
    v->pct = (int)(used * 100 / total + 0.5);
    return true;
}

bool m_swap(Val *v) { return (void)v, false; }
bool m_battery(Val *v) { return (void)v, false; }
#endif
