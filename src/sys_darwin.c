/* macOS: sysctl, Mach and IOKit. CoreGraphics is dlopen'd only for the
 * display module, so a normal run links nothing heavier than IOKit. */
#ifdef __APPLE__
#include "yoink.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

void sys_init(void) {}
const char *sys_logo(void) { return "macos"; }

static bool sysctl_str(const char *name, char *buf, size_t n) {
    size_t len = n;
    if (sysctlbyname(name, buf, &len, NULL, 0) != 0 || !len) return false;
    buf[len < n ? len : n - 1] = 0;
    return buf[0] != 0;
}
static long long sysctl_int(const char *name) {
    long long v = 0;
    size_t len = sizeof v;
    if (sysctlbyname(name, &v, &len, NULL, 0) != 0) return -1;
    if (len == 4) return (long long)*(int32_t *)&v;
    return v;
}

bool proc_info(int pid, char *name, size_t n, int *ppid) {
    struct kinfo_proc kp;
    size_t len = sizeof kp;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
    if (sysctl(mib, 4, &kp, &len, NULL, 0) != 0 || !len) return false;
    snprintf(name, n, "%s", kp.kp_proc.p_comm);
    *ppid = kp.kp_eproc.e_ppid;
    return true;
}

/* ---- IOKit helpers ---- */
static CFTypeRef io_prop(io_registry_entry_t e, const char *key) {
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFTypeRef v = IORegistryEntryCreateCFProperty(e, k, kCFAllocatorDefault, 0);
    CFRelease(k);
    return v;
}
static bool io_str(io_registry_entry_t e, const char *key, char *buf, size_t n) {
    CFTypeRef v = io_prop(e, key);
    if (!v) return false;
    bool ok = false;
    if (CFGetTypeID(v) == CFStringGetTypeID()) {
        ok = CFStringGetCString(v, buf, (CFIndex)n, kCFStringEncodingUTF8);
    } else if (CFGetTypeID(v) == CFDataGetTypeID()) {
        CFIndex l = CFDataGetLength(v);
        if (l > (CFIndex)n - 1) l = (CFIndex)n - 1;
        memcpy(buf, CFDataGetBytePtr(v), (size_t)l);
        buf[l] = 0;
        ok = buf[0] != 0;
    }
    CFRelease(v);
    return ok;
}
static long long io_int(io_registry_entry_t e, const char *key, long long def) {
    CFTypeRef v = io_prop(e, key);
    if (!v) return def;
    long long r = def;
    if (CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(v, kCFNumberLongLongType, &r);
    else if (CFGetTypeID(v) == CFBooleanGetTypeID()) r = CFBooleanGetValue(v);
    CFRelease(v);
    return r;
}

/* max frequency in a pmgr voltage-state table (pairs of u32 freq, voltage).
 * Older chips store Hz; M4+ store kHz because Hz no longer fits in 32 bits. */
static double pmgr_max_hz(const char *table) {
    io_service_t pm = IOServiceGetMatchingService(0, IOServiceNameMatching("pmgr"));
    if (!pm) return 0;
    CFTypeRef v = io_prop(pm, table);
    IOObjectRelease(pm);
    if (!v) return 0;
    double best = 0;
    if (CFGetTypeID(v) == CFDataGetTypeID()) {
        const uint8_t *p = CFDataGetBytePtr(v);
        CFIndex l = CFDataGetLength(v);
        for (CFIndex i = 0; i + 8 <= l; i += 8) {
            uint32_t f = (uint32_t)p[i] | (uint32_t)p[i + 1] << 8 | (uint32_t)p[i + 2] << 16 | (uint32_t)p[i + 3] << 24;
            if (f > best) best = f;
        }
    }
    CFRelease(v);
    if (best > 0 && best < 1e8) best *= 1000; /* kHz */
    return best;
}

/* ---- cache key for hardware facts ---- */
bool k_hw(char *key, size_t n) {
    struct timeval bt;
    size_t len = sizeof bt;
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (sysctl(mib, 2, &bt, &len, NULL, 0) != 0) return false;
    char build[32] = "";
    sysctl_str("kern.osversion", build, sizeof build);
    snprintf(key, n, "%ld:%s", (long)bt.tv_sec, build);
    return true;
}

bool k_packages(char *key, size_t n) {
    static const char *const paths[] = {"/opt/homebrew/Cellar", "/opt/homebrew/Caskroom", "/usr/local/Cellar",
                                        "/usr/local/Caskroom", "/opt/local/var/macports/software", NULL};
    return file_mtime_key(key, n, paths);
}

/* ---- modules ---- */
bool m_os(Val *v) {
    char ver[32] = "";
    if (!sysctl_str("kern.osproductversion", ver, sizeof ver)) return false;
    int major = atoi(ver), minor = 0;
    const char *dot = strchr(ver, '.');
    if (dot) minor = atoi(dot + 1);
    const char *name = "";
    switch (major) {
    case 26: name = "Tahoe"; break;
    case 15: name = "Sequoia"; break;
    case 14: name = "Sonoma"; break;
    case 13: name = "Ventura"; break;
    case 12: name = "Monterey"; break;
    case 11: name = "Big Sur"; break;
    case 10: {
        static const char *old[] = {"Cheetah", "Puma", "Jaguar", "Panther", "Tiger", "Leopard", "Snow Leopard", "Lion",
                                    "Mountain Lion", "Mavericks", "Yosemite", "El Capitan", "Sierra", "High Sierra",
                                    "Mojave", "Catalina"};
        if (minor >= 0 && minor < 16) name = old[minor];
        break;
    }
    }
    struct utsname u;
    uname(&u);
    vset(v, "macOS %s%s%s " DIM_ON "%s" DIM_OFF, name, *name ? " " : "", ver, u.machine);
    return true;
}

bool m_host(Val *v) {
    io_registry_entry_t e = IORegistryEntryFromPath(0, "IODeviceTree:/product");
    char name[128] = "";
    if (e) {
        io_str(e, "product-name", name, sizeof name);
        IOObjectRelease(e);
    }
    if (!name[0] && !sysctl_str("hw.model", name, sizeof name)) return false;
    vset(v, "%s", name);
    return true;
}

bool m_kernel(Val *v) {
    struct utsname u;
    if (uname(&u)) return false;
    vset(v, "%s %s", u.sysname, u.release);
    return true;
}

bool m_uptime(Val *v) {
    struct timeval bt;
    size_t len = sizeof bt;
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (sysctl(mib, 2, &bt, &len, NULL, 0) != 0) return false;
    fmt_duration(v->s, sizeof v->s, (long)(time(NULL) - bt.tv_sec));
    return true;
}

bool m_packages(Val *v) {
    int brew = 0, cask = 0, port = 0, k;
    if ((k = count_dir("/opt/homebrew/Cellar", true)) > 0) brew += k;
    if ((k = count_dir("/usr/local/Cellar", true)) > 0) brew += k;
    if ((k = count_dir("/opt/homebrew/Caskroom", true)) > 0) cask += k;
    if ((k = count_dir("/usr/local/Caskroom", true)) > 0) cask += k;
    if ((k = count_dir("/opt/local/var/macports/software", true)) > 0) port += k;
    v->s[0] = 0;
    const char *sep = "";
    if (brew) vcat(v, "%s%d " DIM_ON "brew" DIM_OFF, sep, brew), sep = ", ";
    if (cask) vcat(v, "%s%d " DIM_ON "cask" DIM_OFF, sep, cask), sep = ", ";
    if (port) vcat(v, "%s%d " DIM_ON "port" DIM_OFF, sep, port), sep = ", ";
    return v->s[0] != 0;
}

bool m_cpu(Val *v) {
    char brand[128] = "";
    if (!sysctl_str("machdep.cpu.brand_string", brand, sizeof brand)) return false;
    clean_cpu_name(brand);
    long long p = sysctl_int("hw.perflevel0.physicalcpu"), e = sysctl_int("hw.perflevel1.physicalcpu");
    long long n = sysctl_int("hw.ncpu");
    char cores[32];
    if (p > 0 && e > 0)
        snprintf(cores, sizeof cores, "%lldP+%lldE", p, e);
    else
        snprintf(cores, sizeof cores, "%lld", n);
    double hz = pmgr_max_hz("voltage-states5-sram");
    if (hz <= 0) {
        long long f = sysctl_int("hw.cpufrequency_max");
        if (f > 0) hz = (double)f;
    }
    vset(v, "%s " DIM_ON "(%s)" DIM_OFF, brand, cores);
    if (hz > 0) {
        char fs[32];
        fmt_freq(fs, sizeof fs, hz);
        vcat(v, " @ %s", fs);
    }
    return true;
}

bool m_gpu(Val *v) {
    /* Apple Silicon */
    io_service_t agx = IOServiceGetMatchingService(0, IOServiceMatching("AGXAccelerator"));
    if (agx) {
        char model[128] = "";
        io_str(agx, "model", model, sizeof model);
        long long cores = io_int(agx, "gpu-core-count", 0);
        IOObjectRelease(agx);
        if (model[0]) {
            vset(v, "%s", model);
            if (cores > 0) vcat(v, " " DIM_ON "(%lld cores)" DIM_OFF, cores);
            double hz = pmgr_max_hz("voltage-states9-sram");
            if (hz > 0) {
                char fs[32];
                fmt_freq(fs, sizeof fs, hz);
                vcat(v, " @ %s", fs);
            }
            return true;
        }
    }
    /* Intel Macs: PCI display-class devices */
    io_iterator_t it;
    if (IOServiceGetMatchingServices(0, IOServiceMatching("IOPCIDevice"), &it) != KERN_SUCCESS) return false;
    io_service_t d;
    v->s[0] = 0;
    while ((d = IOIteratorNext(it))) {
        CFTypeRef cc = io_prop(d, "class-code");
        bool display = false;
        if (cc && CFGetTypeID(cc) == CFDataGetTypeID() && CFDataGetLength(cc) >= 4)
            display = CFDataGetBytePtr(cc)[2] == 0x03;
        if (cc) CFRelease(cc);
        char model[128];
        if (display && io_str(d, "model", model, sizeof model)) vcat(v, "%s%s", v->s[0] ? ", " : "", model);
        IOObjectRelease(d);
    }
    IOObjectRelease(it);
    return v->s[0] != 0;
}

bool m_display(Val *v) {
    static void *cg;
    if (!cg) cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_LAZY | RTLD_LOCAL);
    if (!cg) return false;
    typedef uint32_t DID;
    int (*GetActive)(uint32_t, DID *, uint32_t *) = (int (*)(uint32_t, DID *, uint32_t *))dlsym(cg, "CGGetActiveDisplayList");
    void *(*CopyMode)(DID) = (void *(*)(DID))dlsym(cg, "CGDisplayCopyDisplayMode");
    size_t (*PixW)(void *) = (size_t (*)(void *))dlsym(cg, "CGDisplayModeGetPixelWidth");
    size_t (*PixH)(void *) = (size_t (*)(void *))dlsym(cg, "CGDisplayModeGetPixelHeight");
    double (*Rate)(void *) = (double (*)(void *))dlsym(cg, "CGDisplayModeGetRefreshRate");
    void (*Release)(void *) = (void (*)(void *))dlsym(cg, "CGDisplayModeRelease");
    int (*Builtin)(DID) = (int (*)(DID))dlsym(cg, "CGDisplayIsBuiltin");
    if (!GetActive || !CopyMode || !PixW || !PixH || !Rate || !Release) return false;
    DID ids[8];
    uint32_t n = 0;
    if (GetActive(8, ids, &n) != 0 || !n) return false;
    v->s[0] = 0;
    for (uint32_t i = 0; i < n; i++) {
        void *m = CopyMode(ids[i]);
        if (!m) continue;
        double hz = Rate(m);
        vcat(v, "%s%zu×%zu", v->s[0] ? ", " : "", PixW(m), PixH(m));
        if (hz > 0) vcat(v, " @ %.0f Hz", hz);
        else if (Builtin && Builtin(ids[i])) vcat(v, " @ 60 Hz");
        if (Builtin && Builtin(ids[i]) && n > 1) vcat(v, " " DIM_ON "built-in" DIM_OFF);
        Release(m);
    }
    return v->s[0] != 0;
}

bool m_memory(Val *v) {
    long long total = sysctl_int("hw.memsize");
    vm_statistics64_data_t s;
    mach_msg_type_number_t cnt = HOST_VM_INFO64_COUNT;
    if (total <= 0 || host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&s, &cnt) != KERN_SUCCESS)
        return false;
    vm_size_t page;
    host_page_size(mach_host_self(), &page);
    /* Activity Monitor's "Memory Used" = app memory + wired + compressed */
    double used = ((double)s.internal_page_count - (double)s.purgeable_count + (double)s.wire_count +
                   (double)s.compressor_page_count) * (double)page;
    fmt_pair(v->s, sizeof v->s, used, (double)total);
    v->pct = (int)(used * 100 / (double)total + 0.5);
    return true;
}

bool m_swap(Val *v) {
    struct xsw_usage sw;
    size_t len = sizeof sw;
    if (sysctlbyname("vm.swapusage", &sw, &len, NULL, 0) != 0 || !sw.xsu_total) return false;
    fmt_pair(v->s, sizeof v->s, (double)sw.xsu_used, (double)sw.xsu_total);
    v->pct = (int)((double)sw.xsu_used * 100 / (double)sw.xsu_total + 0.5);
    return true;
}

bool m_battery(Val *v) {
    io_service_t b = IOServiceGetMatchingService(0, IOServiceMatching("AppleSmartBattery"));
    if (!b) return false;
    long long cur = io_int(b, "CurrentCapacity", -1), max = io_int(b, "MaxCapacity", -1);
    bool charging = io_int(b, "IsCharging", 0), ext = io_int(b, "ExternalConnected", 0);
    bool full = io_int(b, "FullyCharged", 0);
    long long mins = io_int(b, "TimeRemaining", -1);
    IOObjectRelease(b);
    if (cur < 0 || max <= 0) return false;
    v->pct = (int)(cur * 100 / max);
    if (full) vset(v, "full");
    else if (charging) vset(v, "charging");
    else if (ext) vset(v, "plugged in");
    else if (mins > 0 && mins < 6000) vset(v, "%lldh %lldm left", mins / 60, mins % 60);
    else vset(v, "discharging");
    if (!strncmp(v->s, "0h ", 3)) memmove(v->s, v->s + 3, strlen(v->s + 3) + 1);
    return true;
}
#endif
