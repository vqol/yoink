/* Tiny cache for slow, rarely-changing values.
 * File format, one entry per line:  id \t key \t pct \t value \n
 * Each entry is valid only while its key (boot id, mtimes, ...) matches. */
#include "yoink.h"

#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define mkdir_p(p) _mkdir(p)
#else
#include <unistd.h>
#define mkdir_p(p) mkdir(p, 0755)
#endif

#define CACHE_MAX 64

typedef struct {
    char id[24];
    char key[160];
    Val v;
} Entry;

static Entry entries[CACHE_MAX];
static int count;
static bool dirty;

void cache_load(void) {
    const char *path = cache_path();
    if (!path) return;
    static char buf[32768];
    if (read_file(path, buf, sizeof buf) <= 0) return;
    char *line = buf;
    while (*line && count < CACHE_MAX) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *f[4] = {line, 0, 0, 0};
        for (int i = 1; i < 4; i++) {
            char *t = f[i - 1] ? strchr(f[i - 1], '\t') : NULL;
            if (!t) break;
            *t = 0;
            f[i] = t + 1;
        }
        if (f[3]) {
            Entry *e = &entries[count++];
            snprintf(e->id, sizeof e->id, "%s", f[0]);
            snprintf(e->key, sizeof e->key, "%s", f[1]);
            e->v.pct = atoi(f[2]);
            e->v.inverse = false;
            snprintf(e->v.s, sizeof e->v.s, "%s", f[3]);
        }
        if (!nl) break;
        line = nl + 1;
    }
}

bool cache_get(const char *id, const char *key, Val *v) {
    for (int i = 0; i < count; i++)
        if (!strcmp(entries[i].id, id)) {
            if (strcmp(entries[i].key, key)) return false;
            *v = entries[i].v;
            return true;
        }
    return false;
}

void cache_put(const char *id, const char *key, const Val *v) {
    if (strchr(v->s, '\t') || strchr(v->s, '\n')) return;
    Entry *e = NULL;
    for (int i = 0; i < count; i++)
        if (!strcmp(entries[i].id, id)) e = &entries[i];
    if (!e) {
        if (count >= CACHE_MAX) return;
        e = &entries[count++];
    }
    snprintf(e->id, sizeof e->id, "%s", id);
    snprintf(e->key, sizeof e->key, "%s", key);
    e->v = *v;
    dirty = true;
}

void cache_save(void) {
    if (!dirty) return;
    const char *path = cache_path();
    if (!path) return;
    /* create parent dirs */
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    for (char *p = dir + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char c = *p;
            *p = 0;
            mkdir_p(dir);
            *p = c;
        }
    }
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    for (int i = 0; i < count; i++)
        fprintf(f, "%s\t%s\t%d\t%s\n", entries[i].id, entries[i].key, entries[i].v.pct, entries[i].v.s);
    fclose(f);
#ifdef _WIN32
    remove(path);
#endif
    rename(tmp, path);
}
