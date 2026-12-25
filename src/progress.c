/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Hasta donde se vio cada video. SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wctype.h>
#include "library.h"
#include "progress.h"

#define MAX_ITEMS 5000

static Progress *items;
static int count, cap;

unsigned long long progress_id(const wchar_t *path)
{
    unsigned long long h = 14695981039346656037ull;
    for (; *path; path++) h = (h ^ (unsigned long long)(*path == L'/' ? L'\\' : towlower(*path))) * 1099511628211ull;
    return h;
}

static Progress *find(unsigned long long id)
{
    for (int i = 0; i < count; i++) if (items[i].id == id) return &items[i];
    return NULL;
}

static Progress *add(void)
{
    if (count == MAX_ITEMS) {           /* se olvida lo mas antiguo */
        int old = 0;
        for (int i = 1; i < count; i++) if (items[i].when < items[old].when) old = i;
        return &items[old];
    }
    if (count == cap) {
        Progress *p = realloc(items, (cap + 256) * sizeof *p);
        if (!p) return NULL;
        items = p;
        cap += 256;
    }
    return &items[count++];
}

void progress_load(void)
{
    wchar_t file[MAX_PATH + 64];
    Progress p;
    data_path(L"progreso.txt", file, MAX_PATH + 64);
    FILE *f = _wfopen(file, L"rb");
    if (!f) return;
    while (fscanf(f, "%llx %lf %lf %lld", &p.id, &p.pos, &p.dur, &p.when) == 4) {
        Progress *q = p.dur > 0 && !find(p.id) ? add() : NULL;
        if (q) *q = p;
    }
    fclose(f);
}

/* Se escribe aparte y se cambia al final: un corte de luz no borra lo que habia. */
static void save(void)
{
    wchar_t file[MAX_PATH + 64], tmp[MAX_PATH + 64];
    data_path(L"progreso.txt", file, MAX_PATH + 64);
    data_path(L"progreso.tmp", tmp, MAX_PATH + 64);
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) return;
    int ok = 1;
    for (int i = 0; i < count; i++)
        ok &= fprintf(f, "%016llx %.1f %.1f %lld\n", items[i].id, items[i].pos, items[i].dur, items[i].when) > 0;
    ok &= !fclose(f);
    if (ok) MoveFileExW(tmp, file, MOVEFILE_REPLACE_EXISTING);
}

void progress_set(const wchar_t *path, double pos, double dur)
{
    if (!path[0] || dur <= 0 || pos < (dur < 600 ? dur * 0.05 : 30)) return;     /* solo se asomo */
    unsigned long long id = progress_id(path);
    Progress *p = find(id);
    if (!p && !(p = add())) return;
    *p = (Progress){ id, pos < dur ? pos : dur, dur, (long long)time(NULL) };
    save();
}

const Progress *progress_get(const wchar_t *path) { return find(progress_id(path)); }

int progress_seen(const Progress *p) { return p && p->pos >= p->dur * 0.92; }
