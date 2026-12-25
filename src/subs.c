/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Enlaza subtitulos locales con su video aunque los nombres no coincidan.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "names.h"
#include "subs.h"

typedef struct {
    ParsedName video;
    wchar_t base[MAX_PATH];
    int alone;                  /* es el unico video de su carpeta */
    SubFile *out;
    int n, cap, budget;
} Search;

static wchar_t *join(const wchar_t *dir, const wchar_t *name)
{
    size_t a = wcslen(dir), b = wcslen(name);
    wchar_t *p = malloc((a + b + 2) * sizeof *p);
    if (!p) return NULL;
    wmemcpy(p, dir, a);
    if (a && dir[a - 1] != L'\\') p[a++] = L'\\';
    wmemcpy(p + a, name, b + 1);
    return p;
}

static int ext_in(const wchar_t *name, const wchar_t *const *list)
{
    const wchar_t *dot = wcsrchr(name, L'.');
    for (; dot && *list; list++) if (!_wcsicmp(dot, *list)) return 1;
    return 0;
}

static int is_sub(const wchar_t *n)
{
    static const wchar_t *const E[] = { L".srt", L".ass", L".ssa", L".vtt", L".idx", L".sub", L".sup", L".smi", NULL };
    return ext_in(n, E);
}

static int is_video(const wchar_t *n)
{
    static const wchar_t *const E[] = { L".mkv", L".mp4", L".m4v", L".avi", L".mov", L".webm", L".wmv", L".flv",
        L".mpg", L".mpeg", L".ts", L".m2ts", L".mts", L".ogv", L".ogm", L".3gp", L".rmvb", L".divx", NULL };
    return ext_in(n, E);
}

/* mine: la carpeta ya pertenece solo a este video. */
static void visit(Search *s, const wchar_t *dir, const wchar_t *dirname, int depth, int recurse, int mine)
{
    WIN32_FIND_DATAW d;
    wchar_t *pat = join(dir, L"*");
    HANDLE f = pat ? FindFirstFileW(pat, &d) : INVALID_HANDLE_VALUE;
    free(pat);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (d.cFileName[0] == L'.' || --s->budget < 0) continue;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            int subs = is_subs_folder(d.cFileName);
            if (depth < 3 && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (recurse || subs)) {
                wchar_t *p = join(dir, d.cFileName);
                int own = !_wcsicmp(d.cFileName, s->base) || (subs && mine);
                if (p) visit(s, p, d.cFileName, depth + 1, 1, own);
                free(p);
            }
            continue;
        }
        if (!is_sub(d.cFileName) || s->n == s->cap) continue;
        wchar_t name[MAX_PATH];
        char lang[4];
        lstrcpynW(name, d.cFileName, MAX_PATH);
        *wcsrchr(name, L'.') = 0;
        if (!_wcsicmp(wcsrchr(d.cFileName, L'.'), L".sub")) {   /* pareja .idx/.sub: basta el .idx */
            wchar_t idx[MAX_PATH + 8];
            wcscpy(idx, name);
            wcscat(idx, L".idx");
            wchar_t *p = join(dir, idx);
            int pair = p && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
            free(p);
            if (pair) continue;
        }
        if (!sub_matches(&s->video, name, dirname, mine, lang)) continue;
        wchar_t *p = join(dir, d.cFileName);
        if (!p) continue;
        s->out[s->n].path = p;
        memcpy(s->out[s->n++].lang, lang, 4);
    } while (FindNextFileW(f, &d));
    FindClose(f);
}

static int count_videos(const wchar_t *dir)
{
    WIN32_FIND_DATAW d;
    wchar_t *pat = join(dir, L"*");
    HANDLE f = pat ? FindFirstFileW(pat, &d) : INVALID_HANDLE_VALUE;
    int n = 0;
    free(pat);
    if (f == INVALID_HANDLE_VALUE) return 0;
    do n += !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && is_video(d.cFileName);
    while (n < 2 && FindNextFileW(f, &d));
    FindClose(f);
    return n;
}

static int rank(const SubFile *s)       /* espanol, sin idioma, ingles, otros */
{
    return !strcmp(s->lang, "es") ? 0 : !s->lang[0] ? 1 : !strcmp(s->lang, "en") ? 2 : 3;
}

static int by_rank(const void *a, const void *b)
{
    int c = rank(a) - rank(b);
    return c ? c : _wcsicmp(((const SubFile *)a)->path, ((const SubFile *)b)->path);
}

int find_subs(const wchar_t *video, const wchar_t *subs_dir, SubFile *out, int cap)
{
    Search s = { .out = out, .cap = cap, .budget = 20000 };
    wchar_t *dir = _wcsdup(video), *up = NULL, *slash, *dot;
    const wchar_t *parent = L"", *grand = L"";
    if (!dir || !(slash = wcsrchr(dir, L'\\'))) { free(dir); return 0; }
    lstrcpynW(s.base, slash + 1, MAX_PATH);
    if ((dot = wcsrchr(s.base, L'.'))) *dot = 0;
    *slash = 0;
    if ((up = _wcsdup(dir)) && (slash = wcsrchr(up, L'\\'))) {
        parent = slash + 1;
        *slash = 0;
        if ((slash = wcsrchr(up, L'\\'))) grand = slash + 1;
    }
    parse_name(s.base, parent, grand, &s.video);
    s.alone = count_videos(dir) == 1;
    visit(&s, dir, parent, 0, 0, s.alone);
    size_t n = subs_dir ? wcslen(subs_dir) : 0;
    if (n && _wcsicmp(subs_dir, dir)) visit(&s, subs_dir, L"", 0, 1, 0);
    free(up);
    free(dir);
    /* La carpeta elegida puede estar dentro de la del video: quitar repetidos. */
    qsort(out, s.n, sizeof *out, by_rank);
    int k = 0;
    for (int i = 0; i < s.n; i++) {
        if (k && !_wcsicmp(out[k - 1].path, out[i].path)) free(out[i].path);
        else out[k++] = out[i];
    }
    return k;
}
