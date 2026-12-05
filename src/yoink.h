/* yoink — a fast system info fetcher. MIT licensed. */
#ifndef YOINK_H
#define YOINK_H

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define YOINK_VERSION "0.1.0"

/* ---- styled value text --------------------------------------------------
 * Module values may contain these markers; the renderer turns them into
 * colour codes (or strips them for --json / --no-color). */
#define DIM_ON "\x01"
#define DIM_OFF "\x02"

#define VAL_MAX 256

typedef struct {
    char s[VAL_MAX]; /* display text, may contain DIM markers */
    int pct;         /* 0..100 → rendered as a usage bar, -1 = none */
    bool inverse;    /* high is good (battery) */
} Val;

typedef bool (*ModFn)(Val *v);
typedef bool (*KeyFn)(char *key, size_t n);

enum { G_SYSTEM, G_SOFTWARE, G_HARDWARE, G_USAGE, G_NETWORK, G_COUNT };

typedef struct {
    const char *id;
    const char *label;
    int group;
    ModFn fn;
    KeyFn key; /* non-NULL → value is cacheable, validated by this key */
} Module;

/* ---- tiny helpers (util.c) ---- */
void vset(Val *v, const char *fmt, ...);
void vcat(Val *v, const char *fmt, ...);
long read_file(const char *path, char *buf, size_t n); /* NUL-terminated, -1 on error */
bool read_line(const char *path, char *buf, size_t n); /* first line, trimmed */
void trim(char *s);
void squeeze_spaces(char *s);
void strip_all(char *s, const char *needle);
void fmt_bytes(char *out, size_t n, double bytes);
void fmt_pair(char *out, size_t n, double used, double total); /* "13.6/16.0 GiB" */
void fmt_duration(char *out, size_t n, long secs);
void fmt_freq(char *out, size_t n, double hz);
void clean_cpu_name(char *s);
int count_dir(const char *path, bool dirs_only);
bool file_mtime_key(char *key, size_t n, const char *const *paths);
const char *home_dir(void);
double now_sec(void);
int shell_version(const char *shell_path, char *out, size_t n);

/* ---- platform backend (sys_*.c) ---- */
void sys_init(void);
void sys_title(char *user, size_t un, char *host, size_t hn);
const char *sys_logo(void); /* "macos", "linux", "android", "bsd", "windows" */
bool m_os(Val *v);
bool m_host(Val *v);
bool m_kernel(Val *v);
bool m_uptime(Val *v);
bool m_packages(Val *v);
bool m_shell(Val *v);
bool m_terminal(Val *v);
bool m_de(Val *v);
bool m_cpu(Val *v);
bool m_gpu(Val *v);
bool m_display(Val *v);
bool m_memory(Val *v);
bool m_swap(Val *v);
bool m_disk(Val *v);
bool m_battery(Val *v);
bool m_ip(Val *v);
bool m_locale(Val *v);
bool k_hw(char *key, size_t n);
bool k_shell(char *key, size_t n);
bool k_packages(char *key, size_t n);
const char *cache_path(void);
const char *config_path(void);

bool proc_info(int pid, char *name, size_t n, int *ppid); /* process name + parent */

/* terminal + I/O (sys_*.c) */
bool term_is_tty(void);
int term_cols(void);
int term_rows(void);
void out_write(const char *s, size_t n);
/* spin support: returns false if unsupported */
bool spin_begin(void);
bool spin_wait(int ms); /* true → keep spinning */
void spin_end(void);

/* ---- 3D logo (logo.c) ---- */
#define LOGO_W 36 /* cells */
#define LOGO_H 18
bool logo_find(const char *name);
void logo_render(const char *name, float angle, int w, int h, int ss, uint8_t *rgba);

/* ---- output (gfx.c) ---- */
typedef struct {
    char *p;
    size_t len, cap;
} Buf;
void buf_put(Buf *b, const void *s, size_t n);
void buf_puts(Buf *b, const char *s);
void buf_printf(Buf *b, const char *fmt, ...);
typedef enum { GFX_BLOCKS, GFX_KITTY, GFX_ITERM } GfxMode;
GfxMode gfx_detect(const char *want);
bool gfx_truecolor(void);
void png_encode(Buf *b, const uint8_t *rgba, int w, int h);
void gfx_blocks_row(Buf *o, const uint8_t *rgba, int w, int row, bool truecolor);
extern int gfx_id_base; /* kitty image ids: unique per run so old logos stay in scrollback */
void gfx_image(Buf *o, GfxMode m, const uint8_t *rgba, int w, int h, int cols, int rows, int frame);
void term_cell_px(int *cw, int *ch);

/* ---- cache (cache.c) ---- */
void cache_load(void);
bool cache_get(const char *id, const char *key, Val *v);
void cache_put(const char *id, const char *key, const Val *v);
void cache_save(void);

#endif
