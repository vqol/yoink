/* Shared POSIX pieces: terminal I/O, spin loop, paths, and the modules
 * that work the same on every Unix (shell, terminal env, de, disk, ip, locale). */
#ifndef _WIN32
#include "yoink.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <termios.h>
#include <unistd.h>

/* ---- terminal ---- */
bool term_is_tty(void) { return isatty(1); }

static struct winsize ws(void) {
    struct winsize w = {0};
    if (ioctl(1, TIOCGWINSZ, &w) != 0 || !w.ws_col) w.ws_col = 80, w.ws_row = 24;
    return w;
}
int term_cols(void) { return ws().ws_col; }
int term_rows(void) { return ws().ws_row; }
void term_cell_px(int *cw, int *ch) {
    struct winsize w = ws();
    *cw = w.ws_xpixel && w.ws_col ? w.ws_xpixel / w.ws_col : 0;
    *ch = w.ws_ypixel && w.ws_row ? w.ws_ypixel / w.ws_row : 0;
}

void out_write(const char *s, size_t n) {
    while (n) {
        ssize_t k = write(1, s, n);
        if (k < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return;
        }
        s += k, n -= (size_t)k;
    }
}

/* ---- spin: raw-ish input so any key stops it ---- */
static struct termios saved;
static int in_fd = -1;
static volatile sig_atomic_t stop_flag;
static void on_sig(int sig) {
    (void)sig;
    stop_flag = 1;
}

bool spin_begin(void) {
    in_fd = isatty(0) ? 0 : -1;
    if (in_fd < 0 || tcgetattr(in_fd, &saved)) return false;
    struct termios raw = saved;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    raw.c_cc[VMIN] = 0, raw.c_cc[VTIME] = 0;
    if (tcsetattr(in_fd, TCSANOW, &raw)) return false;
    struct sigaction sa = {0};
    sa.sa_handler = on_sig;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGWINCH, &sa, NULL);
    out_write("\x1b[?25l", 6);
    return true;
}

bool spin_wait(int ms) {
    if (stop_flag) return false;
    struct pollfd p = {in_fd, POLLIN, 0};
    int r = poll(&p, 1, ms);
    if (stop_flag) return false;
    if (r > 0) {
        char c[64];
        (void)!read(in_fd, c, sizeof c); /* swallow the key */
        return false;
    }
    return true;
}

void spin_end(void) {
    if (in_fd >= 0) tcsetattr(in_fd, TCSANOW, &saved);
    out_write("\x1b[0m\x1b[?25h", 10);
}

/* ---- paths ---- */
static const char *xdg(const char *var, const char *fallback, const char *file, char *buf, size_t n) {
    const char *base = getenv(var);
    if (base && *base)
        snprintf(buf, n, "%s/yoink/%s", base, file);
    else
        snprintf(buf, n, "%s/%s/yoink/%s", home_dir(), fallback, file);
    return buf;
}
const char *cache_path(void) {
    static char p[1024];
    return p[0] ? p : xdg("XDG_CACHE_HOME", ".cache", "cache", p, sizeof p);
}
const char *config_path(void) {
    static char p[1024];
    return p[0] ? p : xdg("XDG_CONFIG_HOME", ".config", "config", p, sizeof p);
}

void sys_title(char *user, size_t un, char *host, size_t hn) {
    const char *u = getenv("USER");
    if (!u || !*u) {
        struct passwd *pw = getpwuid(getuid());
        u = pw ? pw->pw_name : "user";
    }
    snprintf(user, un, "%s", u);
    if (gethostname(host, hn) != 0) snprintf(host, hn, "localhost");
    host[hn - 1] = 0;
    char *dot = strstr(host, ".local");
    if (dot && !dot[6]) *dot = 0;
}

/* ---- shell ---- */
bool k_shell(char *key, size_t n) {
    const char *sh = getenv("SHELL");
    if (!sh || !*sh) return false;
    struct stat st;
    long long mt = stat(sh, &st) == 0 ? (long long)st.st_mtime : 0;
    snprintf(key, n, "%s:%lld", sh, mt);
    return true;
}

bool m_shell(Val *v) {
    const char *sh = getenv("SHELL");
    if (!sh || !*sh) return false;
    const char *base = strrchr(sh, '/');
    base = base ? base + 1 : sh;
    char ver[32];
    if (shell_version(sh, ver, sizeof ver))
        vset(v, "%s %s", base, ver);
    else
        vset(v, "%s", base);
    return true;
}

/* ---- terminal: env first, then walk up parent processes ---- */
static const struct {
    const char *in, *out;
} TERM_NAMES[] = {
    {"Apple_Terminal", "Terminal"}, {"iTerm.app", "iTerm2"},      {"vscode", "VS Code"},
    {"WarpTerminal", "Warp"},       {"ghostty", "Ghostty"},        {"WezTerm", "WezTerm"},
    {"tmux", "tmux"},               {"Hyper", "Hyper"},            {"kitty", "kitty"},
    {"alacritty", "Alacritty"},     {"Alacritty", "Alacritty"},    {"wezterm-gui", "WezTerm"},
    {"gnome-terminal-", "GNOME Terminal"}, {"gnome-terminal-server", "GNOME Terminal"},
    {"konsole", "Konsole"},         {"foot", "foot"},              {"xterm", "xterm"},
    {"urxvt", "urxvt"},             {"st", "st"},                  {"terminator", "Terminator"},
    {"tilix", "Tilix"},             {"xfce4-terminal", "Xfce Terminal"}, {"kgx", "Console"},
    {"ptyxis-agent", "Ptyxis"},     {"rio", "Rio"},                {"contour", "Contour"},
    {"sshd", "SSH"},                {"sshd-session", "SSH"},       {"zellij", "Zellij"},
    {"screen", "screen"},           {"Terminal", "Terminal"},      {"code", "VS Code"},
    {"Code Helper", "VS Code"},     {"cursor", "Cursor"},          {"Cursor Helper", "Cursor"},
};

static const char *pretty_term(const char *name) {
    for (size_t i = 0; i < sizeof TERM_NAMES / sizeof *TERM_NAMES; i++)
        if (!strcmp(name, TERM_NAMES[i].in)) return TERM_NAMES[i].out;
    return NULL;
}

bool m_terminal(Val *v) {
    const char *tp = getenv("TERM_PROGRAM");
    if (tp && *tp) {
        const char *p = pretty_term(tp);
        vset(v, "%s", p ? p : tp);
        return true;
    }
    if (getenv("KITTY_WINDOW_ID")) return vset(v, "kitty"), true;
    if (getenv("ALACRITTY_WINDOW_ID") || getenv("ALACRITTY_LOG")) return vset(v, "Alacritty"), true;
    if (getenv("WEZTERM_EXECUTABLE")) return vset(v, "WezTerm"), true;
    if (getenv("GHOSTTY_RESOURCES_DIR")) return vset(v, "Ghostty"), true;
    if (getenv("KONSOLE_VERSION")) return vset(v, "Konsole"), true;
    if (getenv("TERMUX_VERSION")) return vset(v, "Termux"), true;
    if (getenv("WT_SESSION")) return vset(v, "Windows Terminal"), true;
    /* parent walk */
    static const char *skip[] = {"sh", "bash", "zsh", "fish", "dash", "ksh", "mksh", "nu", "elvish", "xonsh", "tcsh",
                                 "csh", "yoink", "sudo", "doas", "su", "login", "script", "env", "-zsh", "-bash", "-sh", "-fish"};
    int pid = (int)getppid();
    for (int depth = 0; depth < 12 && pid > 1; depth++) {
        char name[256];
        int ppid;
        if (!proc_info(pid, name, sizeof name, &ppid)) break;
        bool sk = false;
        for (size_t i = 0; i < sizeof skip / sizeof *skip; i++) sk |= !strcmp(name, skip[i]);
        if (!sk) {
            const char *p = pretty_term(name);
            vset(v, "%s", p ? p : name);
            return true;
        }
        pid = ppid;
    }
    return false;
}

bool m_de(Val *v) {
    const char *de = getenv("XDG_CURRENT_DESKTOP");
    if (!de || !*de) de = getenv("DESKTOP_SESSION");
    if (!de || !*de) return false;
    char d[64];
    snprintf(d, sizeof d, "%s", de);
    char *colon = strchr(d, ':');
    if (colon) *colon = 0;
    const char *st = getenv("XDG_SESSION_TYPE");
    if (!st || !*st) st = getenv("WAYLAND_DISPLAY") ? "wayland" : getenv("DISPLAY") ? "x11" : NULL;
    if (st)
        vset(v, "%s " DIM_ON "%s" DIM_OFF, d, st);
    else
        vset(v, "%s", d);
    return true;
}

bool m_disk(Val *v) {
    struct statvfs s;
    if (statvfs("/", &s) != 0 || !s.f_blocks) return false;
    double bs = (double)s.f_frsize, total = (double)s.f_blocks * bs, used = total - (double)s.f_bfree * bs;
    fmt_pair(v->s, sizeof v->s, used, total);
    v->pct = (int)(used * 100 / total + 0.5);
    return true;
}

bool m_ip(Val *v) {
    struct ifaddrs *ifs, *best = NULL;
    if (getifaddrs(&ifs)) return false;
    for (struct ifaddrs *i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
        if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        bool pref = !strcmp(i->ifa_name, "en0") || !strncmp(i->ifa_name, "eth", 3) || !strncmp(i->ifa_name, "wl", 2) ||
                    !strncmp(i->ifa_name, "en", 2);
        if (!best || (pref && !(!strcmp(best->ifa_name, "en0") || !strncmp(best->ifa_name, "eth", 3) ||
                                !strncmp(best->ifa_name, "wl", 2) || !strncmp(best->ifa_name, "en", 2))))
            best = i;
    }
    if (!best) return freeifaddrs(ifs), false;
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &((struct sockaddr_in *)best->ifa_addr)->sin_addr, ip, sizeof ip);
    int prefix = 0;
    if (best->ifa_netmask) {
        uint32_t m = ntohl(((struct sockaddr_in *)best->ifa_netmask)->sin_addr.s_addr);
        while (m & 0x80000000u) prefix++, m <<= 1;
    }
    vset(v, "%s/%d " DIM_ON "%s" DIM_OFF, ip, prefix, best->ifa_name);
    freeifaddrs(ifs);
    return true;
}

bool m_locale(Val *v) {
    const char *l = getenv("LC_ALL");
    if (!l || !*l) l = getenv("LANG");
    if (!l || !*l) return false;
    vset(v, "%s", l);
    return true;
}
#endif
