/* Minimal PNG decoder: zlib inflate + scanline filters, no dependencies.
 * Handles colour types 0/2/3/4/6 at bit depths 1-16, palettes with tRNS,
 * and Adam7 interlacing. Output is 8-bit RGBA. */
#include "yoink.h"

/* ---- inflate (RFC 1951) ---- */
typedef struct {
    const uint8_t *in;
    size_t len, pos;
    uint32_t bits;
    int nbits;
    uint8_t *out;
    size_t olen, ocap;
    bool err;
} Inf;

static inline uint32_t getbits(Inf *s, int n) {
    while (s->nbits < n) {
        if (s->pos >= s->len) {
            s->err = true;
            return 0;
        }
        s->bits |= (uint32_t)s->in[s->pos++] << s->nbits;
        s->nbits += 8;
    }
    uint32_t v = s->bits & ((1u << n) - 1);
    s->bits >>= n;
    s->nbits -= n;
    return v;
}

static bool emit(Inf *s, uint8_t b) {
    if (s->olen == s->ocap) {
        size_t cap = s->ocap ? s->ocap * 2 : 1 << 16;
        uint8_t *p = realloc(s->out, cap);
        if (!p) return s->err = true, false;
        s->out = p, s->ocap = cap;
    }
    s->out[s->olen++] = b;
    return true;
}

/* canonical Huffman table with a 9-bit fast lookup */
#define FAST 9
typedef struct {
    uint16_t fast[1 << FAST]; /* (len << 9 | sym), 0 = slow path */
    uint16_t count[16], sym[288];
} Huff;

static void huff_build(Huff *h, const uint8_t *lens, int n) {
    memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) h->count[lens[i]]++;
    h->count[0] = 0;
    uint16_t offs[16] = {0};
    for (int i = 1; i < 16; i++) offs[i] = offs[i - 1] + h->count[i - 1];
    for (int i = 0; i < n; i++)
        if (lens[i]) h->sym[offs[lens[i]]++] = (uint16_t)i;
    /* fast table: walk codes in canonical order */
    int code = 0, idx = 0;
    for (int len = 1; len <= FAST; len++) {
        for (int k = 0; k < h->count[len]; k++, code++, idx++) {
            int rev = 0;
            for (int b = 0; b < len; b++) rev |= ((code >> b) & 1) << (len - 1 - b);
            for (int fill = rev; fill < (1 << FAST); fill += 1 << len) h->fast[fill] = (uint16_t)(len << 9 | h->sym[idx]);
        }
        code <<= 1;
    }
}

static int huff_decode(Inf *s, const Huff *h) {
    while (s->nbits < FAST && s->pos < s->len) {
        s->bits |= (uint32_t)s->in[s->pos++] << s->nbits;
        s->nbits += 8;
    }
    uint16_t e = h->fast[s->bits & ((1 << FAST) - 1)];
    if (e && (e >> 9) <= s->nbits) {
        int len = e >> 9;
        s->bits >>= len, s->nbits -= len;
        return e & 511;
    }
    /* slow path (puff-style) */
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= (int)getbits(s, 1);
        int count = h->count[len];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count, first += count, first <<= 1, code <<= 1;
    }
    s->err = true;
    return -1;
}

static const uint16_t LBASE[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t LEXT[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t DBASE[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t DEXT[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static bool inflate_block(Inf *s, const Huff *lit, const Huff *dist) {
    for (;;) {
        int sym = huff_decode(s, lit);
        if (s->err || sym < 0) return false;
        if (sym < 256) {
            if (!emit(s, (uint8_t)sym)) return false;
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            size_t len = LBASE[sym] + getbits(s, LEXT[sym]);
            int ds = huff_decode(s, dist);
            if (ds < 0 || ds >= 30) return false;
            size_t d = DBASE[ds] + getbits(s, DEXT[ds]);
            if (s->err || d > s->olen) return false;
            while (len--)
                if (!emit(s, s->out[s->olen - d])) return false;
        }
    }
}

static bool inflate_(Inf *s) {
    int final;
    do {
        final = (int)getbits(s, 1);
        int type = (int)getbits(s, 2);
        if (s->err) return false;
        if (type == 0) {
            s->bits = 0, s->nbits = 0;
            if (s->pos + 4 > s->len) return false;
            size_t n = s->in[s->pos] | s->in[s->pos + 1] << 8;
            s->pos += 4;
            if (s->pos + n > s->len) return false;
            for (size_t i = 0; i < n; i++)
                if (!emit(s, s->in[s->pos + i])) return false;
            s->pos += n;
        } else if (type == 1) {
            static Huff lit, dist;
            static bool init;
            if (!init) {
                uint8_t l[288];
                for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                huff_build(&lit, l, 288);
                for (int i = 0; i < 30; i++) l[i] = 5;
                huff_build(&dist, l, 30);
                init = true;
            }
            if (!inflate_block(s, &lit, &dist)) return false;
        } else if (type == 2) {
            int hlit = (int)getbits(s, 5) + 257, hdist = (int)getbits(s, 5) + 1, hclen = (int)getbits(s, 4) + 4;
            static const uint8_t ord[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            uint8_t cl[19] = {0}, lens[320] = {0};
            for (int i = 0; i < hclen; i++) cl[ord[i]] = (uint8_t)getbits(s, 3);
            Huff ch;
            huff_build(&ch, cl, 19);
            for (int i = 0; i < hlit + hdist;) {
                int sym = huff_decode(s, &ch);
                if (s->err || sym < 0) return false;
                if (sym < 16) {
                    lens[i++] = (uint8_t)sym;
                } else {
                    int rep, val = 0;
                    if (sym == 16) {
                        if (!i) return false;
                        val = lens[i - 1], rep = 3 + (int)getbits(s, 2);
                    } else if (sym == 17) {
                        rep = 3 + (int)getbits(s, 3);
                    } else {
                        rep = 11 + (int)getbits(s, 7);
                    }
                    if (i + rep > hlit + hdist) return false;
                    while (rep--) lens[i++] = (uint8_t)val;
                }
            }
            static Huff lit, dist;
            huff_build(&lit, lens, hlit);
            huff_build(&dist, lens + hlit, hdist);
            if (!inflate_block(s, &lit, &dist)) return false;
        } else {
            return false;
        }
    } while (!final);
    return !s->err;
}

/* ---- PNG ---- */
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static inline int paeth(int a, int b, int c) {
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/* unfilter one (sub)image in place; returns pointer past it */
static const uint8_t *unfilter(uint8_t *dst, const uint8_t *src, int w, int h, int bpp_bits, int bpp) {
    size_t stride = ((size_t)w * bpp_bits + 7) / 8;
    for (int y = 0; y < h; y++) {
        int f = *src++;
        uint8_t *row = dst + (size_t)y * stride, *prev = y ? row - stride : NULL;
        for (size_t x = 0; x < stride; x++) {
            int a = x >= (size_t)bpp ? row[x - bpp] : 0, b = prev ? prev[x] : 0, c = prev && x >= (size_t)bpp ? prev[x - bpp] : 0;
            int v = src[x];
            switch (f) {
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) / 2; break;
            case 4: v += paeth(a, b, c); break;
            }
            row[x] = (uint8_t)v;
        }
        src += stride;
    }
    return src;
}

static int sample(const uint8_t *row, int x, int depth) {
    if (depth == 8) return row[x];
    if (depth == 16) return row[x * 2];
    int per = 8 / depth, shift = 8 - depth * (x % per + 1);
    return (row[x / per] >> shift) & ((1 << depth) - 1);
}

uint8_t *png_load(const char *path, int *ow, int *oh) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long fl = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fl < 33 || fl > (64l << 20)) return fclose(f), NULL;
    uint8_t *file = malloc((size_t)fl);
    if (!file || fread(file, 1, (size_t)fl, f) != (size_t)fl) return fclose(f), free(file), NULL;
    fclose(f);

    uint8_t *rgba = NULL, *idat = NULL, *raw = NULL;
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (memcmp(file, sig, 8)) goto done;
    int w = 0, h = 0, depth = 0, ctype = 0, interlace = 0;
    uint8_t pal[256][4];
    for (int i = 0; i < 256; i++) pal[i][0] = pal[i][1] = pal[i][2] = 0, pal[i][3] = 255;
    int trns_gray = -1, trns_r = -1, trns_g = -1, trns_b = -1;
    size_t ilen = 0, icap = 0;
    for (size_t p = 8; p + 12 <= (size_t)fl;) {
        uint32_t n = rd32(file + p);
        const uint8_t *type = file + p + 4, *d = file + p + 8;
        if (p + 12 + n > (size_t)fl) break;
        if (!memcmp(type, "IHDR", 4) && n >= 13) {
            w = (int)rd32(d), h = (int)rd32(d + 4), depth = d[8], ctype = d[9], interlace = d[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            for (uint32_t i = 0; i < n / 3 && i < 256; i++) pal[i][0] = d[i * 3], pal[i][1] = d[i * 3 + 1], pal[i][2] = d[i * 3 + 2];
        } else if (!memcmp(type, "tRNS", 4)) {
            if (ctype == 3)
                for (uint32_t i = 0; i < n && i < 256; i++) pal[i][3] = d[i];
            else if (ctype == 0 && n >= 2)
                trns_gray = d[0] << 8 | d[1];
            else if (ctype == 2 && n >= 6)
                trns_r = d[0] << 8 | d[1], trns_g = d[2] << 8 | d[3], trns_b = d[4] << 8 | d[5];
        } else if (!memcmp(type, "IDAT", 4)) {
            if (ilen + n > icap) {
                icap = (ilen + n) * 2;
                uint8_t *q = realloc(idat, icap);
                if (!q) goto done;
                idat = q;
            }
            memcpy(idat + ilen, d, n);
            ilen += n;
        } else if (!memcmp(type, "IEND", 4)) {
            break;
        }
        p += 12 + n;
    }
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || !idat || ilen < 2) goto done;
    int chans = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (!chans || (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16)) goto done;

    Inf s = {.in = idat + 2, .len = ilen - 2};
    if (!inflate_(&s)) {
        free(s.out);
        goto done;
    }
    int bits = chans * depth, bpp = bits < 8 ? 1 : bits / 8;
    rgba = malloc((size_t)w * h * 4);
    if (!rgba) {
        free(s.out);
        goto done;
    }
    /* passes: Adam7 or a single full pass */
    static const int AX[7] = {0, 4, 0, 2, 0, 1, 0}, AY[7] = {0, 0, 4, 0, 2, 0, 1};
    static const int DX[7] = {8, 8, 4, 4, 2, 2, 1}, DY[7] = {8, 8, 8, 4, 4, 2, 2};
    int npass = interlace ? 7 : 1;
    const uint8_t *src = s.out;
    raw = malloc(((size_t)w * bits + 7) / 8 * h + 16);
    for (int pass = 0; pass < npass && raw; pass++) {
        int x0 = interlace ? AX[pass] : 0, y0 = interlace ? AY[pass] : 0;
        int dx = interlace ? DX[pass] : 1, dy = interlace ? DY[pass] : 1;
        int pw = (w - x0 + dx - 1) / dx, ph = (h - y0 + dy - 1) / dy;
        if (pw <= 0 || ph <= 0) continue;
        size_t need = (((size_t)pw * bits + 7) / 8 + 1) * ph;
        if ((size_t)(src - s.out) + need > s.olen) break;
        src = unfilter(raw, src, pw, ph, bits, bpp);
        size_t stride = ((size_t)pw * bits + 7) / 8;
        for (int y = 0; y < ph; y++) {
            const uint8_t *row = raw + (size_t)y * stride;
            for (int x = 0; x < pw; x++) {
                uint8_t *o = rgba + ((size_t)(y0 + y * dy) * w + x0 + x * dx) * 4;
                int scale = depth < 8 ? 255 / ((1 << depth) - 1) : 1;
                if (ctype == 3) {
                    memcpy(o, pal[sample(row, x, depth)], 4);
                } else if (ctype == 0 || ctype == 4) {
                    int gi = depth == 16 ? row[x * chans * 2] << 8 | row[x * chans * 2 + 1] : sample(row, x * chans, depth);
                    int g = depth == 16 ? gi >> 8 : gi * scale;
                    o[0] = o[1] = o[2] = (uint8_t)g;
                    o[3] = ctype == 4 ? (uint8_t)sample(row, x * 2 + 1, depth) : (gi == trns_gray ? 0 : 255);
                } else {
                    int r = sample(row, x * chans, depth), g = sample(row, x * chans + 1, depth), b = sample(row, x * chans + 2, depth);
                    o[0] = (uint8_t)r, o[1] = (uint8_t)g, o[2] = (uint8_t)b;
                    if (ctype == 6) {
                        o[3] = (uint8_t)sample(row, x * chans + 3, depth);
                    } else {
                        int R = depth == 16 ? row[x * 6] << 8 | row[x * 6 + 1] : r;
                        int G = depth == 16 ? row[x * 6 + 2] << 8 | row[x * 6 + 3] : g;
                        int B = depth == 16 ? row[x * 6 + 4] << 8 | row[x * 6 + 5] : b;
                        o[3] = R == trns_r && G == trns_g && B == trns_b ? 0 : 255;
                    }
                }
            }
        }
    }
    free(s.out);
    *ow = w, *oh = h;
done:
    free(raw);
    free(idat);
    free(file);
    return rgba;
}
