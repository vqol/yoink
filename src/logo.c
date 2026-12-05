/* Real 3D logos.
 *
 * Each logo is a flat 2D silhouette given as an "inside-ness" field g(x, y)
 * (> 0 inside, roughly the distance to the edge, in logo units), extruded
 * into a slab: a flat front and back plus straight side walls. It is
 * triangulated on a grid; vertices next to the edge are snapped onto the
 * outline so the silhouette stays smooth. Every frame the mesh is rotated about the vertical axis (with a
 * slight camera tilt and perspective), rasterised into a supersampled
 * z-buffer with per-pixel Blinn-Phong shading, and downsampled into an
 * RGBA image with antialiased, transparent edges.
 *
 * All art here is original. Coordinates: x right, y up, roughly [-1, 1]. */
#include "yoink.h"

#include <math.h>

#define RGB(r, g, b) ((uint32_t)((r) << 16 | (g) << 8 | (b)))

struct Pal;
typedef struct {
    const char *name;
    float (*g)(float x, float y);                    /* analytic outline ...   */
    uint32_t (*color)(float x, float y, bool front); /* ... and its colours    */
    float thick;                                     /* half the extrusion depth */
    const char *const *art;                          /* or: ASCII art + palette */
    const struct Pal *pal;
} Shape;

/* ---- primitives ---- */
static inline float ell(float x, float y, float cx, float cy, float rx, float ry) {
    float dx = (x - cx) / rx, dy = (y - cy) / ry;
    return (1.f - sqrtf(dx * dx + dy * dy)) * fminf(rx, ry);
}

/* ellipse whose rx axis points at angle a (radians) */
static inline float rell(float x, float y, float cx, float cy, float rx, float ry, float a) {
    float c = cosf(a), s = sinf(a), dx = x - cx, dy = y - cy;
    return ell(dx * c + dy * s, -dx * s + dy * c, 0, 0, rx, ry);
}

static inline float rbox(float x, float y, float cx, float cy, float hw, float hh, float r) {
    float dx = fabsf(x - cx) - hw + r, dy = fabsf(y - cy) - hh + r;
    float ox = fmaxf(dx, 0), oy = fmaxf(dy, 0);
    return -(sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0) - r);
}

/* ---- apple (macOS) ---- */
static float apple_g(float x, float y) {
    float body = fmaxf(ell(x, y, -0.3f, -0.17f, 0.6f, 0.72f), ell(x, y, 0.3f, -0.17f, 0.6f, 0.72f));
    body = fminf(body, -ell(x, y, 1.02f, 0.0f, 0.34f, 0.34f)); /* the bite */
    float leaf = rell(x, y, 0.15f, 0.79f, 0.25f, 0.1f, 0.95f);
    return fmaxf(body, leaf);
}
static uint32_t apple_c(float x, float y, bool front) {
    (void)x, (void)front;
    if (y > 0.33f) return RGB(92, 190, 74);   /* green  */
    if (y > 0.11f) return RGB(250, 196, 48);  /* yellow */
    if (y > -0.11f) return RGB(242, 130, 42); /* orange */
    if (y > -0.33f) return RGB(226, 64, 70);  /* red    */
    if (y > -0.56f) return RGB(152, 72, 160); /* purple */
    return RGB(30, 150, 220);                 /* blue   */
}

/* ---- ASCII-art logos ------------------------------------------------------
 * Each character is one square pixel; the palette gives its colour (front
 * and back) and how far it sticks out, so a logo becomes a layered relief:
 * every depth level is extruded separately. '.' or ' ' is empty. */

typedef struct Pal {
    char key;
    uint32_t front, back;
    float depth; /* multiples of the logo's base half-thickness */
} Pal;

/* ---- robot head (Android) ---- */
static float droid_g(float x, float y) {
    float g = fminf(ell(x, y, 0, -0.45f, 0.9f, 0.9f), y + 0.45f);
    g = fmaxf(g, rell(x, y, -0.45f, 0.58f, 0.24f, 0.05f, 2.1f));
    g = fmaxf(g, rell(x, y, 0.45f, 0.58f, 0.24f, 0.05f, 1.04f));
    return g;
}
static uint32_t droid_c(float x, float y, bool front) {
    if (front && (ell(x, y, -0.34f, -0.05f, 0.09f, 0.09f) > 0 || ell(x, y, 0.34f, -0.05f, 0.09f, 0.09f) > 0))
        return RGB(250, 250, 250);
    return RGB(61, 220, 132);
}

/* ---- horned ball (BSD) ---- */
static float bsd_g(float x, float y) {
    float g = ell(x, y, 0, -0.18f, 0.72f, 0.72f);
    g = fmaxf(g, rell(x, y, -0.56f, 0.58f, 0.32f, 0.09f, 2.25f));
    g = fmaxf(g, rell(x, y, 0.56f, 0.58f, 0.32f, 0.09f, 0.89f));
    return g;
}
static uint32_t bsd_c(float x, float y, bool front) {
    (void)front;
    return y > 0.45f && fabsf(x) > 0.3f ? RGB(250, 245, 240) : RGB(214, 40, 40);
}

/* ---- four panes (Windows) ---- */
static float win_g(float x, float y) {
    float g = -1;
    for (int i = -1; i <= 1; i += 2)
        for (int j = -1; j <= 1; j += 2) g = fmaxf(g, rbox(x, y, i * 0.43f, j * 0.43f, 0.38f, 0.38f, 0.05f));
    return g;
}
static uint32_t win_c(float x, float y, bool front) {
    (void)x, (void)y, (void)front;
    return RGB(0, 120, 215);
}

/* ---- generic (anything else): a terminal window ---- */
static float term_g(float x, float y) { return rbox(x, y, 0, 0, 0.88f, 0.68f, 0.14f); }
static uint32_t term_c(float x, float y, bool front) {
    if (!front) return RGB(60, 64, 72);
    if (y > 0.44f) return RGB(90, 96, 108);
    if (rell(x, y, -0.45f, 0.08f, 0.22f, 0.05f, -0.6f) > 0 || rell(x, y, -0.45f, -0.2f, 0.22f, 0.05f, 0.6f) > 0 ||
        rbox(x, y, 0.05f, -0.35f, 0.22f, 0.05f, 0.02f) > 0)
        return RGB(80, 220, 120);
    return RGB(24, 26, 32);
}

static const Shape SHAPES[] = {
    {"macos", apple_g, apple_c, 0.2f, NULL, NULL},
    {"linux", term_g, term_c, 0.14f, NULL, NULL},
    {"android", droid_g, droid_c, 0.2f, NULL, NULL},
    {"bsd", bsd_g, bsd_c, 0.2f, NULL, NULL},
    {"windows", win_g, win_c, 0.12f, NULL, NULL},
    {"generic", term_g, term_c, 0.14f, NULL, NULL},
};

static const Shape *find(const char *name) {
    for (size_t i = 0; i < sizeof SHAPES / sizeof *SHAPES; i++)
        if (!strcmp(SHAPES[i].name, name)) return &SHAPES[i];
    return NULL;
}

bool logo_find(const char *name) { return find(name) != NULL; }

/* ---- mesh ----------------------------------------------------------------
 * Marching squares over the silhouette field: every grid cell contributes
 * the part of itself that lies inside the outline (corners + interpolated
 * edge crossings). That polygon becomes the front face (z = +T) and back
 * face (z = -T); each piece of outline it contains becomes a side wall. */

#define GRID 160
#define EXTENT 1.08f /* grid covers [-EXTENT, EXTENT]² */

typedef struct {
    float x, y, z, nx, ny, nz, r, g, b;
    float tx, ty; /* texture lookup position (walls look slightly inward) */
} MV;

static MV *mv;
static int nmv, cmv;
static float img_px; /* object units per image pixel */
static bool tex;     /* current mesh is an image */
static int *mt;
static int nmt, cmt;
static const Shape *mesh_shape;

static int add_v(float x, float y, float z, float nx, float ny, float nz, uint32_t c) {
    if (nmv == cmv) {
        cmv = cmv ? cmv * 2 : 8192;
        mv = realloc(mv, sizeof(MV) * (size_t)cmv);
    }
    mv[nmv] = (MV){x, y, z, nx, ny, nz, (float)(c >> 16 & 255) / 255.f, (float)(c >> 8 & 255) / 255.f,
                   (float)(c & 255) / 255.f, x, y};
    if (nz == 0 && tex) mv[nmv].tx -= nx * img_px * 2.5f, mv[nmv].ty -= ny * img_px * 2.5f;
    return nmv++;
}

static void add_t(int a, int b, int c) {
    if (nmt + 3 > cmt) {
        cmt = cmt ? cmt * 2 : 24576;
        mt = realloc(mt, sizeof(int) * (size_t)cmt);
    }
    mt[nmt++] = a, mt[nmt++] = b, mt[nmt++] = c;
}

/* ---- image logos: any PNG, extruded ---------------------------------------
 * The alpha channel is the outline (fully opaque images get their border
 * colour flood-filled away); the pixels are texture-mapped onto the front
 * and back faces per screen pixel, so detail is kept at full resolution. */
uint8_t *png_load(const char *path, int *w, int *h);

static uint8_t *img;
static int img_w, img_h, img_x0, img_y0, img_x1, img_y1;
static Shape image_shape = {"image", NULL, NULL, 0.11f, NULL, NULL};

static void key_background(void) {
    for (int i = 0; i < img_w * img_h; i++)
        if (img[i * 4 + 3] < 250) return; /* has real transparency */
    uint8_t bg[3] = {img[0], img[1], img[2]};
    int n = img_w * img_h, *stack = malloc(sizeof(int) * (size_t)n), top = 0;
    if (!stack) return;
#define NEAR_BG(k) (abs(img[(k) * 4] - bg[0]) + abs(img[(k) * 4 + 1] - bg[1]) + abs(img[(k) * 4 + 2] - bg[2]) < 60)
    for (int x = 0; x < img_w; x++) stack[top++] = x, stack[top++] = (img_h - 1) * img_w + x;
    for (int y = 0; y < img_h; y++) stack[top++] = y * img_w, stack[top++] = y * img_w + img_w - 1;
    while (top) {
        int k = stack[--top];
        if (img[k * 4 + 3] == 0 || !NEAR_BG(k)) continue;
        img[k * 4 + 3] = 0;
        int x = k % img_w, y = k / img_w;
        if (x > 0 && top < n) stack[top++] = k - 1;
        if (x < img_w - 1 && top < n) stack[top++] = k + 1;
        if (y > 0 && top < n) stack[top++] = k - img_w;
        if (y < img_h - 1 && top < n) stack[top++] = k + img_w;
    }
#undef NEAR_BG
    free(stack);
}

static bool image_open(const char *path) {
    free(img);
    img = png_load(path, &img_w, &img_h);
    if (!img) return false;
    key_background();
    img_x0 = img_w, img_y0 = img_h, img_x1 = -1, img_y1 = -1;
    for (int y = 0; y < img_h; y++)
        for (int x = 0; x < img_w; x++)
            if (img[(y * img_w + x) * 4 + 3] >= 128) {
                if (x < img_x0) img_x0 = x;
                if (x > img_x1) img_x1 = x;
                if (y < img_y0) img_y0 = y;
                if (y > img_y1) img_y1 = y;
            }
    if (img_x1 < 0) return false;
    int bw = img_x1 - img_x0 + 1, bh = img_y1 - img_y0 + 1;
    img_px = 1.9f / (float)(bw > bh ? bw : bh);
    return true;
}

/* object (x, y) → continuous image pixel coordinates */
static inline void img_uv(float x, float y, float *u, float *v) {
    *u = (img_x0 + img_x1 + 1) * 0.5f + x / img_px - 0.5f;
    *v = (img_y0 + img_y1 + 1) * 0.5f - y / img_px - 0.5f;
}

static inline const uint8_t *img_at(int x, int y) {
    static const uint8_t clear[4] = {0, 0, 0, 0};
    if (x < 0 || y < 0 || x >= img_w || y >= img_h) return clear;
    return img + ((size_t)y * img_w + x) * 4;
}

/* bilinear, alpha-weighted so edges don't pick up dark fringes; returns alpha 0..1 */
static float img_sample(float x, float y, float *rgb) {
    float u, v;
    img_uv(x, y, &u, &v);
    int i = (int)floorf(u), j = (int)floorf(v);
    float fx = u - i, fy = v - j;
    const uint8_t *p[4] = {img_at(i, j), img_at(i + 1, j), img_at(i, j + 1), img_at(i + 1, j + 1)};
    float w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    float a = 0, r = 0, g = 0, b = 0;
    for (int k = 0; k < 4; k++) {
        float wa = w[k] * p[k][3];
        a += wa, r += wa * p[k][0], g += wa * p[k][1], b += wa * p[k][2];
    }
    if (rgb) {
        if (a > 0) rgb[0] = r / a / 255.f, rgb[1] = g / a / 255.f, rgb[2] = b / a / 255.f;
        else rgb[0] = rgb[1] = rgb[2] = 0;
    }
    return a / 255.f;
}

/* ---- field + colour sources: analytic shape, ASCII art or image ---- */
static const Shape *cur;
static int art_w, art_h;
static float art_px;               /* object units per art pixel */
static float art_depth[64][64];    /* per-pixel depth, 0 = empty */
static uint32_t art_front[64][64], art_back[64][64];
static float level_z;              /* current level's depth threshold */

static void art_load(const Shape *sh) {
    art_w = art_h = 0;
    for (; sh->art[art_h] && art_h < 64; art_h++) {
        int w = (int)strlen(sh->art[art_h]);
        if (w > art_w) art_w = w > 64 ? 64 : w;
    }
    art_px = 1.9f / (float)(art_w > art_h ? art_w : art_h);
    for (int j = 0; j < art_h; j++)
        for (int i = 0; i < art_w; i++) {
            char c = i < (int)strlen(sh->art[j]) ? sh->art[j][i] : '.';
            art_depth[j][i] = 0;
            for (const Pal *p = sh->pal; p->key; p++)
                if (p->key == c) art_depth[j][i] = p->depth, art_front[j][i] = p->front, art_back[j][i] = p->back;
        }
}

static float mask(int i, int j) {
    if (i < 0 || j < 0 || i >= art_w || j >= art_h) return 0;
    return art_depth[j][i] >= level_z ? 1.f : 0.f;
}

/* inside-ness of the current level: > 0 inside */
static float field(float x, float y) {
    if (tex) return (img_sample(x, y, NULL) - 0.5f) * img_px * 2.f;
    if (!cur->art) return cur->g(x, y);
    float px = x / art_px + art_w * 0.5f - 0.5f, py = art_h * 0.5f - y / art_px - 0.5f;
    int i = (int)floorf(px), j = (int)floorf(py);
    float fx = px - i, fy = py - j;
    float v = (mask(i, j) * (1 - fx) + mask(i + 1, j) * fx) * (1 - fy) + (mask(i, j + 1) * (1 - fx) + mask(i + 1, j + 1) * fx) * fy;
    return (v - 0.5f) * art_px;
}

static uint32_t colour(float x, float y, bool front) {
    if (tex) return 0; /* sampled per pixel instead */
    if (!cur->art) return cur->color(x, y, front);
    int i = (int)floorf(x / art_px + art_w * 0.5f), j = (int)floorf(art_h * 0.5f - y / art_px);
    /* nearest filled pixel at or above this level (edges sit between pixels) */
    uint32_t best = 0;
    float bd = 1e9f;
    for (int dj = -1; dj <= 1; dj++)
        for (int di = -1; di <= 1; di++) {
            int ii = i + di, jj = j + dj;
            if (ii < 0 || jj < 0 || ii >= art_w || jj >= art_h || art_depth[jj][ii] < level_z) continue;
            float cx = (ii + 0.5f - art_w * 0.5f) * art_px, cy = (art_h * 0.5f - jj - 0.5f) * art_px;
            float d = (cx - x) * (cx - x) + (cy - y) * (cy - y);
            if (d < bd) bd = d, best = front ? art_front[jj][ii] : art_back[jj][ii];
        }
    return best;
}

/* outward normal of the outline at (x, y) */
static void edge_normal(float x, float y, float *nx, float *ny) {
    const float e = tex ? img_px * 2.f : cur->art ? art_px * 0.45f : 0.003f;
    float gx = field(x + e, y) - field(x - e, y), gy = field(x, y + e) - field(x, y - e);
    float l = sqrtf(gx * gx + gy * gy);
    if (l < 1e-9f) gx = 1, l = 1;
    *nx = -gx / l, *ny = -gy / l;
}

/* one extruded layer: faces at z0 (back, if `back`) and z1 (front), walls between */
static void build_layer(float zb, float zf, bool back) {
    const int N = GRID + 1;
    static float G[GRID + 1][GRID + 1];
    const float step = 2 * EXTENT / GRID;
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) G[j][i] = field(-EXTENT + i * step, EXTENT - j * step);

    static const int CI[4] = {0, 1, 1, 0}, CJ[4] = {0, 0, 1, 1}; /* TL TR BR BL */
    for (int j = 0; j < GRID; j++)
        for (int i = 0; i < GRID; i++) {
            float px[8], py[8];
            bool cross[8];
            int n = 0;
            for (int k = 0; k < 4; k++) {
                int a = k, b = (k + 1) & 3;
                float ga = G[j + CJ[a]][i + CI[a]], gb = G[j + CJ[b]][i + CI[b]];
                float ax = -EXTENT + (i + CI[a]) * step, ay = EXTENT - (j + CJ[a]) * step;
                float bx = -EXTENT + (i + CI[b]) * step, by = EXTENT - (j + CJ[b]) * step;
                if (ga > 0) px[n] = ax, py[n] = ay, cross[n++] = false;
                if ((ga > 0) != (gb > 0)) {
                    float t = ga / (ga - gb);
                    px[n] = ax + t * (bx - ax), py[n] = ay + t * (by - ay), cross[n++] = true;
                }
            }
            if (n < 3) continue;
            int f[8], bk[8];
            for (int k = 0; k < n; k++) {
                f[k] = add_v(px[k], py[k], zf, 0, 0, 1, colour(px[k], py[k], true));
                if (back) bk[k] = add_v(px[k], py[k], zb, 0, 0, -1, colour(px[k], py[k], false));
            }
            for (int k = 1; k + 1 < n; k++) {
                add_t(f[0], f[k], f[k + 1]);
                if (back) add_t(bk[0], bk[k + 1], bk[k]);
            }
            for (int k = 0; k < n; k++) {
                int q = (k + 1) % n;
                if (!cross[k] || !cross[q]) continue;
                float n0x, n0y, n1x, n1y;
                edge_normal(px[k], py[k], &n0x, &n0y);
                edge_normal(px[q], py[q], &n1x, &n1y);
                int a = add_v(px[k], py[k], zf, n0x, n0y, 0, colour(px[k], py[k], true));
                int b = add_v(px[q], py[q], zf, n1x, n1y, 0, colour(px[q], py[q], true));
                int c = add_v(px[q], py[q], zb, n1x, n1y, 0, colour(px[q], py[q], back ? false : true));
                int d = add_v(px[k], py[k], zb, n0x, n0y, 0, colour(px[k], py[k], back ? false : true));
                add_t(a, b, c), add_t(a, c, d);
            }
        }
}

static void build_mesh(const Shape *sh) {
    nmv = nmt = 0;
    cur = sh;
    if (!sh->art) {
        level_z = 0;
        build_layer(-sh->thick, sh->thick, true);
    } else {
        art_load(sh);
        /* distinct depths, ascending: the lowest is a full slab, the rest are reliefs on the front */
        float lv[16];
        int nl = 0;
        for (const Pal *p = sh->pal; p->key && nl < 16; p++) {
            bool dup = false;
            for (int k = 0; k < nl; k++) dup |= lv[k] == p->depth;
            if (!dup) lv[nl++] = p->depth;
        }
        for (int a = 0; a < nl; a++)
            for (int b = a + 1; b < nl; b++)
                if (lv[b] < lv[a]) {
                    float t = lv[a];
                    lv[a] = lv[b], lv[b] = t;
                }
        for (int k = 0; k < nl; k++) {
            level_z = lv[k];
            float zf = lv[k] * sh->thick, zb = k ? lv[k - 1] * sh->thick : -lv[0] * sh->thick;
            build_layer(zb, zf, k == 0);
        }
    }
    mesh_shape = sh;
}

/* ---- rasteriser ------------------------------------------------------------ */

typedef struct {
    float sx, sy, sz; /* screen x, y; depth (bigger = closer) */
    float nx, ny, nz; /* camera-space normal */
    float r, g, b;
    float ox, oy;     /* object-space position, for texturing */
} PV;

static float *zbuf;
static float *cbuf; /* rgb per sample */
static PV *pv;
static int bw, bh, bcap, pvcap;

static const float LX = -0.5f, LY = 0.55f, LZ = 0.67f; /* key light, normalised below */
static float lx, ly, lz, hx, hy, hz;

static inline void shade(const PV *a, const PV *b, const PV *c, float w0, float w1, float w2, float *out) {
    float nx = a->nx * w0 + b->nx * w1 + c->nx * w2;
    float ny = a->ny * w0 + b->ny * w1 + c->ny * w2;
    float nz = a->nz * w0 + b->nz * w1 + c->nz * w2;
    float l = 1.f / sqrtf(nx * nx + ny * ny + nz * nz + 1e-12f);
    nx *= l, ny *= l, nz *= l;
    float r, g, bl;
    if (tex) {
        float rgb[3];
        img_sample(a->ox * w0 + b->ox * w1 + c->ox * w2, a->oy * w0 + b->oy * w1 + c->oy * w2, rgb);
        r = rgb[0], g = rgb[1], bl = rgb[2];
    } else {
        r = a->r * w0 + b->r * w1 + c->r * w2;
        g = a->g * w0 + b->g * w1 + c->g * w2;
        bl = a->b * w0 + b->b * w1 + c->b * w2;
    }
    float d = fmaxf(0.f, nx * lx + ny * ly + nz * lz);
    float s = fmaxf(0.f, nx * hx + ny * hy + nz * hz);
    s *= s, s *= s, s *= s, s *= s, s *= s; /* ^32 */
    float fill = 0.3f * fmaxf(0.f, -nx * 0.7f - ny * 0.1f + nz * 0.5f); /* soft fill from the right */
    float k = 0.3f + 0.75f * d + fill;
    out[0] = fminf(1.f, r * k + 0.45f * s);
    out[1] = fminf(1.f, g * k + 0.45f * s);
    out[2] = fminf(1.f, bl * k + 0.45f * s);
}

static void tri(const PV *a, const PV *b, const PV *c) {
    if (a->nz < -0.05f && b->nz < -0.05f && c->nz < -0.05f) return; /* facing away */
    float area = (b->sx - a->sx) * (c->sy - a->sy) - (b->sy - a->sy) * (c->sx - a->sx);
    if (fabsf(area) < 1e-9f) return;
    float inv = 1.f / area;
    int x0 = (int)fmaxf(0, floorf(fminf(a->sx, fminf(b->sx, c->sx))));
    int x1 = (int)fminf(bw - 1, ceilf(fmaxf(a->sx, fmaxf(b->sx, c->sx))));
    int y0 = (int)fmaxf(0, floorf(fminf(a->sy, fminf(b->sy, c->sy))));
    int y1 = (int)fminf(bh - 1, ceilf(fmaxf(a->sy, fmaxf(b->sy, c->sy))));
    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f;
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f;
            float w0 = ((b->sx - px) * (c->sy - py) - (b->sy - py) * (c->sx - px)) * inv;
            float w1 = ((c->sx - px) * (a->sy - py) - (c->sy - py) * (a->sx - px)) * inv;
            float w2 = 1.f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float z = a->sz * w0 + b->sz * w1 + c->sz * w2;
            int idx = y * bw + x;
            if (z <= zbuf[idx]) continue;
            zbuf[idx] = z;
            shade(a, b, c, w0, w1, w2, &cbuf[idx * 3]);
        }
    }
}

/* Render `name` rotated by `angle` into a w×h RGBA image (non-premultiplied,
 * transparent background), supersampled ss×ss. */
void logo_render(const char *name, float angle, int w, int h, int ss, uint8_t *rgba) {
    static char loaded[1024];
    const Shape *sh = find(name);
    if (!sh && strcmp(loaded, name)) {
        snprintf(loaded, sizeof loaded, "%s", name);
        tex = image_open(name);
        mesh_shape = NULL;
    }
    if (!sh) sh = tex ? &image_shape : find("generic");
    else tex = false;
    if (mesh_shape != sh) build_mesh(sh);
    if (lx == 0) {
        float l = sqrtf(LX * LX + LY * LY + LZ * LZ);
        lx = LX / l, ly = LY / l, lz = LZ / l;
        float hxx = lx, hyy = ly, hzz = lz + 1.f, hl = sqrtf(hxx * hxx + hyy * hyy + hzz * hzz);
        hx = hxx / hl, hy = hyy / hl, hz = hzz / hl;
    }

    bw = w * ss, bh = h * ss;
    if (bw * bh > bcap) {
        bcap = bw * bh;
        free(zbuf), free(cbuf);
        zbuf = malloc(sizeof(float) * (size_t)bcap);
        cbuf = malloc(sizeof(float) * 3 * (size_t)bcap);
    }
    for (int i = 0; i < bw * bh; i++) zbuf[i] = -1e9f;
    if (nmv > pvcap) {
        pvcap = nmv;
        free(pv);
        pv = malloc(sizeof(PV) * (size_t)pvcap);
    }

    float ca = cosf(angle), sa = sinf(angle);
    const float tilt = 0.16f, ct = cosf(tilt), st = sinf(tilt), dist = 5.f;
    float scale = 0.5f * (float)(bw < bh ? bw : bh) / 1.12f;
    float cx = bw * 0.5f, cy = bh * 0.5f;
    for (int i = 0; i < nmv; i++) {
        const MV *v = &mv[i];
        PV *p = &pv[i];
        /* spin about y, then tilt the camera down a touch */
        float x = v->x * ca + v->z * sa, z = -v->x * sa + v->z * ca, y = v->y;
        float y2 = y * ct - z * st, z2 = y * st + z * ct;
        float persp = dist / (dist - z2);
        p->sx = cx + x * persp * scale;
        p->sy = cy - y2 * persp * scale;
        p->sz = z2;
        float nx = v->nx * ca + v->nz * sa, nz = -v->nx * sa + v->nz * ca, ny = v->ny;
        p->nx = nx, p->ny = ny * ct - nz * st, p->nz = ny * st + nz * ct;
        p->r = v->r, p->g = v->g, p->b = v->b;
        p->ox = v->tx, p->oy = v->ty;
    }
    for (int i = 0; i < nmt; i += 3) tri(&pv[mt[i]], &pv[mt[i + 1]], &pv[mt[i + 2]]);

    /* downsample: average covered samples, alpha = coverage */
    const float inv = 1.f / (float)(ss * ss);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float r = 0, g = 0, b = 0;
            int n = 0;
            for (int sy = 0; sy < ss; sy++)
                for (int sx = 0; sx < ss; sx++) {
                    int idx = (y * ss + sy) * bw + x * ss + sx;
                    if (zbuf[idx] > -1e8f) {
                        r += cbuf[idx * 3], g += cbuf[idx * 3 + 1], b += cbuf[idx * 3 + 2];
                        n++;
                    }
                }
            uint8_t *o = &rgba[(y * w + x) * 4];
            if (!n) {
                o[0] = o[1] = o[2] = o[3] = 0;
                continue;
            }
            float k = 255.f / (float)n;
            o[0] = (uint8_t)(r * k + 0.5f), o[1] = (uint8_t)(g * k + 0.5f), o[2] = (uint8_t)(b * k + 0.5f);
            o[3] = (uint8_t)(n * inv * 255.f + 0.5f);
        }
}
