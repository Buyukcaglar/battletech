// SPDX-License-Identifier: GPL-3.0-or-later
/* state.c - see state.h. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "state.h"

enum { BUFFER = 1 << 16, PART = 4096 };
struct State {
    FILE *f;
    bool saving, bad;
    uint32_t sum;
    size_t at, have;                             /* in the buffer */
};
static uint8_t buffer[BUFFER];                   /* the file goes through it, and its sum is made of whole ones */
typedef struct { char magic[8], game[16]; uint32_t kind, layout; int64_t time; } Head;     /* the time: a PS Vita's file dates are of no use */

static uint32_t sum(uint32_t h, size_t n)
{
    size_t i;
    uint32_t v;
    for (i = 0; i + 4 <= n; i += 4) { memcpy(&v, buffer + i, 4); h = (h ^ v) * 16777619u; h ^= h >> 15; }
    for (; i < n; i++) h = (h ^ buffer[i]) * 16777619u;
    return h;
}

static void flush(State *s)
{
    s->sum = sum(s->sum, s->at);
    if (fwrite(buffer, 1, s->at, s->f) != s->at) s->bad = true;
    s->at = 0;
}

bool state_saving(const State *s) { return s->saving; }

void state_io(State *s, void *p, size_t n)
{
    uint8_t *b = p;
    while (n && !s->bad) {
        size_t k;
        if (!s->saving && s->at == s->have) {
            s->have = fread(buffer, 1, BUFFER, s->f);
            s->at = 0;
            if (!s->have) { s->bad = true; return; }
        }
        k = (s->saving ? BUFFER : s->have) - s->at;
        if (k > n) k = n;
        if (s->saving) memcpy(buffer + s->at, b, k); else memcpy(b, buffer + s->at, k);
        s->at += k; b += k; n -= k;
        if (s->saving && s->at == BUFFER) flush(s);
    }
}

void state_mem(State *s, void *p, size_t n)
{
    static const uint8_t none[PART];
    uint8_t *b = p;
    while (n) {
        const size_t k = n < PART ? n : PART;
        uint8_t full = s->saving && memcmp(b, none, k) != 0;
        STATE(s, full);
        if (full) state_io(s, b, k);
        else if (!s->saving) memset(b, 0, k);
        b += k; n -= k;
    }
}

static Head head(const char *game, uint32_t layout)
{
    Head h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, "STRIKEQ1", 8);
    strncpy(h.game, game, sizeof h.game - 1);
    h.kind = (uint32_t)(sizeof(void *) << 8 | sizeof(long));
    h.layout = layout;
    return h;
}

const char *state_save(const char *path, const char *game, uint32_t layout, void (*parts)(State *))
{
    char fresh[1300];
    Head h = head(game, layout);
    State s = {NULL, true, false, 2166136261u, 0, 0};
    h.time = (int64_t)time(NULL);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    if (!(s.f = fopen(fresh, "wb"))) return "The file cannot be written.";
    STATE(&s, h);
    parts(&s);
    flush(&s);
    if (fwrite(&s.sum, 4, 1, s.f) != 1) s.bad = true;
    if (fclose(s.f)) s.bad = true;
    if (s.bad) { remove(fresh); return "The file cannot be written. Is there room for it?"; }
    remove(path);                                /* only now, with the new one complete */
    return rename(fresh, path) ? "The file cannot be written." : NULL;
}

static const char *check(FILE *f, const char *game, uint32_t layout)
{
    static const char damaged[] = "The file is damaged.";
    const Head want = head(game, layout);
    Head h;
    uint32_t got = 2166136261u, last;
    long left;
    if (fseek(f, 0, SEEK_END) || (left = ftell(f) - 4) < (long)sizeof h) return damaged;
    rewind(f);
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, want.magic, sizeof h.magic)) return damaged;
    if (memcmp(h.game, want.game, sizeof h.game)) return "It is from another game.";
    if (h.kind != want.kind) return "It is from another system.";
    if (h.layout != want.layout) return "It is from another version of this program.";
    rewind(f);
    while (left) {
        const size_t k = left < BUFFER ? (size_t)left : BUFFER;
        if (fread(buffer, 1, k, f) != k) return damaged;
        got = sum(got, k);
        left -= (long)k;
    }
    if (fread(&last, 4, 1, f) != 1 || last != got) return damaged;
    rewind(f);
    return NULL;
}

const char *state_load(const char *path, const char *game, uint32_t layout, void (*parts)(State *))
{
    State s = {NULL, false, false, 0, 0, 0};
    const char *wrong;
    Head h;
    if (!(s.f = fopen(path, "rb"))) return "Nothing was saved there yet.";
    wrong = check(s.f, game, layout);
    if (!wrong) {
        STATE(&s, h);
        parts(&s);
        if (s.bad) wrong = "The file could not be read to its end.";
    }
    fclose(s.f);
    return wrong;
}

int64_t state_time(const char *path)
{
    Head h;
    FILE *f = fopen(path, "rb");
    const Head want = head("", 0);
    const bool ok = f && fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, want.magic, sizeof h.magic);
    if (f) fclose(f);
    return ok ? h.time : 0;
}
