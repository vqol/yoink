/* Getting the rendered logo onto the screen.
 *
 *   kitty   kitty graphics protocol (kitty, Ghostty, WezTerm): raw RGBA
 *   iterm   iTerm2 inline images (iTerm2): PNG
 *   blocks  everything else: half-block cells ("▀"), each cell is two
 *           pixels with separate fg/bg colours (24-bit, or 256-colour) */
#include "yoink.h"

/* ---- growable buffer ---- */
void buf_put(Buf *b, const void *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 65536;
        while (cap < b->len + n + 1) cap *= 2;
        char *p = realloc(b->p, cap);
        if (!p) return;
        b->p = p, b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}
void buf_puts(Buf *b, const char *s) { buf_put(b, s, strlen(s)); }
void buf_printf(Buf *b, const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (k > 0) buf_put(b, tmp, (size_t)k < sizeof tmp ? (size_t)k : sizeof tmp - 1);
}

/* ---- base64 ---- */
static void b64(Buf *out, const uint8_t *s, size_t n) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char tmp[4096];
    size_t t = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)s[i] << 16 | (i + 1 < n ? (uint32_t)s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        tmp[t++] = T[v >> 18 & 63];
        tmp[t++] = T[v >> 12 & 63];
        tmp[t++] = i + 1 < n ? T[v >> 6 & 63] : '=';
        tmp[t++] = i + 2 < n ? T[v & 63] : '=';
        if (t >= sizeof tmp - 4) buf_put(out, tmp, t), t = 0;
    }
    buf_put(out, tmp, t);
}

/* ---- PNG (zlib "stored" blocks: no compression, no dependencies) ---- */
static uint32_t crc_table[256];
static uint32_t crc32_(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t k = i;
            for (int j = 0; j < 8; j++) k = k & 1 ? 0xEDB88320u ^ (k >> 1) : k >> 1;
            crc_table[i] = k;
        }
    c = ~c;
    while (n--) c = crc_table[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = (uint8_t)v; }

static void png_chunk(Buf *b, const char *type, const uint8_t *data, size_t n) {
    uint8_t hdr[8];
    be32(hdr, (uint32_t)n);
    memcpy(hdr + 4, type, 4);
    buf_put(b, hdr, 8);
    if (n) buf_put(b, data, n);
    uint32_t c = crc32_(0, (const uint8_t *)type, 4);
    c = crc32_(c, data, n);
    uint8_t cb[4];
    be32(cb, c);
    buf_put(b, cb, 4);
}

void png_encode(Buf *b, const uint8_t *rgba, int w, int h) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    buf_put(b, sig, 8);
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)w), be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8, ihdr[9] = 6, ihdr[10] = ihdr[11] = ihdr[12] = 0;
    png_chunk(b, "IHDR", ihdr, 13);

    size_t raw = (size_t)h * (1 + (size_t)w * 4);
    size_t nblocks = (raw + 65534) / 65535;
    size_t zlen = 2 + raw + nblocks * 5 + 4;
    uint8_t *z = malloc(zlen), *o = z;
    if (!z) return;
    *o++ = 0x78, *o++ = 0x01;
    uint32_t a = 1, bb = 0;
    size_t left = raw, row_pos = 0;
    int y = 0;
    while (left) {
        size_t n = left > 65535 ? 65535 : left;
        *o++ = left == n;
        *o++ = (uint8_t)n, *o++ = (uint8_t)(n >> 8), *o++ = (uint8_t)~n, *o++ = (uint8_t)(~n >> 8);
        for (size_t k = 0; k < n; k++) {
            uint8_t v = row_pos == 0 ? 0 : rgba[(size_t)y * w * 4 + row_pos - 1];
            if (++row_pos == 1 + (size_t)w * 4) row_pos = 0, y++;
            *o++ = v;
            a = (a + v) % 65521, bb = (bb + a) % 65521;
        }
        left -= n;
    }
    be32(o, bb << 16 | a);
    o += 4;
    png_chunk(b, "IDAT", z, (size_t)(o - z));
    free(z);
    png_chunk(b, "IEND", NULL, 0);
}

/* ---- detection ---- */
static bool env_is(const char *k, const char *v) {
    const char *e = getenv(k);
    return e && !strcmp(e, v);
}
static bool env_has(const char *k, const char *v) {
    const char *e = getenv(k);
    return e && strstr(e, v);
}

GfxMode gfx_detect(const char *want) {
    if (want && *want && strcmp(want, "auto")) {
        if (!strcmp(want, "kitty")) return GFX_KITTY;
        if (!strcmp(want, "iterm")) return GFX_ITERM;
        return GFX_BLOCKS;
    }
    const char *term = getenv("TERM");
    bool mux = getenv("TMUX") || getenv("ZELLIJ") || (term && (!strncmp(term, "screen", 6) || !strncmp(term, "tmux", 4)));
    if (mux) return GFX_BLOCKS;
    if (getenv("KITTY_WINDOW_ID") || env_is("TERM", "xterm-kitty") || env_is("TERM_PROGRAM", "ghostty") ||
        env_is("TERM", "xterm-ghostty") || env_is("TERM_PROGRAM", "WezTerm"))
        return GFX_KITTY;
    if (env_is("TERM_PROGRAM", "iTerm.app") || env_is("LC_TERMINAL", "iTerm2")) return GFX_ITERM;
    return GFX_BLOCKS;
}

bool gfx_truecolor(void) {
    if (env_has("COLORTERM", "truecolor") || env_has("COLORTERM", "24bit")) return true;
    if (env_has("TERM", "direct") || env_has("TERM", "truecolor") || getenv("WT_SESSION") || getenv("KITTY_WINDOW_ID"))
        return true;
    static const char *tp[] = {"iTerm.app", "WezTerm", "ghostty", "vscode", "Hyper", "Tabby", "rio", "WarpTerminal"};
    for (size_t i = 0; i < sizeof tp / sizeof *tp; i++)
        if (env_is("TERM_PROGRAM", tp[i])) return true;
    return false;
}

/* ---- half-block cells ---- */
static int to256(const uint8_t *p) {
    int r = p[0], g = p[1], b = p[2];
    if (abs(r - g) < 10 && abs(g - b) < 10) { /* grey ramp */
        if (r < 8) return 16;
        if (r > 238) return 231;
        return 232 + (r - 8) / 10;
    }
    return 16 + 36 * ((r * 5 + 127) / 255) + 6 * ((g * 5 + 127) / 255) + (b * 5 + 127) / 255;
}

static void sgr_color(Buf *o, bool fg, const uint8_t *p, bool tc) {
    if (tc)
        buf_printf(o, "\x1b[%d;2;%d;%d;%dm", fg ? 38 : 48, p[0], p[1], p[2]);
    else
        buf_printf(o, "\x1b[%d;5;%dm", fg ? 38 : 48, to256(p));
}

/* one cell row of a (w × 2·rows) RGBA image */
void gfx_blocks_row(Buf *o, const uint8_t *rgba, int w, int row, bool tc) {
    const uint8_t *top = rgba + (size_t)(row * 2) * w * 4, *bot = top + (size_t)w * 4;
    for (int x = 0; x < w; x++) {
        const uint8_t *t = top + x * 4, *b = bot + x * 4;
        bool ht = t[3] >= 110, hb = b[3] >= 110;
        if (!ht && !hb) {
            buf_puts(o, "\x1b[0m ");
        } else if (ht && hb) {
            buf_puts(o, "\x1b[0m");
            sgr_color(o, true, t, tc);
            sgr_color(o, false, b, tc);
            buf_puts(o, "▀");
        } else {
            buf_puts(o, "\x1b[0m");
            sgr_color(o, true, ht ? t : b, tc);
            buf_puts(o, ht ? "▀" : "▄");
        }
    }
    buf_puts(o, "\x1b[0m");
}

/* ---- pixel protocols: drawn at the cursor, cursor left where it was ---- */
int gfx_id_base = 7100;
void gfx_image(Buf *o, GfxMode m, const uint8_t *rgba, int w, int h, int cols, int rows, int frame) {
    if (m == GFX_KITTY) {
        /* double-buffer between two image ids so frames never flicker */
        int id = gfx_id_base + (frame & 1), old = gfx_id_base + !(frame & 1);
        Buf enc = {0};
        b64(&enc, rgba, (size_t)w * h * 4);
        for (size_t off = 0; off < enc.len; off += 4096) {
            size_t n = enc.len - off > 4096 ? 4096 : enc.len - off;
            bool more = off + n < enc.len;
            if (off == 0)
                buf_printf(o, "\x1b_Ga=T,f=32,s=%d,v=%d,i=%d,p=1,c=%d,r=%d,C=1,q=2,m=%d;", w, h, id, cols, rows, more);
            else
                buf_printf(o, "\x1b_Gm=%d;", more);
            buf_put(o, enc.p + off, n);
            buf_puts(o, "\x1b\\");
        }
        free(enc.p);
        if (frame > 0) buf_printf(o, "\x1b_Ga=d,d=I,i=%d,q=2\x1b\\", old);
    } else if (m == GFX_ITERM) {
        Buf png = {0};
        png_encode(&png, rgba, w, h);
        buf_printf(o, "\x1b" "7\x1b]1337;File=inline=1;width=%d;height=%d;preserveAspectRatio=1;size=%zu:", cols, rows,
                   png.len);
        b64(o, (const uint8_t *)png.p, png.len);
        buf_puts(o, "\a\x1b" "8");
        free(png.p);
    }
}
