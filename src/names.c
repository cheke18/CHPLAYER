/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Deduce titulo, anio, temporada y episodio a partir del nombre del archivo.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "names.h"
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

#define CAP 512

static int digit(wchar_t c) { return c >= L'0' && c <= L'9'; }
static int word(wchar_t c) { return digit(c) || iswalpha(c) || c >= 0x80; }

static wchar_t lower(wchar_t c)
{
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) c += 32;
    if (c >= 0xE0 && c <= 0xE5) return L'a';
    if (c >= 0xE8 && c <= 0xEB) return L'e';
    if (c >= 0xEC && c <= 0xEF) return L'i';
    if (c >= 0xF2 && c <= 0xF6) return L'o';
    if (c >= 0xF9 && c <= 0xFC) return L'u';
    return c < 0x80 ? (wchar_t)towlower(c) : c;
}

/* Si s empieza por w (sin distinguir mayusculas ni acentos) devuelve su largo. */
static int starts(const wchar_t *s, const wchar_t *w)
{
    int i = 0;
    for (; w[i]; i++) if (lower(s[i]) != w[i]) return 0;
    return i;
}

static int number(const wchar_t *s, int max_digits, int *value)
{
    int n = 0, v = 0;
    while (digit(s[n])) { if (n == max_digits) return 0; v = v * 10 + (s[n++] - L'0'); }
    *value = v;
    return n;
}

static int boundary(const wchar_t *s, int i) { return i == 0 || !word(s[i - 1]); }

static int skip_sep(const wchar_t *s)
{
    int n = 0;
    while (s[n] == L' ' || s[n] == L'.' || s[n] == L'-' || s[n] == L'#') n++;
    return n;
}

static void clean(const wchar_t *in, wchar_t *out)
{
    int n = 0;
    for (int i = 0; in[i] && n < CAP - 1; i++) {
        wchar_t c = in[i];
        if (c == L'_' || (c == L'.' && in[i + 1] != L' ')) c = L' ';
        if (c == L' ' && n && out[n - 1] == L' ') continue;
        out[n++] = c;
    }
    out[n] = 0;
    /* "El-laberinto,del+fauno": sin espacios, esos signos son los separadores. */
    if (!wcschr(out, L' '))
        for (int i = 1; i < n; i++)
            if (wcschr(L"-,+;~", out[i]) && out[i + 1]) out[i] = L' ';
}

static void copy_trim(wchar_t *dst, int cap, const wchar_t *s, int from, int to)
{
    static const wchar_t *const junk = L" -([{|,;+~\x2013";
    while (from < to && wcschr(L" -)]}|,\x2013", s[from])) from++;
    while (to > from && wcschr(junk, s[to - 1])) to--;
    int n = to - from < cap - 1 ? to - from : cap - 1;
    if (n < 0) n = 0;
    wmemcpy(dst, s + from, n);
    dst[n] = 0;
}

/* Primera etiqueta tecnica; con "brackets" tambien vale cualquier corchete. */
static int find_mark(const wchar_t *s, int from, int brackets)
{
    static const wchar_t *const T[] = {
        L"4320p", L"2160p", L"1440p", L"1080p", L"1080i", L"720p", L"576p", L"480p", L"4k", L"8k", L"uhd",
        L"bluray", L"blu-ray", L"bdrip", L"brrip", L"bdremux", L"remux", L"webrip", L"web-rip", L"web-dl",
        L"web dl", L"webdl", L"hdtv", L"hdrip", L"dvdrip", L"dvdscr", L"microhd", L"x264", L"x265", L"h264",
        L"h265", L"h 264", L"h 265", L"hevc", L"xvid", L"divx", L"hdr", L"hdr10", L"10bit", L"aac", L"ac3",
        L"dts", L"castellano", L"latino", L"vose", L"amzn", L"nf web",
    };
    for (int i = from; s[i]; i++) {
        if (brackets && s[i] == L'[' && i > from) return i;
        if (!boundary(s, i)) continue;
        for (size_t k = 0; k < sizeof T / sizeof *T; k++) {
            int n = starts(s + i, T[k]);
            if (n && i > 0 && !word(s[i + n])) return i;
        }
    }
    return (int)wcslen(s);
}

static int find_tag(const wchar_t *s, int from) { return find_mark(s, from, 1); }

/* Ultimo anio suelto antes de "end", que no sea el comienzo del nombre. */
static int find_year(const wchar_t *s, int end, int *year)
{
    int pos = -1;
    for (int i = 1; i < end; i++) {
        int v, n;
        if (!boundary(s, i) || (n = number(s + i, 4, &v)) != 4 || word(s[i + 4])) continue;
        if (v >= 1900 && v <= 2035) { pos = i; *year = v; }
    }
    return pos;
}

static void find_quality(const wchar_t *s, wchar_t *out)
{
    static const wchar_t *const Q[][2] = {
        { L"4320p", L"8K" }, { L"8k", L"8K" }, { L"2160p", L"4K" }, { L"4k", L"4K" }, { L"uhd", L"4K" },
        { L"1440p", L"1440p" }, { L"1080p", L"1080p" }, { L"1080i", L"1080i" }, { L"720p", L"720p" },
        { L"576p", L"576p" }, { L"480p", L"480p" }, { L"dvdrip", L"SD" },
    };
    for (size_t k = 0; k < sizeof Q / sizeof *Q; k++)
        for (int i = 0; s[i]; i++) {
            int n = boundary(s, i) ? starts(s + i, Q[k][0]) : 0;
            if (n && !word(s[i + n])) { wcscpy(out, Q[k][1]); return; }
        }
}

/* Marca de temporada: "Temporada 2", "Season 2", "2a Temporada", "S02", "T2". */
static int find_season(const wchar_t *s, int *season)
{
    static const wchar_t *const W[] = { L"temporada", L"season", L"temp", L"s", L"t" };
    for (int i = 0; s[i]; i++) {
        int v, n;
        if (!boundary(s, i)) continue;
        for (int k = 0; k < 5; k++) {
            int m = starts(s + i, W[k]);
            if (!m) continue;
            if (k < 3) m += skip_sep(s + i + m);
            n = number(s + i + m, 2, &v);
            if (n && !word(s[i + m + n])) { *season = v; return i; }
        }
        n = number(s + i, 2, &v);
        if (n) {
            int m = i + n;
            while (s[m] && s[m] != L' ' && m < i + n + 2) m++;
            m += skip_sep(s + m);
            if (starts(s + m, L"temporada")) { *season = v; return i; }
        }
    }
    return -1;
}

static int find_episode(const wchar_t *s, int allow_words, int *season, int *episode, int *end)
{
    static const wchar_t *const W[] = { L"capitulo", L"episodio", L"episode", L"cap", L"ep" };
    for (int i = 0; s[i]; i++) {
        int a, b, n, m, p;
        if (!boundary(s, i)) continue;
        if (lower(s[i]) == L's' && (n = number(s + i + 1, 2, &a))) {
            p = i + 1 + n;
            p += skip_sep(s + p);
            if (lower(s[p]) == L'e' && (m = number(s + p + 1, 3, &b))) {
                *season = a; *episode = b; *end = p + 1 + m;
                return i;
            }
        }
        if ((n = number(s + i, 2, &a)) && lower(s[i + n]) == L'x' &&
            (m = number(s + i + n + 1, 3, &b)) >= 2 && !word(s[i + n + 1 + m])) {
            *season = a; *episode = b; *end = i + n + 1 + m;
            return i;
        }
        for (int k = 0; allow_words && k < 5; k++) {
            if (!(m = starts(s + i, W[k]))) continue;
            p = i + m + skip_sep(s + i + m);
            n = number(s + p, 4, &b);
            if (!n || word(s[p + n])) continue;
            if (k == 3 && n >= 3) { *season = b / 100; b %= 100; }   /* Cap.102 = 1x02 */
            *episode = b; *end = p + n;
            return i;
        }
    }
    return -1;
}

/* Quita del final de un titulo de serie el anio y la marca de temporada. */
static void finish_series(ParsedName *o)
{
    int v, y = 0, len = (int)wcslen(o->title), p = find_season(o->title, &v);
    if (p > 0) copy_trim(o->title, 200, o->title, 0, p);
    len = (int)wcslen(o->title);
    p = find_year(o->title, len, &y);
    if (p > 0 && p + 5 >= len) { o->year = y; copy_trim(o->title, 200, o->title, 0, p); }
}

void parse_name(const wchar_t *name, const wchar_t *parent, const wchar_t *grandparent, ParsedName *o)
{
    wchar_t s[CAP], dir[CAP], up[CAP];
    int season = -1, dir_season = -1, episode = 0, end = 0, year = 0;
    memset(o, 0, sizeof *o);
    clean(name, s);
    clean(parent, dir);
    clean(grandparent, up);
    if (s[0] == L'[') {                     /* [Grupo] Titulo */
        wchar_t *e = wcschr(s, L']');
        if (e && e[1] && e[1] != L'[') wmemmove(s, e + 1, wcslen(e + 1) + 1);
    }
    while (s[0] == L' ') wmemmove(s, s + 1, wcslen(s));

    find_quality(s, o->quality);
    if (!o->quality[0]) find_quality(dir, o->quality);
    int tag = find_tag(s, 0), ypos = find_year(s, find_mark(s, 0, 0), &year);
    int dpos = find_season(dir, &dir_season);
    int p = find_episode(s, ypos < 0 || dpos >= 0, &season, &episode, &end);
    if (p < 0 && dpos >= 0) {               /* "Temporada 1\01 - Piloto" */
        int n = number(s, 3, &episode);
        if (n && !word(s[n])) { p = 0; end = n; }
        else for (int i = 1; i < tag; i++) {
            n = boundary(s, i) ? number(s + i, 3, &episode) : 0;
            if (n && !word(s[i + n])) { p = i; end = i + n; break; }
        }
    }
    if (p >= 0) {
        o->is_series = 1;
        o->episode = episode;
        if (season < 0) {
            int v;
            season = dir_season >= 0 ? dir_season : find_season(s, &v) >= 0 ? v : 1;
        }
        o->season = season;
        copy_trim(o->title, 200, s, 0, p < tag ? p : tag);
        finish_series(o);
        int sv;
        if (!o->title[0] || find_season(o->title, &sv) == 0) {
            if (dpos > 0) copy_trim(o->title, 200, dir, 0, dpos);
            else if (dpos == 0 && up[0]) copy_trim(o->title, 200, up, 0, find_tag(up, 0));
            else if (dpos < 0 && dir[0]) copy_trim(o->title, 200, dir, 0, find_tag(dir, 0));
            finish_series(o);
        }
        if (!o->title[0]) wcscpy(o->title, L"Serie sin nombre");
        copy_trim(o->ep_title, 120, s, end, find_tag(s, end));
        return;
    }
    copy_trim(o->title, 200, s, 0, ypos > 0 && ypos < tag ? ypos : tag);
    o->year = ypos > 0 ? year : 0;
    if (!o->title[0]) copy_trim(o->title, 200, s, 0, (int)wcslen(s));
    if (!o->title[0]) wcsncpy(o->title, name, 199);

    /* "Coco (2017)\Coco.mkv" o "Coco (2017)\video.mkv": la carpeta completa los datos. */
    static const wchar_t *const VAGUE[] = { L"video", L"movie", L"pelicula", L"film", L"title00", L"title01", L"main" };
    wchar_t folder[200];
    int fy = 0, fpos = find_year(dir, find_mark(dir, 0, 0), &fy), vague = 0;
    if (o->year || fpos < 0) return;
    int ftag = find_tag(dir, 0);
    copy_trim(folder, 200, dir, 0, fpos < ftag ? fpos : ftag);
    for (size_t i = 0; i < sizeof VAGUE / sizeof *VAGUE; i++) {
        int n = starts(o->title, VAGUE[i]);
        vague |= n && !o->title[n];
    }
    if (folder[0] && (vague || same_title(folder, o->title))) {
        if (vague) wcscpy(o->title, folder);
        o->year = fy;
    }
}

/* ---------- Comparar titulos ---------- */

#define TOK 32

static int by_text(const void *a, const void *b) { return wcscmp(a, b); }

/* Titulo sin acentos, signos ni articulos. sorted: palabras en orden alfabetico. */
static void squash(const wchar_t *t, int sorted, int keep_articles, wchar_t *out)
{
    static const wchar_t *const SKIP[] = { L"el", L"la", L"los", L"las", L"the", L"a", L"an", L"un", L"una", L"y", L"and" };
    static const wchar_t *const ROMAN[][2] = { { L"ii", L"2" }, { L"iii", L"3" }, { L"iv", L"4" }, { L"vi", L"6" },
                                               { L"vii", L"7" }, { L"viii", L"8" }, { L"ix", L"9" } };
    wchar_t w[TOK][TOK];
    int n = 0, len = 0;
    for (int i = 0; ; i++) {
        if (t[i] && word(t[i]) && t[i] != 0x2013 && t[i] != 0x2019 && t[i] != 0xB7) {
            if (len < TOK - 1) w[n][len++] = lower(t[i]);
            continue;
        }
        if (len && t[i] != L'\'' && t[i] != 0x2019) {
            int skip = 0;
            w[n][len] = 0;
            for (size_t k = 0; !keep_articles && k < sizeof SKIP / sizeof *SKIP; k++) skip |= !wcscmp(w[n], SKIP[k]);
            for (size_t k = 0; k < sizeof ROMAN / sizeof *ROMAN; k++)
                if (!wcscmp(w[n], ROMAN[k][0])) wcscpy(w[n], ROMAN[k][1]);
            n += !skip;
            len = 0;
            if (n == TOK) break;
        }
        if (!t[i]) break;
    }
    if (!n && !keep_articles) { squash(t, sorted, 1, out); return; }
    if (sorted) qsort(w, n, sizeof w[0], by_text);
    out[0] = 0;
    for (int i = 0; i < n && wcslen(out) + TOK < CAP; i++) wcscat(out, w[i]);
}

static int distance(const wchar_t *a, const wchar_t *b, int limit)
{
    int n = (int)wcslen(b), row[CAP];
    if (abs((int)wcslen(a) - n) > limit) return limit + 1;
    for (int j = 0; j <= n; j++) row[j] = j;
    for (int i = 0; a[i]; i++) {
        int diag = row[0]++;
        for (int j = 0; j < n; j++) {
            int c = diag + (a[i] != b[j]);
            diag = row[j + 1];
            if (diag + 1 < c) c = diag + 1;
            if (row[j] + 1 < c) c = row[j] + 1;
            row[j + 1] = c;
        }
    }
    return row[n];
}

/* "Rocky 2" y "Rocky 3" solo se diferencian en una letra, pero no son la misma. */
static int same_digits(const wchar_t *a, const wchar_t *b)
{
    for (;;) {
        while (*a && !digit(*a)) a++;
        while (*b && !digit(*b)) b++;
        if (*a != *b) return 0;
        if (!*a) return 1;
        a++; b++;
    }
}

int same_title(const wchar_t *a, const wchar_t *b)
{
    wchar_t x[CAP], y[CAP];
    squash(a, 0, 0, x);
    squash(b, 0, 0, y);
    if (!x[0] || !y[0]) return 0;
    if (!wcscmp(x, y)) return 1;
    int limit = (int)(wcslen(x) < wcslen(y) ? wcslen(x) : wcslen(y)) / 10;
    if (limit && same_digits(x, y) && distance(x, y, limit) <= limit) return 1;
    squash(a, 1, 0, x);
    squash(b, 1, 0, y);
    return !wcscmp(x, y);
}

/* ---------- Subtitulos ---------- */

static const char *language(const wchar_t *t)       /* NULL: no lo es; "": marca sin idioma */
{
    static const struct { const wchar_t *w; const char *l; } T[] = {
        { L"es", "es" }, { L"spa", "es" }, { L"esp", "es" }, { L"spanish", "es" }, { L"espanol", "es" },
        { L"castellano", "es" }, { L"latino", "es" }, { L"lat", "es" }, { L"en", "en" }, { L"eng", "en" },
        { L"english", "en" }, { L"ingles", "en" }, { L"fr", "fr" }, { L"fre", "fr" }, { L"fra", "fr" },
        { L"french", "fr" }, { L"frances", "fr" }, { L"de", "de" }, { L"ger", "de" }, { L"deu", "de" },
        { L"german", "de" }, { L"aleman", "de" }, { L"it", "it" }, { L"ita", "it" }, { L"italian", "it" },
        { L"italiano", "it" }, { L"pt", "pt" }, { L"por", "pt" }, { L"br", "pt" }, { L"portuguese", "pt" },
        { L"portugues", "pt" }, { L"ja", "ja" }, { L"jpn", "ja" }, { L"japanese", "ja" }, { L"japones", "ja" },
        { L"ko", "ko" }, { L"kor", "ko" }, { L"zh", "zh" }, { L"chi", "zh" }, { L"ru", "ru" }, { L"rus", "ru" },
        { L"forced", "" }, { L"forzado", "" }, { L"forzados", "" }, { L"sdh", "" }, { L"cc", "" }, { L"hi", "" },
        { L"full", "" }, { L"completo", "" }, { L"completos", "" }, { L"sub", "" }, { L"subs", "" },
        { L"subtitulo", "" }, { L"subtitulos", "" }, { L"subtitles", "" }, { L"419", "" }, { L"mx", "" },
        { L"utf8", "" }, { L"default", "" },
    };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        int n = starts(t, T[i].w);
        if (n && !t[n]) return T[i].l;
    }
    return NULL;
}

/* Quita del final hasta "max" marcas de idioma ("Coco.es.forced" -> "Coco") y dice cuantas
 * quito. Puede dejarlo vacio. */
static int strip_language(wchar_t *s, int max, char lang[4])
{
    lang[0] = 0;
    for (int done = 0; ; done++) {
        if (done == max) return done;
        int e = (int)wcslen(s), b;
        while (e && !word(s[e - 1])) e--;
        for (b = e; b && word(s[b - 1]); b--) {}
        wchar_t t[32];
        if (e == b || e - b > 31) return done;
        wmemcpy(t, s + b, e - b);
        t[e - b] = 0;
        const char *l = language(t);
        if (!l) return done;
        if (l[0]) strcpy(lang, l);
        s[b] = 0;
    }
}

int is_subs_folder(const wchar_t *name)
{
    wchar_t s[CAP];
    char lang[4];
    clean(name, s);
    strip_language(s, CAP, lang);
    for (int i = 0; s[i]; i++) if (word(s[i])) return 0;
    return 1;
}

static int fits(const ParsedName *v, const wchar_t *sub, const wchar_t *dir, int mine)
{
    ParsedName s;
    parse_name(sub, dir, L"", &s);
    if (v->is_series != s.is_series) return 0;
    if (v->is_series) {
        if (v->season != s.season || v->episode != s.episode) return 0;
        /* "S01E02.srt" no dice la serie: solo vale si esta en la carpeta del video. */
        return same_title(v->title, s.title) || (mine && !wcscmp(s.title, L"Serie sin nombre"));
    }
    return same_title(v->title, s.title) && (!v->year || !s.year || v->year == s.year);
}

int sub_matches(const ParsedName *v, const wchar_t *sub, const wchar_t *dir, int mine, char lang[4])
{
    wchar_t s[CAP];
    ParsedName p;
    int left = 0;
    clean(sub, s);
    int marks = strip_language(s, CAP, lang);
    if (!lang[0]) {                     /* "Spanish\Coco.srt" */
        wchar_t d[CAP];
        clean(dir, d);
        strip_language(d, CAP, lang);
        for (int i = 0; d[i]; i++) if (word(d[i])) { lang[0] = 0; break; }
    }
    const wchar_t *from = is_subs_folder(dir) ? L"" : dir;
    if (fits(v, s, from, mine)) return 1;
    /* Un titulo puede parecer un idioma ("It.es"): probar quitando menos marcas. */
    for (int k = marks - 1; k >= 0; k--) {
        wchar_t t[CAP];
        char l[4];
        clean(sub, t);
        strip_language(t, k, l);
        if (fits(v, t, from, mine)) { strcpy(lang, l); return 1; }
    }
    if (!mine) return 0;
    /* Carpeta de un solo video: "Spanish.srt" o "2_English.srt" tambien son suyos. */
    for (int i = 0; s[i]; i++) left |= word(s[i]) && !digit(s[i]);
    if (!left) return 1;
    parse_name(s, L"", L"", &p);
    return !v->is_series && !p.is_series && !p.year;
}
