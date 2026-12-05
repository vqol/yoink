/* yoink — grabs your system info, fast.
 *
 * Flow: parse config + flags → run modules (cache first) → lay out the
 * info column in rounded-bracket groups → print it all in one write next
 * to a real 3D logo → spin the logo in place until a key is pressed. */
#include "yoink.h"

#include <ctype.h>
#include <math.h>
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

static const Module MODS[] = {
    {"os", "os", G_SYSTEM, m_os, NULL},
    {"host", "host", G_SYSTEM, m_host, k_hw},
    {"kernel", "kernel", G_SYSTEM, m_kernel, NULL},
    {"uptime", "uptime", G_SYSTEM, m_uptime, NULL},
    {"locale", "locale", G_SYSTEM, m_locale, NULL},
    {"packages", "packages", G_SOFTWARE, m_packages, k_packages},
    {"shell", "shell", G_SOFTWARE, m_shell, k_shell},
    {"terminal", "terminal", G_SOFTWARE, m_terminal, NULL},
    {"de", "de", G_SOFTWARE, m_de, NULL},
    {"cpu", "cpu", G_HARDWARE, m_cpu, k_hw},
    {"gpu", "gpu", G_HARDWARE, m_gpu, k_hw},
    {"display", "display", G_HARDWARE, m_display, NULL},
    {"memory", "memory", G_USAGE, m_memory, NULL},
    {"swap", "swap", G_USAGE, m_swap, NULL},
    {"disk", "disk", G_USAGE, m_disk, NULL},
    {"battery", "battery", G_USAGE, m_battery, NULL},
    {"ip", "ip", G_NETWORK, m_ip, NULL},
};
#define NMODS ((int)(sizeof MODS / sizeof *MODS))
static const char *GROUP_NAMES[G_COUNT] = {"system", "software", "hardware", "usage", "network"};
static const char *DEFAULT_MODULES =
    "os,host,kernel,uptime,packages,shell,terminal,de,cpu,gpu,memory,swap,disk,battery,ip";

/* ---- options ---- */
static struct {
    int order[NMODS], n;
    char logo[1024], gfx[16];
    bool spin, json, cache, bench, list;
    int color; /* -1 auto, 0 off, 1 on */
} opt = {.spin = true, .cache = true, .color = -1, .logo = "auto", .gfx = "auto"};

static void set_modules(const char *list) {
    opt.n = 0;
    const char *p = list;
    while (*p) {
        while (*p == ',' || *p == ' ') p++;
        size_t l = strcspn(p, ", ");
        for (int i = 0; i < NMODS && l; i++)
            if (strlen(MODS[i].id) == l && !strncmp(p, MODS[i].id, l)) {
                bool dup = false;
                for (int j = 0; j < opt.n; j++) dup |= opt.order[j] == i;
                if (!dup) opt.order[opt.n++] = i;
            }
        p += l;
    }
}

static bool truthy(const char *v) { return !strcmp(v, "true") || !strcmp(v, "yes") || !strcmp(v, "on") || !strcmp(v, "1"); }

static void set_option(const char *k, const char *v) {
    if (!strcmp(k, "modules")) set_modules(v);
    else if (!strcmp(k, "logo")) snprintf(opt.logo, sizeof opt.logo, "%s", v);
    else if (!strcmp(k, "gfx")) snprintf(opt.gfx, sizeof opt.gfx, "%s", v);
    else if (!strcmp(k, "spin")) opt.spin = truthy(v);
    else if (!strcmp(k, "cache")) opt.cache = truthy(v);
    else if (!strcmp(k, "color")) opt.color = !strcmp(v, "auto") ? -1 : truthy(v);
}

static void load_config(void) {
    const char *p = config_path();
    char buf[8192];
    if (!p || read_file(p, buf, sizeof buf) <= 0) return;
    for (char *line = buf; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = 0;
            char k[64], v[1024];
            snprintf(k, sizeof k, "%s", line);
            snprintf(v, sizeof v, "%s", eq + 1);
            trim(k), trim(v);
            size_t vl = strlen(v);
            if (vl >= 2 && (v[0] == '"' || v[0] == '\'') && v[vl - 1] == v[0]) v[vl - 1] = 0, memmove(v, v + 1, vl - 1);
            if (*k) set_option(k, v);
        }
        line = nl ? nl + 1 : NULL;
    }
}

static void usage(void) {
    static const char msg[] =
        "yoink " YOINK_VERSION " — grabs your system info, fast\n\n"
        "usage: yoink [options]\n\n"
        "  -m, --modules LIST   comma-separated modules to show (see --list)\n"
        "  -l, --logo LOGO      a PNG to extrude into 3D, or: auto, none, macos,\n"
        "                       linux, android, bsd, windows, generic\n"
        "      --gfx MODE       auto, kitty, iterm or blocks\n"
        "      --no-spin        don't spin the logo (any key stops it anyway)\n"
        "      --json           print JSON, no logo or colour\n"
        "      --no-color       plain text (also honours NO_COLOR)\n"
        "      --no-cache       recompute cached values\n"
        "      --bench          print how long each module took\n"
        "      --list           list modules\n"
        "  -h, --help           show this help\n"
        "  -v, --version        show the version\n\n"
        "config file: same keys as the long flags, one `key = value` per line.\n"
        "drop a logo.png next to it to use it as your logo.\n";
    fputs(msg, stdout);
}

static int parse_args(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *val = NULL;
        char key[64];
        const char *eq = strchr(a, '=');
        if (a[0] == '-' && a[1] == '-' && eq) {
            snprintf(key, sizeof key, "%.*s", (int)(eq - a), a);
            val = eq + 1;
            a = key;
        }
#define NEXT() (val ? val : (i + 1 < argc ? argv[++i] : ""))
        if (!strcmp(a, "-m") || !strcmp(a, "--modules")) set_modules(NEXT());
        else if (!strcmp(a, "-l") || !strcmp(a, "--logo")) snprintf(opt.logo, sizeof opt.logo, "%s", NEXT());
        else if (!strcmp(a, "--gfx")) snprintf(opt.gfx, sizeof opt.gfx, "%s", NEXT());
        else if (!strcmp(a, "--no-logo")) snprintf(opt.logo, sizeof opt.logo, "none");
        else if (!strcmp(a, "--spin")) opt.spin = true;
        else if (!strcmp(a, "--no-spin")) opt.spin = false;
        else if (!strcmp(a, "--json")) opt.json = true;
        else if (!strcmp(a, "--color")) opt.color = 1;
        else if (!strcmp(a, "--no-color")) opt.color = 0;
        else if (!strcmp(a, "--no-cache")) opt.cache = false;
        else if (!strcmp(a, "--bench")) opt.bench = true;
        else if (!strcmp(a, "--list")) opt.list = true;
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) return usage(), 0;
        else if (!strcmp(a, "-v") || !strcmp(a, "--version")) return fputs("yoink " YOINK_VERSION "\n", stdout), 0;
        else {
            fprintf(stderr, "yoink: unknown option '%s' (try --help)\n", argv[i]);
            return 2;
        }
#undef NEXT
    }
    return -1;
}

/* ---- output ---- */
static Buf out;
static bool color;
#define SGR(code) (color ? "\x1b[" code "m" : "")
#define P(s) buf_puts(&out, s)
#define PF(...) buf_printf(&out, __VA_ARGS__)

/* visible width of a UTF-8 string, skipping escapes */
static int vis_width(const char *s) {
    int w = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == 0x1b) {
            while (s[1] && !isalpha((unsigned char)s[1])) s++;
            if (s[1]) s++;
            continue;
        }
        if (c >= 0x20 && (c & 0xC0) != 0x80) w++;
    }
    return w;
}

static void put_value(const char *s) {
    for (; *s; s++) {
        if (*s == DIM_ON[0]) P(SGR("90"));
        else if (*s == DIM_OFF[0]) P(SGR("39"));
        else buf_put(&out, s, 1);
    }
}

static const char *pct_color(int p, bool inverse) {
    if (inverse) return p > 40 ? "32" : p > 15 ? "33" : "31";
    return p < 60 ? "32" : p < 85 ? "33" : "31";
}

static void put_bar(const Val *v) {
    int p = v->pct < 0 ? 0 : v->pct > 100 ? 100 : v->pct;
    int fill = (p + 5) / 10;
    const char *c = pct_color(p, v->inverse);
    if (color) PF("\x1b[%sm", c);
    for (int i = 0; i < fill; i++) P("■");
    if (color) P("\x1b[90m");
    for (int i = fill; i < 10; i++) P(color ? "■" : "□");
    if (color) PF("\x1b[%sm", c);
    PF(" %d%%", p);
    P(SGR("39"));
    if (v->s[0]) {
        P("  ");
        P(SGR("90"));
        for (const char *s = v->s; *s; s++)
            if (*s != DIM_ON[0] && *s != DIM_OFF[0]) buf_put(&out, s, 1);
        P(SGR("39"));
    }
}

static void json_str(const char *s) {
    P("\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == DIM_ON[0] || c == DIM_OFF[0]) continue;
        if (c == '"' || c == '\\') PF("\\%c", c);
        else if (c < 0x20) PF("\\u%04x", c);
        else buf_put(&out, s, 1);
    }
    P("\"");
}

static bool file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* "auto" → ~/.config/yoink/logo.png if present, else the OS's built-in logo */
static void resolve_logo(char *dst, size_t n) {
    const char *l = opt.logo;
    if (!strcmp(l, "auto")) {
        char p[1100];
        snprintf(p, sizeof p, "%s", config_path());
        char *slash = strrchr(p, '/');
        if (!slash) slash = strrchr(p, '\\');
        if (slash) {
            snprintf(slash + 1, sizeof p - (size_t)(slash + 1 - p), "logo.png");
            if (file_exists(p)) return (void)snprintf(dst, n, "%s", p);
        }
        return (void)snprintf(dst, n, "%s", sys_logo());
    }
    if (l[0] == '~' && (l[1] == '/' || l[1] == '\\')) return (void)snprintf(dst, n, "%s%s", home_dir(), l + 1);
    snprintf(dst, n, "%s", l);
}

#define SPIN_START (-0.5f)
#define SPIN_SPEED 0.8f /* rad/s → one turn every ~8 s */

int main(int argc, char **argv) {
    double t_start = now_sec();
    sys_init();
    set_modules(DEFAULT_MODULES);
    load_config();
    int rc = parse_args(argc, argv);
    if (rc >= 0) return rc;

    if (opt.list) {
        for (int g = 0; g < G_COUNT; g++) {
            printf("%s\n", GROUP_NAMES[g]);
            for (int i = 0; i < NMODS; i++)
                if (MODS[i].group == g) printf("  %s\n", MODS[i].id);
        }
        return 0;
    }

    bool tty = term_is_tty();
    const char *nc = getenv("NO_COLOR");
    color = opt.color == 1 || (opt.color == -1 && tty && !(nc && *nc));
    if (opt.json) color = false;

    /* ---- gather ---- */
    bool any_cached = false;
    for (int i = 0; i < opt.n; i++) any_cached |= MODS[opt.order[i]].key != NULL;
    if (opt.cache && any_cached) cache_load();

    static Val vals[NMODS];
    bool ok[NMODS] = {0};
    double took[NMODS] = {0};
    for (int k = 0; k < opt.n; k++) {
        int i = opt.order[k];
        const Module *m = &MODS[i];
        Val *v = &vals[i];
        v->pct = -1;
        v->inverse = false;
        double t0 = now_sec();
        char key[160];
        if (m->key && m->key(key, sizeof key)) {
            if (opt.cache && cache_get(m->id, key, v)) {
                ok[i] = v->pct != -2;
            } else {
                ok[i] = m->fn(v);
                Val store = *v;
                if (!ok[i]) store.s[0] = 0, store.pct = -2;
                cache_put(m->id, key, &store);
            }
        } else {
            ok[i] = m->fn(v);
        }
        if (!strcmp(m->id, "battery")) v->inverse = true;
        took[i] = now_sec() - t0;
    }
    if (opt.cache) cache_save();

    char user[128] = "", host[256] = "";
    sys_title(user, sizeof user, host, sizeof host);

    /* ---- JSON ---- */
    if (opt.json) {
        P("{\n  \"title\": ");
        char t[400];
        snprintf(t, sizeof t, "%s@%s", user, host);
        json_str(t);
        for (int k = 0; k < opt.n; k++) {
            int i = opt.order[k];
            if (!ok[i]) continue;
            PF(",\n  \"%s\": ", MODS[i].id);
            if (vals[i].pct >= 0) {
                P("{\"text\": ");
                json_str(vals[i].s);
                PF(", \"percent\": %d}", vals[i].pct);
            } else {
                json_str(vals[i].s);
            }
        }
        P("\n}\n");
        out_write(out.p, out.len);
        return 0;
    }

    /* ---- info column ---- */
    enum { MAXL = 64 };
    static char *lines[MAXL];
    int nl = 0, label_w = 0;
    for (int k = 0; k < opt.n; k++) {
        int i = opt.order[k];
        int l = (int)strlen(MODS[i].label);
        if (ok[i] && l > label_w) label_w = l;
    }
#define LINE_BEGIN() (out.len = 0)
#define LINE_END() (lines[nl++] = strdup(out.p ? out.p : ""))

    LINE_BEGIN();
    PF("%s%s%s%s@%s%s%s%s", SGR("1"), user, SGR("22"), SGR("90"), SGR("39"), SGR("1"), host, SGR("22"));
    LINE_END();
    for (int g = 0; g < G_COUNT && nl < MAXL - 4; g++) {
        int members[NMODS], nm = 0;
        for (int k = 0; k < opt.n; k++) {
            int i = opt.order[k];
            if (MODS[i].group == g && ok[i]) members[nm++] = i;
        }
        if (!nm) continue;
        LINE_BEGIN();
        PF("%s╭─ %s%s%s%s", SGR("90"), SGR("39"), SGR("35"), GROUP_NAMES[g], SGR("39"));
        LINE_END();
        for (int j = 0; j < nm && nl < MAXL - 3; j++) {
            int i = members[j];
            LINE_BEGIN();
            PF("%s%s%s%s%-*s%s ", SGR("90"), j == nm - 1 ? "╰ " : "│ ", SGR("39"), SGR("34"), label_w, MODS[i].label,
               SGR("39"));
            if (vals[i].pct >= 0) put_bar(&vals[i]);
            else put_value(vals[i].s);
            LINE_END();
        }
    }
    if (color) {
        lines[nl++] = "";
        LINE_BEGIN();
        for (int c = 0; c < 8; c++) PF("\x1b[3%dm███", c);
        P("\x1b[39m");
        LINE_END();
    }
    out.len = 0;

    /* ---- logo ---- */
    char logo[1100];
    resolve_logo(logo, sizeof logo);
    bool show_logo = strcmp(logo, "none") != 0 && color && tty;
    int info_w = 0;
    for (int i = 0; i < nl; i++) {
        int w = vis_width(lines[i]);
        if (w > info_w) info_w = w;
    }
    const int GAP = 3;
    if (show_logo && term_cols() < LOGO_W + GAP + info_w) show_logo = false;

    GfxMode gfx = gfx_detect(opt.gfx);
    bool tc = gfx_truecolor();
    int pw = LOGO_W, ph = LOGO_H * 2, ss = 4; /* half-block pixels */
    if (gfx != GFX_BLOCKS) {
        int cw, ch;
        term_cell_px(&cw, &ch);
        if (cw <= 0 || ch <= 0) cw = 10, ch = 20;
        pw = LOGO_W * cw, ph = LOGO_H * ch;
        const int cap = gfx == GFX_ITERM ? 260 : 320;
        if (pw > cap || ph > cap) {
            float k = (float)cap / (float)(pw > ph ? pw : ph);
            pw = (int)(pw * k), ph = (int)(ph * k);
        }
        ss = 2;
    }
    uint8_t *rgba = show_logo ? malloc((size_t)pw * ph * 4) : NULL;
    if (!rgba) show_logo = false;
    if (show_logo) logo_render(logo, SPIN_START, pw, ph, ss, rgba);
    gfx_id_base = 1 + (int)((unsigned)getpid() % 100000u) * 2;

    int rows = show_logo && LOGO_H > nl ? LOGO_H : nl;
    for (int r = 0; r < rows; r++) {
        bool has = r < nl && lines[r][0];
        if (show_logo) {
            if (gfx == GFX_BLOCKS && r < LOGO_H) gfx_blocks_row(&out, rgba, pw, r, tc);
            else if (has) PF("%*s", LOGO_W, "");
            if (has) PF("%*s", GAP, "");
        }
        if (r < nl) P(lines[r]);
        P(SGR("0"));
        P("\n");
    }
    if (show_logo && gfx != GFX_BLOCKS) {
        PF("\x1b[%dA\r", rows);
        gfx_image(&out, gfx, rgba, pw, ph, LOGO_W, LOGO_H, 0);
        PF("\x1b[%dB", rows);
    }
    out_write(out.p, out.len);

    if (opt.bench) {
        double total = 0;
        fprintf(stderr, "\n%-10s %8s\n", "module", "µs");
        for (int k = 0; k < opt.n; k++) {
            int i = opt.order[k];
            fprintf(stderr, "%-10s %8.0f%s\n", MODS[i].id, took[i] * 1e6, ok[i] ? "" : "  (hidden)");
            total += took[i];
        }
        fprintf(stderr, "%-10s %8.0f\n%-10s %8.0f\n", "modules", total * 1e6, "total", (now_sec() - t_start) * 1e6);
        return 0;
    }

    /* ---- spin ---- */
    if (show_logo && opt.spin && rows < term_rows() && spin_begin()) {
        double t0 = now_sec();
        int frame = 1, ms = gfx == GFX_BLOCKS ? 33 : 40;
        while (spin_wait(ms)) {
            float a = SPIN_START + (float)((now_sec() - t0) * SPIN_SPEED);
            logo_render(logo, a, pw, ph, ss, rgba);
            out.len = 0;
            PF("\x1b[%dA\r", rows);
            if (gfx == GFX_BLOCKS) {
                for (int r = 0; r < LOGO_H; r++) {
                    gfx_blocks_row(&out, rgba, pw, r, tc);
                    P("\r\n");
                }
                if (rows > LOGO_H) PF("\x1b[%dB", rows - LOGO_H);
            } else {
                gfx_image(&out, gfx, rgba, pw, ph, LOGO_W, LOGO_H, frame++);
                PF("\x1b[%dB", rows);
            }
            out_write(out.p, out.len);
        }
        spin_end();
    }
    return 0;
}
