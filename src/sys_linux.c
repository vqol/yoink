/* Linux (incl. WSL and Android/Termux): /proc, /sys and package databases. */
#if defined(__linux__)
#include "yoink.h"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

void sys_init(void) {}

static bool prop(const char *name, char *buf, size_t n) {
#ifdef __ANDROID__
    char v[PROP_VALUE_MAX] = "";
    if (__system_property_get(name, v) <= 0) return false;
    snprintf(buf, n, "%s", v);
    return true;
#else
    (void)name, (void)buf, (void)n;
    return false;
#endif
}

const char *sys_logo(void) {
#ifdef __ANDROID__
    return "android";
#else
    return "linux";
#endif
}

bool proc_info(int pid, char *name, size_t n, int *ppid) {
    char path[64], buf[512];
    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    if (read_file(path, buf, sizeof buf) <= 0) return false;
    char *l = strchr(buf, '('), *r = strrchr(buf, ')');
    if (!l || !r) return false;
    snprintf(name, n, "%.*s", (int)(r - l - 1), l + 1);
    *ppid = atoi(r + 4); /* ") S ppid" */
    return true;
}

static bool os_release(const char *key, char *out, size_t n) {
    static char buf[4096];
    static int loaded;
    if (!loaded) loaded = read_file("/etc/os-release", buf, sizeof buf) > 0 || read_file("/usr/lib/os-release", buf, sizeof buf) > 0 ? 1 : -1;
    if (loaded < 0) return false;
    size_t kl = strlen(key);
    for (char *p = buf; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t l = strcspn(v, "\n");
            if (l && (*v == '"' || *v == '\'')) v++, l -= 2;
            snprintf(out, n, "%.*s", (int)l, v);
            return out[0] != 0;
        }
    }
    return false;
}

bool k_hw(char *key, size_t n) {
    char id[64] = "";
    struct utsname u;
    uname(&u);
    read_line("/proc/sys/kernel/random/boot_id", id, sizeof id);
    snprintf(key, n, "%s:%s", id, u.release);
    return true;
}

static const char *const PKG_PATHS[] = {"/var/lib/pacman/local", "/var/lib/dpkg/status", "/lib/apk/db/installed",
                                        "/var/db/xbps", "/var/lib/rpm", "/var/db/pkg", "/var/lib/flatpak/app", "/snap",
                                        "/home/linuxbrew/.linuxbrew/Cellar", "/nix/var/nix/profiles", NULL};
bool k_packages(char *key, size_t n) { return file_mtime_key(key, n, PKG_PATHS); }

bool m_os(Val *v) {
    struct utsname u;
    uname(&u);
    char name[128] = "", ver[32] = "";
    if (prop("ro.build.version.release", ver, sizeof ver)) {
        vset(v, "Android %s " DIM_ON "%s" DIM_OFF, ver, u.machine);
        return true;
    }
    if (!os_release("PRETTY_NAME", name, sizeof name) && !os_release("NAME", name, sizeof name))
        snprintf(name, sizeof name, "Linux");
    vset(v, "%s " DIM_ON "%s" DIM_OFF, name, u.machine);
    return true;
}

static bool junk(const char *s) {
    static const char *j[] = {"To be filled", "To Be Filled", "Default string", "System Product Name", "O.E.M.", "None", "Not Applicable", "0123456789"};
    if (!*s) return true;
    for (size_t i = 0; i < sizeof j / sizeof *j; i++)
        if (strstr(s, j[i])) return true;
    return false;
}

bool m_host(Val *v) {
    char a[128] = "", b[128] = "";
    if (prop("ro.product.model", b, sizeof b)) {
        prop("ro.product.manufacturer", a, sizeof a);
        vset(v, "%s%s%s", a, *a ? " " : "", b);
        return true;
    }
    if (read_line("/proc/device-tree/model", a, sizeof a)) return vset(v, "%s", a), true;
    read_line("/sys/class/dmi/id/product_name", a, sizeof a);
    read_line("/sys/class/dmi/id/product_version", b, sizeof b);
    char vendor[64] = "";
    read_line("/sys/class/dmi/id/sys_vendor", vendor, sizeof vendor);
    if (!strcmp(vendor, "LENOVO") && !junk(b)) return vset(v, "%s", b), true; /* ThinkPads put the name here */
    if (junk(a)) return false;
    vset(v, "%s", a);
    if (!junk(b) && strlen(b) < 24) vcat(v, " " DIM_ON "%s" DIM_OFF, b);
    return true;
}

bool m_kernel(Val *v) {
    struct utsname u;
    if (uname(&u)) return false;
    vset(v, "%s %s", u.sysname, u.release);
    if (strstr(u.release, "microsoft") || strstr(u.release, "WSL")) vcat(v, " " DIM_ON "WSL" DIM_OFF);
    return true;
}

bool m_uptime(Val *v) {
    struct sysinfo si;
    if (sysinfo(&si)) return false;
    fmt_duration(v->s, sizeof v->s, si.uptime);
    return true;
}

static int count_lines_with(const char *path, const char *needle, bool at_line_start) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1024];
    int n = 0;
    size_t nl = strlen(needle);
    while (fgets(line, sizeof line, f))
        if (at_line_start ? !strncmp(line, needle, nl) : strstr(line, needle) != NULL) n++;
    fclose(f);
    return n;
}

bool m_packages(Val *v) {
    v->s[0] = 0;
    const char *sep = "";
    int k;
#define ADD(n, label)                                                     \
    do {                                                                  \
        if ((n) > 0) vcat(v, "%s%d " DIM_ON label DIM_OFF, sep, (n)), sep = ", "; \
    } while (0)
    k = count_dir("/var/lib/pacman/local", true);
    ADD(k, "pacman");
    const char *pre = getenv("PREFIX"); /* Termux */
    char dpkg[512];
    snprintf(dpkg, sizeof dpkg, "%s/var/lib/dpkg/status", pre && strstr(pre, "com.termux") ? pre : "");
    k = count_lines_with(dpkg, "Status: install ok installed", true);
    ADD(k, "dpkg");
    k = count_lines_with("/lib/apk/db/installed", "P:", true);
    ADD(k, "apk");
    DIR *d = opendir("/var/db/xbps");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)))
            if (!strncmp(e->d_name, "pkgdb-", 6)) {
                char p[300];
                snprintf(p, sizeof p, "/var/db/xbps/%s", e->d_name);
                k = count_lines_with(p, "<key>pkgver</key>", false);
                ADD(k, "xbps");
                break;
            }
        closedir(d);
    }
    /* emerge: /var/db/pkg/<category>/<package> */
    if ((d = opendir("/var/db/pkg"))) {
        int n = 0;
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char p[300];
            snprintf(p, sizeof p, "/var/db/pkg/%s", e->d_name);
            int c = count_dir(p, true);
            if (c > 0) n += c;
        }
        closedir(d);
        ADD(n, "emerge");
    }
    k = count_dir("/var/lib/flatpak/app", true);
    char p[512];
    snprintf(p, sizeof p, "%s/.local/share/flatpak/app", home_dir());
    int k2 = count_dir(p, true);
    ADD((k > 0 ? k : 0) + (k2 > 0 ? k2 : 0), "flatpak");
    k = count_dir("/snap", true);
    if (k > 0) k -= (count_dir("/snap/bin", false) >= 0) + 0; /* /snap/bin isn't a package */
    ADD(k, "snap");
    k = count_dir("/home/linuxbrew/.linuxbrew/Cellar", true);
    ADD(k, "brew");
    /* rpm keeps an sqlite db; count via rpm itself (this module is cached) */
    if (!v->s[0] && access("/var/lib/rpm", F_OK) == 0) {
        FILE *f = popen("rpm -qa 2>/dev/null", "r");
        if (f) {
            int n = 0, c;
            while ((c = fgetc(f)) != EOF) n += c == '\n';
            pclose(f);
            ADD(n, "rpm");
        }
    }
#undef ADD
    return v->s[0] != 0;
}

bool m_cpu(Val *v) {
    static char buf[65536];
    if (read_file("/proc/cpuinfo", buf, sizeof buf) <= 0) return false;
    char model[160] = "";
    static const char *keys[] = {"model name", "Hardware", "cpu model", "Processor", "uarch"};
    for (size_t i = 0; i < sizeof keys / sizeof *keys && !model[0]; i++) {
        char *p = strstr(buf, keys[i]);
        if (!p) continue;
        p = strchr(p, ':');
        if (!p) continue;
        p++;
        size_t l = strcspn(p, "\n");
        snprintf(model, sizeof model, "%.*s", (int)l, p);
        trim(model);
    }
    if (!model[0]) {
        struct utsname u;
        uname(&u);
        snprintf(model, sizeof model, "%s", u.machine);
    }
    clean_cpu_name(model);
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    double maxk = 0;
    for (int i = 0; i < 256 && i < n; i++) {
        char path[96], f[32];
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", i);
        if (read_line(path, f, sizeof f) && atof(f) > maxk) maxk = atof(f);
    }
    vset(v, "%s " DIM_ON "(%ld)" DIM_OFF, model, n);
    if (maxk > 0) {
        char fs[32];
        fmt_freq(fs, sizeof fs, maxk * 1000);
        vcat(v, " @ %s", fs);
    }
    return true;
}

/* device name from pci.ids, preferring the [bracketed] marketing name */
static bool pci_name(unsigned ven, unsigned dev, char *out, size_t n) {
    static const char *paths[] = {"/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids", "/usr/share/pci.ids", NULL};
    for (int pi = 0; paths[pi]; pi++) {
        FILE *f = fopen(paths[pi], "r");
        if (!f) continue;
        char line[512], vhex[8], dhex[8];
        snprintf(vhex, sizeof vhex, "%04x", ven);
        snprintf(dhex, sizeof dhex, "\t%04x", dev);
        bool in_vendor = false;
        while (fgets(line, sizeof line, f)) {
            if (line[0] != '\t' && line[0] != '#') in_vendor = !strncmp(line, vhex, 4);
            else if (in_vendor && !strncmp(line, dhex, 5)) {
                char *name = line + 5;
                trim(name);
                char *lb = strchr(name, '['), *rb = lb ? strchr(lb, ']') : NULL;
                if (lb && rb) snprintf(out, n, "%.*s", (int)(rb - lb - 1), lb + 1);
                else snprintf(out, n, "%s", name);
                fclose(f);
                return true;
            }
        }
        fclose(f);
    }
    return false;
}

bool m_gpu(Val *v) {
    DIR *d = opendir("/sys/bus/pci/devices");
    v->s[0] = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char p[300], cls[32], ven[32], dev[32];
            snprintf(p, sizeof p, "/sys/bus/pci/devices/%s/class", e->d_name);
            if (!read_line(p, cls, sizeof cls) || strncmp(cls, "0x03", 4)) continue;
            snprintf(p, sizeof p, "/sys/bus/pci/devices/%s/vendor", e->d_name);
            read_line(p, ven, sizeof ven);
            snprintf(p, sizeof p, "/sys/bus/pci/devices/%s/device", e->d_name);
            read_line(p, dev, sizeof dev);
            unsigned vi = (unsigned)strtoul(ven, NULL, 16), di = (unsigned)strtoul(dev, NULL, 16);
            const char *vn = vi == 0x10de ? "NVIDIA" : vi == 0x1002 ? "AMD" : vi == 0x8086 ? "Intel" : vi == 0x1af4 ? "Virtio" : vi == 0x15ad ? "VMware" : vi == 0x1234 ? "QEMU" : vi == 0x5143 ? "Qualcomm" : "";
            char name[160];
            if (!pci_name(vi, di, name, sizeof name)) snprintf(name, sizeof name, "[%04x:%04x]", vi, di);
            vcat(v, "%s%s%s%s", v->s[0] ? ", " : "", vn, *vn ? " " : "", name);
        }
        closedir(d);
    }
    if (!v->s[0]) { /* SoC GPUs: name the DRM driver */
        char u[512];
        if (read_file("/sys/class/drm/card0/device/uevent", u, sizeof u) > 0) {
            char *dr = strstr(u, "DRIVER=");
            if (dr) vset(v, "%.*s", (int)strcspn(dr + 7, "\n"), dr + 7);
        }
    }
    return v->s[0] != 0;
}

bool m_display(Val *v) {
    DIR *d = opendir("/sys/class/drm");
    if (!d) return false;
    v->s[0] = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "card", 4) || !strchr(e->d_name, '-')) continue;
        char p[300], st[32], mode[64];
        snprintf(p, sizeof p, "/sys/class/drm/%s/status", e->d_name);
        if (!read_line(p, st, sizeof st) || strcmp(st, "connected")) continue;
        snprintf(p, sizeof p, "/sys/class/drm/%s/modes", e->d_name);
        if (read_line(p, mode, sizeof mode)) {
            char *x = strchr(mode, 'x');
            if (x) *x = 0;
            vcat(v, "%s%s×%s", v->s[0] ? ", " : "", mode, x ? x + 1 : "");
        }
    }
    closedir(d);
    return v->s[0] != 0;
}

static long long meminfo(const char *buf, const char *key) {
    const char *p = strstr(buf, key);
    return p ? atoll(p + strlen(key)) * 1024 : -1;
}

bool m_memory(Val *v) {
    char buf[4096];
    if (read_file("/proc/meminfo", buf, sizeof buf) <= 0) return false;
    long long total = meminfo(buf, "MemTotal:"), avail = meminfo(buf, "MemAvailable:");
    if (total <= 0) return false;
    if (avail < 0) avail = meminfo(buf, "MemFree:") + meminfo(buf, "Cached:");
    double used = (double)(total - avail);
    fmt_pair(v->s, sizeof v->s, used, (double)total);
    v->pct = (int)(used * 100 / (double)total + 0.5);
    return true;
}

bool m_swap(Val *v) {
    char buf[4096];
    if (read_file("/proc/meminfo", buf, sizeof buf) <= 0) return false;
    long long total = meminfo(buf, "SwapTotal:"), fr = meminfo(buf, "SwapFree:");
    if (total <= 0) return false;
    double used = (double)(total - fr);
    fmt_pair(v->s, sizeof v->s, used, (double)total);
    v->pct = (int)(used * 100 / (double)total + 0.5);
    return true;
}

bool m_battery(Val *v) {
    DIR *d = opendir("/sys/class/power_supply");
    if (!d) return false;
    struct dirent *e;
    bool found = false;
    while ((e = readdir(d)) && !found) {
        if (e->d_name[0] == '.') continue;
        char p[300], t[32], cap[16], st[32] = "";
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e->d_name);
        if (!read_line(p, t, sizeof t) || strcmp(t, "Battery")) continue;
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/scope", e->d_name);
        if (read_line(p, t, sizeof t) && !strcmp(t, "Device")) continue; /* mice, controllers */
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/capacity", e->d_name);
        if (!read_line(p, cap, sizeof cap)) continue;
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/status", e->d_name);
        read_line(p, st, sizeof st);
        for (char *c = st; *c; c++) *c = (char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
        v->pct = atoi(cap);
        vset(v, "%s", st);
        found = true;
    }
    closedir(d);
    return found;
}
#endif
