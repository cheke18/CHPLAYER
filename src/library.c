/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Biblioteca: carpeta maestra, busqueda de videos y visor de portadas.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Un hilo de trabajo recorre la carpeta y prepara miniaturas con un libmpv
 * propio, sin ventana. Entrega al hilo de la interfaz una lista ya terminada
 * que nadie modifica; las miniaturas pasan por archivos en la cache. */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <mpv/client.h>
#include "library.h"
#include "names.h"
#include "images.h"
#include "browser.h"
#include "progress.h"
#include "ui.h"

#define PATH_CAP   32768
#define WM_SCANNED (WM_APP + 10)
#define WM_PROBED  (WM_APP + 11)
#define CACHE_MAX  160
#define META_VER   2            /* al subirlo se rehacen las miniaturas */
#define MAX_ROOTS  6
#define TMDB_MOVIE L"https://www.themoviedb.org/search/movie?query="
#define TMDB_TV    L"https://www.themoviedb.org/search/tv?query="
#define SPONSOR_URL L"https://github.com/sponsors/cheke18"
/* En la ruta y no tras "?": el control de navegador del sitio descarta lo segundo. */
#define SUBS_URL   L"https://www.opensubtitles.org/es/search2/sublanguageid-all/moviename-"

typedef struct {
    wchar_t *path, *poster, *series_poster;
    uint64_t key, poster_key, series_key;
    int cloud;              /* solo en la nube: no se analiza para no descargarlo */
    ParsedName n;
} Entry;

typedef struct {
    LONG refs;
    int missing, count, cap;     /* missing: carpetas que no se pudieron abrir */
    Entry *e;
} Scan;

typedef struct { int first, count; } Card;

typedef struct {
    uint64_t key;
    int kind;
    HBITMAP bmp;
    int has_meta, w, h, hdr, channels;
    double duration;
    DWORD used;
} Image;

enum { I_META, I_POSTER, I_WIDE, I_THUMB };         /* datos, o imagen en uno de sus tamanos */

enum { V_HOME, V_MOVIES, V_ALL_SERIES, V_SEARCH, V_SERIES };
enum { K_NONE, K_SEARCH, K_OPEN, K_REFRESH, K_FOLDER, K_BACK, K_HERO, K_MOVIE, K_SERIES, K_SEASON, K_EPISODE,
       K_ALL_MOVIES, K_ALL_SERIES, K_ARROW, K_THUMB, K_SETUP, K_SUPPORT, K_CARD };
enum { D_BODY, D_CLOSE, D_OPEN };           /* tarjeta de apoyo */
enum { S_BODY = -1, S_ADD, S_DONE, S_COVERS, S_SUBS, S_BROWSER, S_REMOVE };     /* pantalla de carpetas */

/* Algo que se puede pulsar. id: tarjeta (pelicula, serie), video (destacado, episodio), temporada... */
typedef struct { int kind, id; } Ref;
typedef struct { Ref ref; RECT r; } Item;           /* r: en la pagina, sin desplazar */
typedef struct { int view, scroll, hscroll; Ref sel; } Back;
static const Ref NONE = { K_NONE, 0 };

static struct {
    HWND wnd;
    HINSTANCE inst;
    library_play_fn play;
    /* interfaz */
    Scan *scan;
    Card *cards;
    int ncards, nmovies, scanning, setup;
    int view, scroll, hscroll, total;       /* total: alto de la pagina */
    Ref sel, hover;
    Item *items;
    int nitems, items_cap;
    Back back[4];
    int depth;
    int hero, hero_started;                 /* video destacado */
    int row_y, row_w, movies_y, series_y;
    wchar_t series[200], query[100];
    int season, next_ep, next_started;
    HWND edit;
    WNDPROC edit_base;
    RECT search_box;
    int support;                            /* tarjeta de apoyo a la vista */
    int drag, drag_y;                       /* barra de desplazamiento */
    HDC measure;
    Image cache[CACHE_MAX];
    IWICImagingFactory *wic;
    /* compartido con el hilo de trabajo */
    CRITICAL_SECTION lock;
    wchar_t *roots[MAX_ROOTS];      /* solo la interfaz las cambia */
    int nroots;
    wchar_t *covers, *subs;         /* carpetas opcionales; NULL = junto al video */
    wchar_t *browser;               /* NULL = preguntar */
    HANDLE thread, ev_quit, ev_cmd, ev_run;
} L;

/* ---------- Datos en disco ---------- */

void data_path(const wchar_t *sub, wchar_t *out, int cap)
{
    wchar_t base[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base))) wcscpy(base, L".");
    _snwprintf(out, cap, L"%ls\\CHPLAYER%ls%ls", base, sub[0] ? L"\\" : L"", sub);
    out[cap - 1] = 0;
}

/* biblioteca.txt, en UTF-8: una carpeta por linea, y "portadas=", "subtitulos=" o "navegador=". */
static void load_roots(void)
{
    wchar_t file[MAX_PATH + 64];
    data_path(L"biblioteca.txt", file, MAX_PATH + 64);
    FILE *f = _wfopen(file, L"rb");
    char *line = malloc(PATH_CAP * 3);
    wchar_t *w = malloc(PATH_CAP * sizeof *w);
    while (f && line && w && fgets(line, PATH_CAP * 3, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || !MultiByteToWideChar(CP_UTF8, 0, line, -1, w, PATH_CAP)) continue;
        if (!wcsncmp(w, L"portadas=", 9)) { free(L.covers); L.covers = _wcsdup(w + 9); }
        else if (!wcsncmp(w, L"subtitulos=", 11)) { free(L.subs); L.subs = _wcsdup(w + 11); }
        else if (!wcsncmp(w, L"navegador=", 10)) { free(L.browser); L.browser = _wcsdup(w + 10); }
        else if (L.nroots < MAX_ROOTS && (L.roots[L.nroots] = _wcsdup(w))) L.nroots++;
    }
    if (f) fclose(f);
    free(line);
    free(w);
}

static int save_roots(void)
{
    wchar_t file[MAX_PATH + 64];
    data_path(L"biblioteca.txt", file, MAX_PATH + 64);
    FILE *f = _wfopen(file, L"wb");
    int ok = f != NULL;
    for (int i = 0; f && i < L.nroots; i++) {
        char *u = to_utf8(L.roots[i]);
        if (!u || fprintf(f, "%s\n", u) < 0) ok = 0;
        free(u);
    }
    const struct { const char *key; const wchar_t *value; } opt[] = {
        { "portadas", L.covers }, { "subtitulos", L.subs }, { "navegador", L.browser } };
    for (int i = 0; f && i < 3; i++) {
        char *u = opt[i].value ? to_utf8(opt[i].value) : NULL;
        if (opt[i].value && (!u || fprintf(f, "%s=%s\n", opt[i].key, u) < 0)) ok = 0;
        free(u);
    }
    if (f && fclose(f)) ok = 0;
    return ok;
}

static uint64_t hash(const wchar_t *path, uint64_t size, uint64_t mtime)
{
    uint64_t h = 14695981039346656037ull;
    for (; *path; path++) h = (h ^ (uint64_t)towlower(*path)) * 1099511628211ull;
    h = (h ^ size) * 1099511628211ull;
    return (h ^ mtime) * 1099511628211ull;
}

static void cache_file(uint64_t key, const wchar_t *ext, wchar_t *out, int cap)
{
    wchar_t sub[64];
    _snwprintf(sub, 64, L"miniaturas\\%016llx.%ls", (unsigned long long)key, ext);
    data_path(sub, out, cap);
}

static int file_exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

/* ---------- Busqueda (hilo de trabajo) ---------- */

static void scan_release(Scan *s)
{
    if (!s || InterlockedDecrement(&s->refs)) return;
    for (int i = 0; i < s->count; i++) {
        free(s->e[i].path);
        free(s->e[i].poster);
        free(s->e[i].series_poster);
    }
    free(s->e);
    free(s);
}

static int has_ext(const wchar_t *name, const wchar_t *list)
{
    const wchar_t *dot = wcsrchr(name, L'.');
    wchar_t ext[16];
    if (!dot || wcslen(dot) > 12) return 0;
    _snwprintf(ext, 16, L"%ls;", dot);
    ext[15] = 0;
    return StrStrIW(list, ext) != NULL;
}

static int is_video(const wchar_t *n)
{
    return has_ext(n, L".mkv;.mp4;.m4v;.avi;.mov;.webm;.wmv;.flv;.f4v;.mpg;.mpeg;.ts;.m2ts;.mts;.ogv;.ogm;"
                      L".3gp;.rm;.rmvb;.asf;.divx;.mxf;.vob;.mk3d;");
}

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

static uint64_t find_key(const wchar_t *path, const WIN32_FIND_DATAW *d)
{
    return hash(path, (uint64_t)d->nFileSizeHigh << 32 | d->nFileSizeLow,
                (uint64_t)d->ftLastWriteTime.dwHighDateTime << 32 | d->ftLastWriteTime.dwLowDateTime);
}

static int image_key(const wchar_t *path, uint64_t *key)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a) ||
        (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    *key = hash(path, a.nFileSizeLow, (uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 |
                                      a.ftLastWriteTime.dwLowDateTime);
    return 1;
}

/* Portada guardada junto al video: devuelve su ruta y su clave. */
static wchar_t *find_poster(const wchar_t *dir, const wchar_t *base, uint64_t *key)
{
    static const wchar_t *const N[] = { L"poster", L"folder", L"cover", L"portada" };
    static const wchar_t *const E[] = { L".jpg", L".png", L".jpeg", L".webp" };
    int names = base ? 2 : 4;
    for (int i = 0; i < names * 4; i++) {
        wchar_t name[MAX_PATH + 32];
        if (base) _snwprintf(name, MAX_PATH + 32, L"%ls%ls%ls", base, i / 4 ? L"" : L"-poster", E[i % 4]);
        else _snwprintf(name, MAX_PATH + 32, L"%ls%ls", N[i / 4], E[i % 4]);
        name[MAX_PATH + 31] = 0;
        wchar_t *p = join(dir, name);
        if (p && image_key(p, key)) return p;
        free(p);
    }
    return NULL;
}

/* Copia propia de la portada que el usuario eligio a mano para un titulo. */
static void chosen_cover(const ParsedName *n, wchar_t *out, int cap)
{
    wchar_t sub[64];
    uint64_t h = hash(n->title, (uint64_t)n->is_series, n->is_series ? 0 : (uint64_t)n->year);
    _snwprintf(sub, 64, L"portadas\\%016llx.img", (unsigned long long)h);
    data_path(sub, out, cap);
}

typedef struct {
    int count, cap;
    struct { wchar_t *path; ParsedName n; } *c;
} Covers;

/* Imagenes de la carpeta de portadas; se comparan por titulo, como los subtitulos. */
static void covers_load(Covers *v, const wchar_t *dir)
{
    WIN32_FIND_DATAW d;
    wchar_t *pat = join(dir, L"*");
    HANDLE f = pat ? FindFirstFileW(pat, &d) : INVALID_HANDLE_VALUE;
    free(pat);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !has_ext(d.cFileName, L".jpg;.jpeg;.png;.webp;")) continue;
        if (v->count == v->cap) {
            void *p = realloc(v->c, (v->cap + 256) * sizeof *v->c);
            if (!p) break;
            v->c = p;
            v->cap += 256;
        }
        wchar_t base[MAX_PATH];
        lstrcpynW(base, d.cFileName, MAX_PATH);
        *wcsrchr(base, L'.') = 0;
        int n = (int)wcslen(base);
        if (n > 7 && !_wcsicmp(base + n - 7, L"-poster")) base[n - 7] = 0;
        if (!(v->c[v->count].path = join(dir, d.cFileName))) break;
        parse_name(base, L"", L"", &v->c[v->count++].n);
    } while (FindNextFileW(f, &d));
    FindClose(f);
}

static void covers_free(Covers *v)
{
    for (int i = 0; i < v->count; i++) free(v->c[i].path);
    free(v->c);
}

/* Prioridad: elegida a mano, carpeta de portadas, junto al video. */
static void apply_covers(Entry *e, const Covers *v)
{
    wchar_t p[MAX_PATH + 96];
    const wchar_t *found = NULL;
    uint64_t key = 0;
    chosen_cover(&e->n, p, MAX_PATH + 96);
    if (image_key(p, &key)) found = p;
    for (int i = 0; !found && i < v->count; i++) {
        const ParsedName *c = &v->c[i].n;
        if ((e->n.year && c->year && e->n.year != c->year) || !same_title(e->n.title, c->title)) continue;
        if (image_key(v->c[i].path, &key)) found = v->c[i].path;
    }
    if (!found) return;
    wchar_t **slot = e->n.is_series ? &e->series_poster : &e->poster;
    free(*slot);
    *slot = _wcsdup(found);
    *(e->n.is_series ? &e->series_key : &e->poster_key) = key;
}

static int interrupted(void)
{
    HANDLE h[2] = { L.ev_quit, L.ev_cmd };
    return WaitForMultipleObjects(2, h, FALSE, 0) != WAIT_TIMEOUT;
}

static void scan_dir(Scan *s, const wchar_t *dir, const wchar_t *name, const wchar_t *up, int depth)
{
    WIN32_FIND_DATAW d;
    wchar_t *pat = join(dir, L"*");
    HANDLE f = pat ? FindFirstFileW(pat, &d) : INVALID_HANDLE_VALUE;
    int first = s->count, bluray = !_wcsicmp(name, L"STREAM") && !_wcsicmp(up, L"BDMV");
    uint64_t best = 0;
    free(pat);
    if (f == INVALID_HANDLE_VALUE) { s->missing += !depth; return; }
    do {
        if (interrupted()) break;
        if (d.cFileName[0] == L'.' || d.cFileName[0] == L'$') continue;
        if (d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        wchar_t *path = join(dir, d.cFileName);
        if (!path) break;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            /* Los enlaces a otras carpetas podrian formar un ciclo. */
            int link = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                       (d.dwReserved0 == IO_REPARSE_TAG_SYMLINK || d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
            if (!link && depth < 16 && _wcsicmp(d.cFileName, L"VIDEO_TS"))
                scan_dir(s, path, d.cFileName, depth ? name : L"", depth + 1);
            free(path);
            continue;
        }
        uint64_t size = (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
        if (!is_video(d.cFileName) || !size ||
            (size < 100u << 20 && StrStrIW(d.cFileName, L"sample"))) { free(path); continue; }
        if (bluray) {                       /* de un Blu-ray solo interesa el titulo principal */
            if (size <= best) { free(path); continue; }
            best = size;
            if (s->count > first) free(s->e[--s->count].path);
        }
        if (s->count == s->cap) {
            int cap = s->cap ? s->cap * 2 : 256;
            Entry *e = realloc(s->e, cap * sizeof *e);
            if (!e) { free(path); break; }
            s->e = e;
            s->cap = cap;
        }
        Entry *e = &s->e[s->count++];
        memset(e, 0, sizeof *e);
        e->path = path;
        e->key = find_key(path, &d);
        e->cloud = (d.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | 0x00440000)) != 0;
        wchar_t base[MAX_PATH];
        lstrcpynW(base, d.cFileName, MAX_PATH);
        *wcsrchr(base, L'.') = 0;
        if (bluray) {                       /* ...\Pelicula\BDMV\STREAM\00001.m2ts */
            wchar_t *t = _wcsdup(dir);
            if (t && PathRemoveFileSpecW(t) && PathRemoveFileSpecW(t))
                lstrcpynW(base, PathFindFileNameW(t), MAX_PATH);
            free(t);
            parse_name(base, L"", L"", &e->n);
        } else {
            parse_name(base, depth ? name : L"", depth > 1 ? up : L"", &e->n);
        }
        e->poster = find_poster(dir, base, &e->poster_key);
    } while (FindNextFileW(f, &d));
    FindClose(f);

    /* poster.jpg de la carpeta: vale para una serie o para una pelicula sola. */
    int own = 0;
    for (int i = first; i < s->count; i++) own += !StrCmpNIW(s->e[i].path, dir, (int)wcslen(dir)) &&
                                                  !wcschr(s->e[i].path + wcslen(dir) + 1, L'\\');
    uint64_t key;
    wchar_t *p = s->count > first && (depth || own == 1) ? find_poster(dir, NULL, &key) : NULL;
    for (int i = first; p && i < s->count; i++) {
        Entry *e = &s->e[i];
        int direct = !wcschr(e->path + wcslen(dir) + 1, L'\\');
        if (e->n.is_series) {               /* gana la carpeta mas externa: la de la serie */
            free(e->series_poster);
            e->series_poster = _wcsdup(p);
            e->series_key = key;
        } else if (direct && own == 1 && !e->poster) {
            e->poster = _wcsdup(p);
            e->poster_key = key;
        }
    }
    free(p);
}

static int by_title(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    int c = StrCmpLogicalW(x->n.title, y->n.title);
    if (!c) c = x->n.is_series - y->n.is_series;
    if (!c && !x->n.is_series) c = x->n.year - y->n.year;
    if (!c) c = x->n.season - y->n.season;
    if (!c) c = x->n.episode - y->n.episode;
    return c ? c : StrCmpLogicalW(x->path, y->path);
}

/* ---------- Miniaturas (hilo de trabajo) ---------- */

static int wait_event(mpv_handle *m, int wanted, double seconds)
{
    ULONGLONG end = GetTickCount64() + (ULONGLONG)(seconds * 1000);
    while (GetTickCount64() < end && WaitForSingleObject(L.ev_quit, 0) == WAIT_TIMEOUT) {
        mpv_event *e = mpv_wait_event(m, 0.2);
        if ((int)e->event_id == wanted) return 1;
        if (wanted == MPV_EVENT_START_FILE) continue;   /* aun puede llegar el fin del anterior */
        if (e->event_id == MPV_EVENT_END_FILE || e->event_id == MPV_EVENT_SHUTDOWN) return 0;
    }
    return 0;
}

static int64_t prop_int(mpv_handle *m, const char *name)
{
    int64_t v = 0;
    return mpv_get_property(m, name, MPV_FORMAT_INT64, &v) < 0 ? 0 : v;
}

static mpv_handle *probe_start(void)
{
    static const char *const O[][2] = {
        { "config", "no" }, { "load-scripts", "no" }, { "ytdl", "no" }, { "vo", "null" }, { "ao", "null" },
        { "aid", "no" }, { "sid", "no" }, { "pause", "yes" }, { "idle", "yes" }, { "hwdec", "no" },
        { "hr-seek", "no" }, { "cache", "no" }, { "demuxer-readahead-secs", "0" }, { "audio-file-auto", "no" },
        { "sub-auto", "no" }, { "cover-art-auto", "no" }, { "vd-lavc-threads", "2" }, { "autoload-files", "no" },
        { "image-display-duration", "inf" }, { "screenshot-jpeg-quality", "88" }, { "osd-level", "0" },
    };
    mpv_handle *m = mpv_create();
    if (!m) return NULL;
    for (size_t i = 0; i < sizeof O / sizeof *O; i++) mpv_set_option_string(m, O[i][0], O[i][1]);
    if (mpv_initialize(m) < 0) { mpv_terminate_destroy(m); return NULL; }
    return m;
}

/* Un fotograma entero que cubra 800x450: de el salen la portada y las vistas 16:9. */
#define FIT "scale=trunc(iw*sar/2)*2:ih,setsar=1,scale=%s:force_original_aspect_ratio=increase:force_divisible_by=2"

static void probe_file(mpv_handle *m, const wchar_t *path, uint64_t key, int is_image)
{
    wchar_t meta[MAX_PATH + 96], jpg[MAX_PATH + 96];
    cache_file(key, L"txt", meta, MAX_PATH + 96);
    cache_file(key, L"jpg", jpg, MAX_PATH + 96);
    char *in = to_utf8(path), *out = to_utf8(jpg);
    long long w = 0, h = 0, channels = 0;
    int hdr = 0;
    double dur = 0;
    char fit[200], vf[400];
    snprintf(fit, sizeof fit, FIT, is_image ? "480:720" : "800:450");
    snprintf(vf, sizeof vf, "lavfi=[%s]", fit);
    if (in && out) {
        const char *load[] = { "loadfile", in, NULL };
        mpv_set_property_string(m, "start", is_image ? "none" : "20%");
        mpv_set_property_string(m, "vf", vf);
        while (mpv_wait_event(m, 0)->event_id != MPV_EVENT_NONE) {}
        if (mpv_command(m, load) >= 0 && wait_event(m, MPV_EVENT_START_FILE, 5) &&
            wait_event(m, MPV_EVENT_PLAYBACK_RESTART, 20)) {
            w = prop_int(m, "video-params/w");
            h = prop_int(m, "video-params/h");
            mpv_get_property(m, "duration", MPV_FORMAT_DOUBLE, &dur);
            char *g = mpv_get_property_string(m, "video-params/gamma");
            hdr = g && (!strcmp(g, "pq") || !strcmp(g, "hlg"));
            mpv_free(g);
            int tracks = (int)prop_int(m, "track-list/count");
            for (int i = 0; i < tracks; i++) {
                char name[64];
                snprintf(name, sizeof name, "track-list/%d/demux-channel-count", i);
                long long c = prop_int(m, name);
                if (c > channels) channels = c;
            }
            if (hdr) {      /* sin esto las miniaturas HDR salen grises */
                snprintf(vf, sizeof vf, "lavfi=[%s,zscale=t=linear:npl=100,format=gbrpf32le,"
                         "zscale=p=bt709,tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,format=yuv420p]", fit);
                mpv_set_property_string(m, "vf", vf);
                wait_event(m, MPV_EVENT_PLAYBACK_RESTART, 5);
            }
            const char *shot[] = { "screenshot-to-file", out, "video", NULL };
            if (w) mpv_command(m, shot);
        }
        const char *stop[] = { "stop", NULL };
        mpv_command(m, stop);
    }
    free(in);
    free(out);
    if (WaitForSingleObject(L.ev_quit, 0) != WAIT_TIMEOUT) return;
    FILE *f = _wfopen(meta, L"wb");     /* tambien si fallo, para no repetirlo siempre */
    if (f) {
        fprintf(f, "%lld %lld %d %lld %.0f %d\n", w, h, hdr, channels, dur, META_VER);
        fclose(f);
    }
}

static int probed(uint64_t key)
{
    wchar_t meta[MAX_PATH + 96];
    int ver = 0;
    cache_file(key, L"txt", meta, MAX_PATH + 96);
    FILE *f = _wfopen(meta, L"rb");
    if (!f) return 0;
    if (fscanf(f, "%*s %*s %*s %*s %*s %d", &ver) != 1) ver = 1;
    fclose(f);
    return ver >= META_VER;
}

/* Devuelve 0 si hay que dejarlo (orden nueva, cambios en la carpeta o cierre). */
static int probe_one(mpv_handle **m, const wchar_t *path, uint64_t key, int is_image,
                     const HANDLE *notify, int nnotify)
{
    HANDLE run[3] = { L.ev_quit, L.ev_cmd, L.ev_run };
    if (!path || !key) return 1;
    if (interrupted() || (nnotify && WaitForMultipleObjects(nnotify, notify, FALSE, 0) != WAIT_TIMEOUT)) return 0;
    if (probed(key)) return 1;
    if (WaitForMultipleObjects(3, run, FALSE, INFINITE) != WAIT_OBJECT_0 + 2) return 0;
    if (!*m && !(*m = probe_start())) return 0;
    probe_file(*m, path, key, is_image);
    PostMessageW(L.wnd, WM_PROBED, (WPARAM)(key >> 32), (LPARAM)(key & 0xFFFFFFFF));
    return 1;
}

static DWORD WINAPI worker(void *arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (WaitForSingleObject(L.ev_quit, 0) == WAIT_TIMEOUT) {
        HANDLE h[3 + MAX_ROOTS] = { L.ev_quit, L.ev_cmd }, *notify = h + 2;
        wchar_t *roots[MAX_ROOTS], *covers;
        int nroots, watched = 0, nn = 0;
        ResetEvent(L.ev_cmd);
        EnterCriticalSection(&L.lock);
        nroots = L.nroots;
        for (int i = 0; i < nroots; i++) roots[i] = _wcsdup(L.roots[i]);
        covers = L.covers ? _wcsdup(L.covers) : NULL;
        LeaveCriticalSection(&L.lock);
        if (!nroots) { free(covers); WaitForMultipleObjects(2, h, FALSE, INFINITE); continue; }

        for (int i = 0; i < nroots; i++) {
            HANDLE c = roots[i] ? FindFirstChangeNotificationW(roots[i], TRUE, FILE_NOTIFY_CHANGE_FILE_NAME |
                FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE) : INVALID_HANDLE_VALUE;
            if (c != INVALID_HANDLE_VALUE) { notify[nn++] = c; watched++; }
        }
        if (covers) {
            HANDLE c = FindFirstChangeNotificationW(covers, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME |
                                                                   FILE_NOTIFY_CHANGE_LAST_WRITE);
            if (c != INVALID_HANDLE_VALUE) notify[nn++] = c;
        }
        Scan *s = calloc(1, sizeof *s);
        if (s) {
            s->refs = 2;                    /* este hilo y la interfaz */
            for (int i = 0; i < nroots; i++) if (roots[i]) scan_dir(s, roots[i], L"", L"", 0);
            Covers v = {0};
            if (covers) covers_load(&v, covers);
            for (int i = 0; i < s->count && !interrupted(); i++) apply_covers(&s->e[i], &v);
            covers_free(&v);
            if (s->count) qsort(s->e, s->count, sizeof *s->e, by_title);
            if (interrupted() || !PostMessageW(L.wnd, WM_SCANNED, 0, (LPARAM)s)) scan_release(s);
            mpv_handle *m = NULL;
            int go = 1;
            for (int i = 0; go && i < s->count; i++) {
                Entry *e = &s->e[i];
                go = probe_one(&m, e->poster, e->poster_key, 1, notify, nn) &&
                     probe_one(&m, e->series_poster, e->series_key, 1, notify, nn) &&
                     (e->cloud || probe_one(&m, e->path, e->key, 0, notify, nn));
            }
            if (m) mpv_terminate_destroy(m);
            scan_release(s);
        }
        /* Si alguna carpeta no avisa (disco desconectado, ciertas redes), se mira cada 5 minutos. */
        DWORD r = WaitForMultipleObjects(2 + nn, h, FALSE, watched == nroots ? INFINITE : 300000);
        if (r >= WAIT_OBJECT_0 + 2 && r < WAIT_OBJECT_0 + 2 + (DWORD)nn)
            WaitForMultipleObjects(2, h, FALSE, 4000);      /* agrupar cambios seguidos */
        for (int i = 0; i < nn; i++) FindCloseChangeNotification(notify[i]);
        for (int i = 0; i < nroots; i++) free(roots[i]);
        free(covers);
    }
    return 0;
}

/* ---------- Imagenes (interfaz) ---------- */

/* La parte central de la imagen con la proporcion w:h, ya a ese tamano. */
static HBITMAP load_jpeg(const wchar_t *file, int w, int h)
{
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *fr = NULL;
    IWICBitmapClipper *clip = NULL;
    IWICBitmapScaler *sc = NULL;
    IWICBitmapSource *src = NULL;
    HBITMAP bmp = NULL;
    UINT sw = 0, sh = 0;
    void *bits;
    if (!L.wic || !file_exists(file)) return NULL;
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(L.wic, file, NULL, GENERIC_READ,
                                                               WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) &&
        SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &sw, &sh)) && sw && sh &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapClipper(L.wic, &clip)) &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(L.wic, &sc))) {
        int cw = MulDiv(sh, w, h), ch = sh;
        if (cw > (int)sw) { cw = sw; ch = MulDiv(sw, h, w); }
        WICRect cut = { ((int)sw - cw) / 2, ((int)sh - ch) / 2, cw, ch };
        BITMAPINFO bi = {0};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        if (SUCCEEDED(IWICBitmapClipper_Initialize(clip, (IWICBitmapSource *)fr, &cut)) &&
            SUCCEEDED(IWICBitmapScaler_Initialize(sc, (IWICBitmapSource *)clip, w, h, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGR, (IWICBitmapSource *)sc, &src)))
            bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp && FAILED(IWICBitmapSource_CopyPixels(src, NULL, w * 4, w * 4 * h, bits))) {
            DeleteObject(bmp);
            bmp = NULL;
        }
    }
    if (src) IWICBitmapSource_Release(src);
    if (sc) IWICBitmapScaler_Release(sc);
    if (clip) IWICBitmapClipper_Release(clip);
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (dec) IWICBitmapDecoder_Release(dec);
    return bmp;
}

static void image_drop(Image *im)
{
    if (im->bmp) DeleteObject(im->bmp);
    memset(im, 0, sizeof *im);
}

static Image *image_get(uint64_t key, int kind)
{
    static DWORD tick;
    Image *old = &L.cache[0];
    if (!key) return NULL;
    for (int i = 0; i < CACHE_MAX; i++) {
        Image *im = &L.cache[i];
        if (im->key == key && im->kind == kind) { im->used = ++tick; return im; }
        if (im->used < old->used) old = im;
    }
    image_drop(old);
    old->key = key;
    old->kind = kind;
    old->used = ++tick;
    wchar_t p[MAX_PATH + 96];
    static const struct { int w, h; } SIZE[] = { { 0, 0 }, { 156, 234 }, { 576, 324 }, { 160, 90 } };
    if (kind != I_META) {
        cache_file(key, L"jpg", p, MAX_PATH + 96);
        old->bmp = load_jpeg(p, dp(SIZE[kind].w), dp(SIZE[kind].h));
        return old;
    }
    cache_file(key, L"txt", p, MAX_PATH + 96);
    FILE *f = _wfopen(p, L"rb");
    if (f) {
        old->has_meta = fscanf(f, "%d %d %d %d %lf", &old->w, &old->h, &old->hdr, &old->channels,
                               &old->duration) == 5 && old->w > 0;
        fclose(f);
    }
    return old;
}

/* ---------- Titulos ---------- */

static const Entry *entry(int card) { return &L.scan->e[L.cards[card].first]; }

static int same_series(const Entry *a, const Entry *b)
{
    return a->n.is_series && b->n.is_series && !StrCmpLogicalW(a->n.title, b->n.title);
}

/* Una tarjeta por pelicula y una por serie; los episodios de una serie van seguidos. */
static void build_cards(void)
{
    free(L.cards);
    L.cards = NULL;
    L.ncards = L.nmovies = 0;
    if (!L.scan || !L.scan->count || !(L.cards = malloc(L.scan->count * sizeof *L.cards))) return;
    for (int i = 0; i < L.scan->count; ) {
        int n = 1;
        while (i + n < L.scan->count && same_series(&L.scan->e[i], &L.scan->e[i + n])) n++;
        L.cards[L.ncards++] = (Card){ i, n };
        L.nmovies += !L.scan->e[i].n.is_series;
        i += n;
    }
}

static int find_series(const wchar_t *title)
{
    for (int i = 0; i < L.ncards; i++)
        if (entry(i)->n.is_series && !StrCmpLogicalW(entry(i)->n.title, title)) return i;
    return -1;
}

/* Por donde seguir una serie: el ultimo episodio a medias o el que va despues. */
static int next_episode(const Card *c, int *started)
{
    int last = -1;
    long long when = 0;
    for (int i = c->first; i < c->first + c->count; i++) {
        const Progress *p = progress_get(L.scan->e[i].path);
        if (p && p->when >= when) { when = p->when; last = i; }
    }
    *started = last >= 0;
    if (last < 0) return c->first;
    if (!progress_seen(progress_get(L.scan->e[last].path))) return last;
    if (last + 1 < c->first + c->count) return last + 1;
    *started = 0;                       /* serie terminada: de vuelta al principio */
    return c->first;
}

/* Lo ultimo que se estaba viendo; si no hay nada, la primera pelicula. */
static void choose_hero(void)
{
    long long best = 0;
    L.hero = -1;
    L.hero_started = 0;
    for (int i = 0; i < L.ncards; i++) {
        const Card *c = &L.cards[i];
        long long when = 0;
        int start = 0, e = c->first;
        for (int k = c->first; k < c->first + c->count; k++) {
            const Progress *p = progress_get(L.scan->e[k].path);
            if (p && p->when > when) when = p->when;
        }
        if (when <= best) continue;
        if (entry(i)->n.is_series) e = next_episode(c, &start);
        else start = !progress_seen(progress_get(L.scan->e[e].path));
        if (!start) continue;
        best = when;
        L.hero = e;
        L.hero_started = 1;
    }
    for (int i = 0; L.hero < 0 && i < L.ncards; i++) if (!entry(i)->n.is_series) L.hero = L.cards[i].first;
    if (L.hero < 0 && L.ncards) L.hero = L.cards[0].first;
}

static int matches(const wchar_t *title)
{
    return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE | NORM_IGNORENONSPACE,
                           title, -1, L.query, -1, NULL, NULL, NULL, 0) >= 0;
}

/* ---------- Disposicion ---------- */

static int in_setup(void) { return L.setup || !L.nroots; }

static int same_ref(Ref a, Ref b) { return a.kind == b.kind && a.id == b.id; }

static void put(int kind, int id, int x, int y, int w, int h)
{
    if (L.nitems == L.items_cap) {
        Item *p = realloc(L.items, (L.items_cap + 256) * sizeof *p);
        if (!p) return;
        L.items = p;
        L.items_cap += 256;
    }
    L.items[L.nitems++] = (Item){ { kind, id }, { x, y, x + w, y + h } };
}

static const Item *find_item(Ref r)
{
    for (int i = 0; i < L.nitems; i++) if (same_ref(L.items[i].ref, r)) return &L.items[i];
    return NULL;
}

static int text_h(int font, const wchar_t *s, int w)
{
    return ui_text_height(L.measure, font, s, w);
}

#define SIDE_DP  48
#define POSTER_W 156
#define POSTER_H 234
#define GAP      20

static int movie_h(int card) { return dp(POSTER_H + 8 + 22) + text_h(F_STRONG, entry(card)->n.title, dp(POSTER_W)); }

/* Cuadricula de peliculas; cada fila mide lo que su titulo mas largo. Devuelve donde acaba. */
static int movie_grid(int y, int w)
{
    int cw = dp(POSTER_W), gap = dp(GAP), cols = (w - 2 * dp(SIDE_DP) + gap) / (cw + gap), col = 0, row_h = 0;
    int first = L.nitems;
    if (cols < 1) cols = 1;
    for (int i = 0; i < L.ncards; i++) {
        if (entry(i)->n.is_series || (L.view == V_SEARCH && !matches(entry(i)->n.title))) continue;
        int h = movie_h(i);
        if (col == cols) { y += row_h + dp(24); col = row_h = 0; }
        put(K_MOVIE, i, dp(SIDE_DP) + col++ * (cw + gap), y, cw, h);
        if (h > row_h) row_h = h;
    }
    return L.nitems == first ? y : y + row_h + dp(32);
}

static int series_cols(int w) { return w >= dp(1040) ? 3 : 2; }

static int series_grid(int y, int w, int limit)
{
    int cols = series_cols(w), gap = dp(GAP), cw = (w - 2 * dp(SIDE_DP) - (cols - 1) * gap) / cols, n = 0;
    for (int i = 0; i < L.ncards && n < limit; i++) {
        if (!entry(i)->n.is_series || (L.view == V_SEARCH && !matches(entry(i)->n.title))) continue;
        put(K_SERIES, i, dp(SIDE_DP) + n % cols * (cw + gap), y + n / cols * dp(168 + GAP), cw, dp(168));
        n++;
    }
    return n ? y + (n + cols - 1) / cols * dp(168 + GAP) + dp(12) : y;
}

static void layout_home(int w)
{
    int y = dp(68), side = dp(SIDE_DP);
    if (L.hero >= 0) {
        put(K_HERO, L.hero, side, y, w - 2 * side, dp(324));
        y += dp(324 + 32);
    }
    if (L.nmovies) {
        int x = side, h = 0;
        L.row_y = y + dp(44 + 14);
        for (int i = 0; i < L.ncards; i++) {
            if (entry(i)->n.is_series) continue;
            int ih = movie_h(i);
            put(K_MOVIE, i, x, L.row_y, dp(POSTER_W), ih);
            x += dp(POSTER_W + GAP);
            if (ih > h) h = ih;
        }
        L.row_w = x - dp(GAP) + side;
        L.movies_y = y;
        if (L.row_w > w) put(K_ALL_MOVIES, 0, w - side - dp(100), y, dp(112), dp(44));
        y = L.row_y + h + dp(32);
    }
    int ns = L.ncards - L.nmovies, cols = series_cols(w);
    if (ns) {
        L.series_y = y;
        if (ns > cols) put(K_ALL_SERIES, 0, w - side - dp(100), y, dp(112), dp(44));
        y = series_grid(y + dp(44 + 14), w, cols);
    }
    L.total = y + dp(20);
}

static void layout_series(int w)
{
    int c = find_series(L.series), side = dp(SIDE_DP), y = dp(304 + 28), last = -1, n = 0, start, found = 0;
    if (c < 0) return;
    const Card *card = &L.cards[c];
    for (int i = card->first; i < card->first + card->count; i++) found |= L.scan->e[i].n.season == L.season;
    if (!found) L.season = L.scan->e[card->first].n.season;
    L.next_ep = next_episode(card, &start);
    L.next_started = start;
    put(K_BACK, 0, side - dp(8), dp(20), dp(130), dp(44));
    put(K_HERO, L.next_ep, side, dp(200), dp(360), dp(72));
    int season_y = y, ey = y, ex = side + dp(200 + 32 - 8);
    for (int i = card->first; i < card->first + card->count; i++) {
        const Entry *e = &L.scan->e[i];
        if (e->n.season != last) {
            last = e->n.season;
            put(K_SEASON, last, side, season_y + n++ * dp(52), dp(200), dp(48));
        }
        if (e->n.season == L.season) {
            put(K_EPISODE, i, ex, ey, w - side - ex, dp(106));
            ey += dp(110);
        }
    }
    L.total = (ey > season_y + n * dp(52) ? ey : season_y + n * dp(52)) + dp(32);
}

static void place_edit(void)
{
    int show = L.view == V_SEARCH && !in_setup();
    if (show) {
        RECT r = L.search_box;
        SetWindowPos(L.edit, NULL, r.left + dp(14), r.top + dp(11) - L.scroll, r.right - r.left - dp(28), dp(22),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (!show != !IsWindowVisible(L.edit)) ShowWindow(L.edit, show ? SW_SHOWNA : SW_HIDE);
}

static int setup_height(void);

static void do_layout(void)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    int w = r.right, side = dp(SIDE_DP), x = w - side + dp(10);
    L.nitems = L.row_w = 0;
    L.total = r.bottom;
    if (in_setup()) { L.total = dp(setup_height()); return; }
    if (L.view != V_SERIES) {
        static const int ICONS[] = { K_FOLDER, K_REFRESH, K_OPEN, K_SEARCH };
        for (int i = 0; i < 4; i++) { x -= dp(44); put(ICONS[i], 0, x, dp(12), dp(44), dp(44)); x -= dp(4); }
        if (L.view != V_SEARCH) put(K_SUPPORT, 0, x - dp(136), dp(12), dp(140), dp(44));
        if (L.view != V_HOME) put(K_BACK, 0, side - dp(8), dp(12), dp(130), dp(44));
    }
    int y = dp(68);
    if (L.view == V_HOME) layout_home(w);
    else if (L.view == V_SERIES) layout_series(w);
    else if (L.view == V_MOVIES) L.total = movie_grid(y + dp(60), w);
    else if (L.view == V_ALL_SERIES) L.total = series_grid(y + dp(60), w, L.ncards) + dp(20);
    else {
        int bw = x - dp(180) < dp(420) ? x - dp(180) : dp(420);
        L.search_box = (RECT){ x - bw, dp(12), x, dp(56) };
        L.total = L.query[0] ? series_grid(movie_grid(y + dp(16), w), w, L.ncards) + dp(20) : r.bottom;
    }
}

/* Coloca un elemento en la ventana, con los dos desplazamientos. */
static RECT on_screen(const Item *it)
{
    RECT r = it->r;
    OffsetRect(&r, L.view == V_HOME && it->ref.kind == K_MOVIE ? -L.hscroll : 0, -L.scroll);
    return r;
}

static void set_scroll(int y)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    if (y > L.total - r.bottom) y = L.total - r.bottom;
    if (y < 0) y = 0;
    L.scroll = y;
    place_edit();
    InvalidateRect(L.wnd, NULL, FALSE);
}

static void set_hscroll(int x)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    if (x > L.row_w - r.right) x = L.row_w - r.right;
    if (x < 0) x = 0;
    L.hscroll = x;
    InvalidateRect(L.wnd, NULL, FALSE);
}

static void relayout(void)
{
    do_layout();
    set_hscroll(L.hscroll);
    set_scroll(L.scroll);
}

static void refresh(void)
{
    build_cards();
    choose_hero();
    if (L.view == V_SERIES && find_series(L.series) < 0) L.view = V_HOME;
    L.hover = NONE;
    relayout();
}

/* ---------- Navegacion ---------- */

static void open_view(int view)
{
    if (L.depth < 4) L.back[L.depth++] = (Back){ L.view, L.scroll, L.hscroll, L.sel };
    L.view = view;
    L.scroll = 0;
    L.sel = L.hover = NONE;
    refresh();
}

static void go_back(void)
{
    if (!L.depth) return;
    Back b = L.back[--L.depth];
    if (L.view == V_SEARCH) SetFocus(GetAncestor(L.wnd, GA_ROOT));
    L.view = b.view;
    L.sel = b.sel;
    refresh();
    set_hscroll(b.hscroll);
    set_scroll(b.scroll);
}

void library_search(void)
{
    if (in_setup()) return;
    if (L.view != V_SEARCH) {
        L.query[0] = 0;
        SetWindowTextW(L.edit, L"");
        open_view(V_SEARCH);
    }
    set_scroll(0);
    SetFocus(L.edit);
}

static void open_series(int card)
{
    int start;
    lstrcpynW(L.series, entry(card)->n.title, 200);
    L.season = L.scan->e[next_episode(&L.cards[card], &start)].n.season;
    open_view(V_SERIES);
}

/* Un episodio pone en cola los que siguen; una pelicula, solo ella. */
static void play_entry(int i)
{
    int n = 1;
    if (!L.scan || i < 0 || i >= L.scan->count) return;
    while (i + n < L.scan->count && same_series(&L.scan->e[i], &L.scan->e[i + n])) n++;
    const wchar_t **p = malloc(n * sizeof *p);
    if (!p) return;
    for (int k = 0; k < n; k++) p[k] = L.scan->e[i + k].path;
    L.support = 0;
    L.play(p, n);
    free(p);
}

static void activate(Ref r);

static void rescan(void)
{
    L.scanning = L.nroots > 0;
    SetEvent(L.ev_cmd);
    InvalidateRect(L.wnd, NULL, FALSE);
}

/* 1 si "dir" es "base" o esta dentro de ella. */
static int inside(const wchar_t *dir, const wchar_t *base)
{
    int n = (int)wcslen(base);
    if (n && base[n - 1] == L'\\') n--;
    return !_wcsnicmp(dir, base, n) && (!dir[n] || dir[n] == L'\\');
}

static void warn(const wchar_t *msg)
{
    MessageBoxW(GetAncestor(L.wnd, GA_ROOT), msg, L"CHPLAYER", MB_ICONINFORMATION);
}

static void roots_changed(void)
{
    if (!save_roots()) warn(L"No se pudo guardar la lista de carpetas: habr\u00e1 que elegirlas otra vez.");
    scan_release(L.scan);
    L.scan = NULL;
    L.view = V_HOME;
    L.depth = L.scroll = L.hscroll = 0;
    L.sel = NONE;
    refresh();
    rescan();
}

static void remove_root(int i)      /* solo la quita de la lista; no toca los archivos */
{
    EnterCriticalSection(&L.lock);
    free(L.roots[i]);
    L.nroots--;
    memmove(L.roots + i, L.roots + i + 1, (L.nroots - i) * sizeof *L.roots);
    LeaveCriticalSection(&L.lock);
}

static void add_root(const wchar_t *path)
{
    for (int i = 0; i < L.nroots; i++)
        if (inside(path, L.roots[i])) { warn(L"Esa carpeta ya est\u00e1 incluida en tu biblioteca."); return; }
    for (int i = L.nroots - 1; i >= 0; i--)
        if (inside(L.roots[i], path)) remove_root(i);
    wchar_t *copy = L.nroots < MAX_ROOTS ? _wcsdup(path) : NULL;
    if (!copy) return;
    EnterCriticalSection(&L.lock);
    L.roots[L.nroots++] = copy;
    LeaveCriticalSection(&L.lock);
    L.setup = 1;                    /* sigue aqui por si quiere anadir otra */
    roots_changed();
}

/* Dialogo de Windows para una carpeta o una imagen. El resultado se libera con CoTaskMemFree. */
static PWSTR pick(const wchar_t *title, int folder)
{
    static const COMDLG_FILTERSPEC F = { L"Im\u00e1genes", L"*.jpg;*.jpeg;*.png;*.webp" };
    IFileOpenDialog *d = NULL;
    IShellItem *it = NULL;
    PWSTR path = NULL;
    DWORD opt = 0;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                (void **)&d))) return NULL;
    IFileOpenDialog_GetOptions(d, &opt);
    IFileOpenDialog_SetOptions(d, opt | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST) |
                                  FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (!folder) IFileOpenDialog_SetFileTypes(d, 1, &F);
    IFileOpenDialog_SetTitle(d, title);
    if (SUCCEEDED(IFileOpenDialog_Show(d, GetAncestor(L.wnd, GA_ROOT))) &&
        SUCCEEDED(IFileOpenDialog_GetResult(d, &it)))
        IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &path);
    if (it) IShellItem_Release(it);
    IFileOpenDialog_Release(d);
    return path;
}

static void choose_folder(void)
{
    if (L.nroots == MAX_ROOTS) { warn(L"Ya tienes el m\u00e1ximo de carpetas. Quita una para a\u00f1adir otra."); return; }
    PWSTR path = pick(L"Elige una carpeta con pel\u00edculas, series o ambas", 1);
    if (path) add_root(path);
    CoTaskMemFree(path);
}

/* Elige la carpeta de portadas o subtitulos, o vuelve a "junto al video". */
static void toggle_extra(wchar_t **slot, const wchar_t *title)
{
    PWSTR path = *slot ? NULL : pick(title, 1);
    if (!*slot && !path) return;
    EnterCriticalSection(&L.lock);
    free(*slot);
    *slot = path ? _wcsdup(path) : NULL;
    LeaveCriticalSection(&L.lock);
    CoTaskMemFree(path);
    if (!save_roots()) warn(L"No se pudo guardar la carpeta elegida.");
    rescan();
}

const wchar_t *library_subs_dir(void) { return L.subs; }

/* ---------- Buscar en el navegador ---------- */

static void set_browser(const wchar_t *browser)
{
    free(L.browser);
    L.browser = browser ? _wcsdup(browser) : NULL;
    if (!save_roots()) warn(L"No se pudo guardar el navegador elegido.");
    InvalidateRect(L.wnd, NULL, FALSE);
}

/* Desde la pantalla de carpetas: sin "Recordar", vuelve a preguntar cada vez. */
static void choose_browser(void)
{
    wchar_t b[MAX_PATH];
    int keep;
    if (!browser_ask(GetAncestor(L.wnd, GA_ROOT), L.browser, b, MAX_PATH, &keep)) return;
    set_browser(keep ? b : NULL);
}

/* CHPLAYER no descarga nada: solo abre la busqueda en el navegador del usuario. */
static void browse(const wchar_t *base, const wchar_t *query)
{
    wchar_t url[2100], b[MAX_PATH];
    HWND root = GetAncestor(L.wnd, GA_ROOT);
    int keep = 0;
    if (L.browser && wcslen(L.browser) < MAX_PATH && browser_exists(L.browser)) wcscpy(b, L.browser);
    else if (!browser_ask(root, NULL, b, MAX_PATH, &keep)) return;
    if (keep) set_browser(b);
    char *u = to_utf8(query);
    int n = (int)wcslen(base);
    wcscpy(url, base);
    for (const unsigned char *c = (unsigned char *)u; c && *c && n < 2000; c++) {
        if (*c < 0x80 && (iswalnum(*c) || *c == '-' || *c == '_')) url[n++] = *c;
        else n += _snwprintf(url + n, 4, L"%%%02X", *c);
    }
    url[n] = 0;
    free(u);
    if (!browser_open(root, b, url)) warn(L"No se pudo abrir el navegador.");
}

void library_search_subs(const wchar_t *title, int year, int season, int episode)
{
    wchar_t q[300];
    if (episode) _snwprintf(q, 299, L"%ls S%02dE%02d", title, season, episode);
    else if (year) _snwprintf(q, 299, L"%ls %d", title, year);
    else _snwprintf(q, 299, L"%ls", title);
    q[299] = 0;
    browse(SUBS_URL, q);
}

static void set_cover(const ParsedName *n)
{
    wchar_t dst[MAX_PATH + 96];
    PWSTR src = pick(L"Elige la portada", 0);
    if (!src) return;
    chosen_cover(n, dst, MAX_PATH + 96);
    if (CopyFileW(src, dst, FALSE)) {
        SetFileAttributesW(dst, FILE_ATTRIBUTE_NORMAL);
        rescan();
    } else {
        warn(L"No se pudo copiar esa imagen.");
    }
    CoTaskMemFree(src);
}

/* Un Blu-ray copiado son muchos archivos: borrar solo el principal lo dejaria a medias. */
static int can_delete(const wchar_t *path) { return path && !StrStrIW(path, L"\\BDMV\\"); }

/* Las memorias USB y la red no tienen Papelera. */
static int has_bin(const wchar_t *path)
{
    wchar_t drive[4] = { path[0], L':', L'\\', 0 };
    return path[1] == L':' && GetDriveTypeW(drive) == DRIVE_FIXED;
}

static int recycle(const wchar_t *path)
{
    wchar_t *from = calloc(wcslen(path) + 2, sizeof *from);     /* la lista acaba en dos ceros */
    if (!from) return 0;
    wcscpy(from, path);
    /* WANTNUKEWARNING: si no cabe en la Papelera, Windows avisa antes de borrarlo del todo. */
    SHFILEOPSTRUCTW op = { .hwnd = GetAncestor(L.wnd, GA_ROOT), .wFunc = FO_DELETE, .pFrom = from,
                           .fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_NOERRORUI };
    int err = SHFileOperationW(&op);
    free(from);
    return !err || err == ERROR_CANCELLED || op.fAnyOperationsAborted;
}

/* Siempre se confirma. Solo el video: el resto de su carpeta se queda. */
static void delete_video(const wchar_t *path, int episode, int forever)
{
    const wchar_t *name = wcsrchr(path, L'\\');
    size_t cap = wcslen(path) + 400;
    wchar_t *msg = malloc(cap * sizeof *msg);
    if (!msg || !name) { free(msg); return; }
    forever |= !has_bin(path);
    _snwprintf(msg, cap, L"\u00bf%ls %ls?\n\n%ls\n\nCarpeta: %.*ls\n\n%ls",
               forever ? L"Eliminar definitivamente" : L"Enviar a la Papelera",
               episode ? L"este episodio" : L"esta pel\u00edcula", name + 1, (int)(name - path), path,
               forever ? L"El archivo se borrar\u00e1 del disco y NO se podr\u00e1 recuperar." :
               L"Podr\u00e1s recuperarlo desde la Papelera de reciclaje.");
    msg[cap - 1] = 0;
    int yes = MessageBoxW(GetAncestor(L.wnd, GA_ROOT), msg, L"CHPLAYER", MB_OKCANCEL | MB_DEFBUTTON2 |
                          (forever ? MB_ICONWARNING : MB_ICONQUESTION)) == IDOK;
    free(msg);
    if (!yes) return;
    if (!(forever ? DeleteFileW(path) : recycle(path)))
        warn(L"No se pudo eliminar. Puede que otro programa lo est\u00e9 usando o que no tengas permiso.");
    if (!file_exists(path)) rescan();
}

static void card_menu(Ref ref, POINT p)
{
    enum { M_PLAY = 1, M_COVER, M_NOCOVER, M_TMDB, M_SUBS, M_SHOW, M_SEEN, M_DELETE, M_RECYCLE };
    int card = ref.kind == K_MOVIE || ref.kind == K_SERIES, group = ref.kind == K_SERIES;
    if (!card && ref.kind != K_HERO && ref.kind != K_EPISODE) return;
    const Entry *e = card ? entry(ref.id) : &L.scan->e[ref.id];
    const Progress *half = group ? NULL : progress_get(e->path);
    double dur = half && !progress_seen(half) ? half->dur : 0;
    ParsedName n = e->n;            /* la lista puede cambiar con el menu abierto */
    wchar_t *path = _wcsdup(e->path), mine[MAX_PATH + 96];
    HMENU m = CreatePopupMenu();
    chosen_cover(&n, mine, MAX_PATH + 96);
    wchar_t full[420], *d = full;
    for (const wchar_t *c = n.title; *c; c++) { if (*c == L'&') *d++ = L'&'; *d++ = *c; }
    *d = 0;
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, full);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_PLAY, group ? L"Ver episodios" : L"Reproducir");
    if (dur > 0) AppendMenuW(m, MF_STRING, M_SEEN, L"Marcar como visto");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_COVER, n.is_series ? L"Elegir portada de la serie..." : L"Elegir portada...");
    if (file_exists(mine)) AppendMenuW(m, MF_STRING, M_NOCOVER, L"Quitar la portada elegida");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_TMDB, L"Buscar portada en TMDB (abre el navegador)");
    AppendMenuW(m, MF_STRING, M_SUBS, L"Buscar subt\u00edtulos en OpenSubtitles (abre el navegador)");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_SHOW, L"Mostrar en la carpeta");
    if (!group && can_delete(path)) {
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, M_DELETE, L"Eliminar definitivamente...\tMay\u00fas+Supr");
        if (has_bin(path)) AppendMenuW(m, MF_STRING, M_RECYCLE, L"Enviar a la Papelera...\tSupr");
    }
    ClientToScreen(L.wnd, &p);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, GetAncestor(L.wnd, GA_ROOT), NULL);
    DestroyMenu(m);
    if (c == M_PLAY) {
        const Item *it = find_item(ref);
        if (it && !wcscmp(card ? entry(ref.id)->path : L.scan->e[ref.id].path, path)) activate(ref);
    } else if (c == M_SEEN) {
        progress_set(path, dur, dur);
        refresh();
    } else if (c == M_COVER) {
        set_cover(&n);
    } else if (c == M_NOCOVER) {
        if (DeleteFileW(mine)) rescan();
    } else if (c == M_TMDB) {
        browse(n.is_series ? TMDB_TV : TMDB_MOVIE, n.title);
    } else if (c == M_SUBS) {
        library_search_subs(n.title, n.is_series ? 0 : n.year, n.season, group ? 0 : n.episode);
    } else if (c == M_DELETE || c == M_RECYCLE) {
        delete_video(path, n.is_series, c == M_DELETE);
    } else if (c == M_SHOW) {
        PIDLIST_ABSOLUTE id = ILCreateFromPathW(path);
        if (id) { SHOpenFolderAndSelectItems(id, 0, NULL, 0); ILFree(id); }
    }
    free(path);
}

/* ---------- Dibujo ---------- */

/* Pantalla de carpetas: la primera vez y desde su boton. */
enum { SETUP_ROWS_Y = 304 };

static int setup_extra_y(void) { return SETUP_ROWS_Y + L.nroots * 38 + 64; }
static int setup_height(void) { return setup_extra_y() + 260; }

static RECT setup_rect(int id)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    int w = dp(800), x, y = -L.scroll;
    if (w > r.right - dp(40)) w = r.right - dp(40);
    x = (r.right - w) / 2;
    if (id >= S_REMOVE) {
        y += dp(SETUP_ROWS_Y + (id - S_REMOVE) * 38);
        return (RECT){ x + w - dp(80), y, x + w, y + dp(34) };
    }
    if (id >= S_COVERS && id <= S_BROWSER) {
        y += dp(setup_extra_y() + 72 + (id - S_COVERS) * 38);
        return (RECT){ x + w - dp(130), y, x + w, y + dp(34) };
    }
    if (id == S_ADD) {
        y += dp(SETUP_ROWS_Y + L.nroots * 38 + 6);
        return (RECT){ x, y, x + dp(210), y + dp(40) };
    }
    if (id == S_DONE) {
        y += dp(setup_extra_y() + 200);
        return (RECT){ x, y, x + dp(180), y + dp(44) };
    }
    return (RECT){ x, y + dp(24), x + w, y + dp(setup_height()) };
}

static Ref setup_hit(POINT p)
{
    for (int id = S_ADD; id < S_REMOVE + L.nroots; id++) {
        RECT r = setup_rect(id);
        if ((id != S_DONE || L.nroots) && PtInRect(&r, p)) return (Ref){ K_SETUP, id };
    }
    return NONE;
}

static int hot(int id) { return L.hover.kind == K_SETUP && L.hover.id == id; }

static void setup_row(Canvas *c, int id, const wchar_t *s, const wchar_t *action)
{
    RECT b = setup_rect(id), t = { setup_rect(S_BODY).left, b.top, b.right, b.bottom };
    ui_round(c, t, dp(8), C_PANEL);
    if (hot(id)) ui_round(c, b, dp(8), C_SEL);
    t.left += dp(14);
    t.right = b.left - dp(8);
    ui_text(c->dc, F_TEXT, C_TEXT, s, t, DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
    ui_text(c->dc, F_TEXT, C_AMBER, action, b, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

static void setup_button(Canvas *c, int id, const wchar_t *icon, const wchar_t *s, int strong)
{
    RECT b = setup_rect(id);
    ui_round(c, b, dp(8), strong ? hot(id) ? RGB(255, 188, 78) : C_AMBER : hot(id) ? C_TRACK : C_SEL);
    ui_text(c->dc, F_STRONG, strong ? C_BG : C_TEXT, s, (RECT){ b.left + (icon ? dp(44) : 0), b.top, b.right, b.bottom },
            (icon ? 0 : DT_CENTER) | DT_VCENTER | DT_SINGLELINE);
    b.right = b.left + dp(44);
    if (icon) icon_draw(c->dc, icon, &b, dp(24));
}

static void setup_lines(Canvas *c, int y, const wchar_t *const *s, int n)      /* la primera es el titulo */
{
    RECT t = setup_rect(S_BODY);
    t.top = dp(y) - L.scroll;
    for (int i = 0; i < n; i++) {
        t.bottom = t.top + dp(i ? 21 : 26);
        ui_text(c->dc, i ? F_TEXT : F_STRONG, i ? C_PDIM : C_TEXT, s[i], t, DT_SINGLELINE);
        t.top = t.bottom;
    }
}

static void paint_setup(Canvas *c)
{
    static const wchar_t *const HOW[] = {
        L"C\u00f3mo organizar tus archivos",
        L"\u2022 Pel\u00edculas: cada una en su propia carpeta, o todas juntas en una sola carpeta.",
        L"\u2022 Series: una carpeta por serie, con sus temporadas dentro.",
        L"\u2022 Puedes usar una carpeta para pel\u00edculas y otra para series, o una sola para todo.",
        L"\u2022 Pon en el nombre el t\u00edtulo completo, el a\u00f1o y la calidad. Da igual si usas puntos, comas o guiones.",
    }, *const EX[] = {
        L"Ejemplos",
        L"Pel\u00edculas \u203a Coco (2017) \u203a Coco 1080p.mkv     o     Pel\u00edculas \u203a Coco.2017.1080p.mkv",
        L"Series \u203a Dark \u203a Temporada 1 \u203a 01 - Secretos.mkv     o     Series \u203a Dark 1x01.mkv",
    }, *const LIST[] = { L"Carpetas de tu biblioteca" }, *const EXTRA[] = {
        L"Portadas y subt\u00edtulos (opcional)",
        L"CHPLAYER funciona sin ellos. Los que tengas en tu PC se enlazan solos por el t\u00edtulo.",
        L"Para buscarlos en internet, haz clic derecho en una pel\u00edcula o serie: se abre tu navegador.",
    };
    wchar_t row[600], name[120] = L"preguntar cada vez";
    RECT t = setup_rect(S_BODY);
    t.bottom = t.top + dp(36);
    if (t.right - t.left >= dp(770))
        image_draw(c->dc, L"folder_3d", t.right - dp(124), t.top - dp(6), dp(124), dp(124));
    ui_text(c->dc, F_TITLE, C_TEXT, L"Tu biblioteca de pel\u00edculas y series", t, DT_SINGLELINE);
    setup_lines(c, 72, HOW, 5);
    setup_lines(c, 192, EX, 3);
    setup_lines(c, 274, LIST, 1);
    for (int i = 0; i < L.nroots; i++) setup_row(c, S_REMOVE + i, L.roots[i], L"Quitar");
    setup_button(c, S_ADD, L.nroots ? L"folder_add" : NULL, L.nroots ? L"A\u00f1adir otra carpeta" : L"Elegir carpeta", !L.nroots);
    setup_lines(c, setup_extra_y(), EXTRA, 3);
    _snwprintf(row, 599, L"Portadas:  %ls", L.covers ? L.covers : L"junto a cada video");
    row[599] = 0;
    setup_row(c, S_COVERS, row, L.covers ? L"Quitar" : L"Elegir carpeta");
    _snwprintf(row, 599, L"Subt\u00edtulos:  %ls", L.subs ? L.subs : L"junto a cada video");
    row[599] = 0;
    setup_row(c, S_SUBS, row, L.subs ? L"Quitar" : L"Elegir carpeta");
    if (L.browser) browser_name(L.browser, name, 120);
    _snwprintf(row, 599, L"Navegador para buscar:  %ls", name);
    row[599] = 0;
    setup_row(c, S_BROWSER, row, L"Cambiar");
    if (L.nroots) setup_button(c, S_DONE, NULL, L"Ver biblioteca", 1);
    t = setup_rect(S_DONE);
    t.left = t.right + dp(16);
    t.right = setup_rect(S_BODY).right;
    ui_text(c->dc, F_SMALL, C_DIM, L"CHPLAYER \u00b7 \u00a9 2026 Ezequiel Guzman (cheke18)", t, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
}

void quality_label(int w, int h, wchar_t *out, int cap)
{
    int side = w > h ? w : h, low = w > h ? h : w;
    if (side < 1200) _snwprintf(out, cap, L"%dp", low);
    else lstrcpynW(out, side >= 7600 ? L"8K" : side >= 3200 ? L"4K" : side >= 2400 ? L"1440p" :
                        side >= 1800 ? L"1080p" : L"720p", cap);
}

static void append(wchar_t *s, int cap, const wchar_t *fmt, ...)
{
    va_list a;
    int n = (int)wcslen(s);
    if (n && n + 4 < cap) { wcscpy(s + n, L" \u00b7 "); n += 3; }
    va_start(a, fmt);
    _vsnwprintf(s + n, cap - n - 1, fmt, a);
    va_end(a);
    s[cap - 1] = 0;
}

/* Calidad real del archivo; mientras no se conozca, la que diga su nombre. */
static void add_quality(wchar_t *s, int cap, const Entry *e)
{
    const Image *im = image_get(e->key, I_META);
    wchar_t q[16];
    if (im && im->has_meta) quality_label(im->w, im->h, q, 16);
    else lstrcpynW(q, e->n.quality[0] ? e->n.quality : L"calidad ?", 16);
    append(s, cap, L"%ls%ls", q, im && im->has_meta && im->hdr ? L" HDR" : L"");
}

static double entry_duration(const Entry *e)
{
    const Image *im = image_get(e->key, I_META);
    return im && im->has_meta ? im->duration : 0;
}

static void add_minutes(wchar_t *s, int cap, const Entry *e)
{
    int min = (int)(entry_duration(e) / 60 + 0.5);
    if (min) append(s, cap, L"%d min", min);
}

/* "Quedan 1 h 29 min", o vacio si no esta a medias. */
static double remaining(const Entry *e, wchar_t *out, int cap)
{
    const Progress *p = progress_get(e->path);
    out[0] = 0;
    if (!p) return 0;
    if (progress_seen(p)) { lstrcpynW(out, L"Visto", cap); return 1; }
    int min = (int)((p->dur - p->pos) / 60 + 0.999);
    if (min >= 60) _snwprintf(out, cap, min % 60 ? L"Quedan %d h %d min" : L"Quedan %d h", min / 60, min % 60);
    else _snwprintf(out, cap, min == 1 ? L"Queda %d min" : L"Quedan %d min", min);
    out[cap - 1] = 0;
    return p->pos / p->dur;
}

static void episode_name(const Entry *e, wchar_t *out, int cap)
{
    if (e->n.ep_title[0]) _snwprintf(out, cap, L"%d. %ls", e->n.episode, e->n.ep_title);
    else _snwprintf(out, cap, L"Episodio %d", e->n.episode);
    out[cap - 1] = 0;
}

/* Llena r con la imagen, recortando lo que sobre. */
static void draw_picture(Canvas *c, HBITMAP bmp, RECT r)
{
    BITMAP b;
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0 || !GetObjectW(bmp, sizeof b, &b)) return;
    int sw = b.bmWidth, sh = b.bmHeight;
    if (MulDiv(sw, h, sh) >= w) sw = MulDiv(sh, w, h); else sh = MulDiv(sw, h, w);
    HDC mem = CreateCompatibleDC(c->dc);
    HGDIOBJ old = SelectObject(mem, bmp);
    if (sw == w && sh == h) BitBlt(c->dc, r.left, r.top, w, h, mem, (b.bmWidth - sw) / 2, (b.bmHeight - sh) / 2, SRCCOPY);
    else StretchBlt(c->dc, r.left, r.top, w, h, mem, (b.bmWidth - sw) / 2, (b.bmHeight - sh) / 2, sw, sh, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
}

static void draw_poster(Canvas *c, const Entry *e, RECT r)
{
    uint64_t key = e->n.is_series ? e->series_poster ? e->series_key : 0 : e->poster ? e->poster_key : 0;
    const Image *im = image_get(key, I_POSTER);
    if (!im || !im->bmp) im = image_get(e->key, I_POSTER);
    if (im && im->bmp) draw_picture(c, im->bmp, r);
    else image_draw(c->dc, e->n.is_series ? L"cover_series" : L"cover_movie", r.left, r.top, r.right - r.left, r.bottom - r.top);
}

static void draw_frame(Canvas *c, const Entry *e, RECT r, int kind)
{
    const Image *im = image_get(e->key, kind);
    if (im && im->bmp) { draw_picture(c, im->bmp, r); return; }
    ui_fill(c->dc, r.left, r.top, r.right, r.bottom, C_SEL);
    icon_draw(c->dc, e->n.is_series ? L"series" : L"movies", &r, dp(kind == I_WIDE ? 96 : 40));
}

static int lit(Ref r) { return same_ref(r, L.hover) || same_ref(r, L.sel); }

static void bar(Canvas *c, int x, int y, int w, double f)
{
    ui_round(c, (RECT){ x, y, x + w, y + dp(4) }, dp(2), C_TRACK);
    ui_round(c, (RECT){ x, y, x + (int)(w * f), y + dp(4) }, dp(2), C_AMBER);
}

static void draw_play(Canvas *c, int x, int y, int d, int over)
{
    if (over) ui_round(c, (RECT){ x - dp(3), y - dp(3), x + d + dp(3), y + d + dp(3) }, d, C_AMBER);
    image_draw(c->dc, d <= 96 ? L"play_button_96" : L"play_button_192", x, y, d, d);
}

static void draw_hero(Canvas *c, RECT r)
{
    const Entry *e = &L.scan->e[L.hero];
    int w = r.right - r.left, fw = w - dp(440) < dp(576) ? w - dp(440) : dp(576), over = lit((Ref){ K_HERO, L.hero });
    wchar_t meta[300] = L"", left[64];
    ui_round(c, r, dp(12), C_PANEL);
    if (fw > dp(120)) {
        RECT f = { r.right - fw, r.top, r.right, r.bottom };
        draw_frame(c, e, f, I_WIDE);
        ui_corners(c, f, dp(12), C_BG, C_RIGHT);
    } else fw = 0;
    RECT t = { r.left + dp(36), r.top + dp(32), r.right - fw - dp(28), r.top + dp(52) };
    double f = remaining(e, left, 64);
    const Progress *p = progress_get(e->path);
    int half = p && !progress_seen(p);
    ui_text(c->dc, F_TEXT, C_PDIM, L.hero_started ? L"Seguir viendo" : L"En tu biblioteca", t, DT_SINGLELINE);
    t.top = t.bottom + dp(8);
    int one = dp(56), h = text_h(F_HUGE, e->n.title, t.right - t.left), big = h <= 2 * one + dp(8);
    if (!big) h = text_h(F_TITLE, e->n.title, t.right - t.left);       /* titulos muy largos */
    if (h > dp(124)) h = dp(124);
    t.bottom = t.top + h;
    ui_text(c->dc, big ? F_HUGE : F_TITLE, C_TEXT, e->n.title, t, DT_WORDBREAK | DT_EDITCONTROL);
    if (e->n.is_series) {
        append(meta, 300, L"T%d E%d", e->n.season, e->n.episode);
        if (e->n.ep_title[0]) append(meta, 300, L"%ls", e->n.ep_title);
    } else if (e->n.year) append(meta, 300, L"%d", e->n.year);
    add_quality(meta, 300, e);
    add_minutes(meta, 300, e);
    t.top = t.bottom + dp(6);
    t.bottom = t.top + dp(24);
    ui_text(c->dc, F_META, C_PDIM, meta, t, DT_SINGLELINE);
    int d = dp(80), y = r.bottom - dp(28) - d, x = r.left + dp(32);
    draw_play(c, x, y, d, over);
    x += d + dp(18);
    t = (RECT){ x, y, t.right, y + d };
    if (half) {
        t.bottom = y + d / 2;
        ui_text(c->dc, F_TEXT, C_TEXT, left, t, DT_SINGLELINE | DT_BOTTOM);
        bar(c, x, y + d / 2 + dp(9), t.right - x < dp(240) ? t.right - x : dp(240), f);
    } else {
        ui_text(c->dc, F_NAME, C_TEXT, L.hero_started ? L"Siguiente episodio" : L"Reproducir", t, DT_SINGLELINE | DT_VCENTER);
    }
}

static void draw_movie(Canvas *c, int i, RECT r)
{
    const Entry *e = entry(i);
    RECT p = { r.left, r.top, r.right, r.top + dp(POSTER_H) }, o = p;
    wchar_t meta[80] = L"", left[64];
    int on = lit((Ref){ K_MOVIE, i });
    InflateRect(&o, dp(3), dp(3));
    if (on) ui_round(c, o, dp(9), C_AMBER);
    draw_poster(c, e, p);
    double f = remaining(e, left, 64);
    if (f > 0) {
        ui_fill(c->dc, p.left, p.bottom - dp(4), p.right, p.bottom, C_TRACK);
        ui_fill(c->dc, p.left, p.bottom - dp(4), p.left + (int)((p.right - p.left) * f), p.bottom, C_AMBER);
    }
    ui_corners(c, p, dp(6), on ? C_AMBER : C_BG, C_ALL);
    if (e->n.year) append(meta, 80, L"%d", e->n.year); else append(meta, 80, L"Sin a\u00f1o");
    add_quality(meta, 80, e);
    ui_text(c->dc, F_STRONG, C_TEXT, e->n.title, (RECT){ r.left, p.bottom + dp(8), r.right, r.bottom - dp(22) },
            DT_WORDBREAK | DT_EDITCONTROL);
    ui_text(c->dc, F_SMALL, C_DIM, meta, (RECT){ r.left, r.bottom - dp(20), r.right, r.bottom }, DT_SINGLELINE);
}

static int count_seasons(const Card *c)
{
    int n = 1;
    for (int k = c->first + 1; k < c->first + c->count; k++)
        n += L.scan->e[k].n.season != L.scan->e[k - 1].n.season;
    return n;
}

static int series_year(const Card *c)
{
    for (int k = c->first; k < c->first + c->count; k++) if (L.scan->e[k].n.year) return L.scan->e[k].n.year;
    return 0;
}

static void draw_series(Canvas *c, int i, RECT r)
{
    const Entry *e = entry(i);
    const Card *card = &L.cards[i];
    RECT o = r, p = { r.left, r.top, r.left + dp(112), r.bottom };
    wchar_t meta[80] = L"", s[64];
    int on = lit((Ref){ K_SERIES, i }), n = count_seasons(card), year = series_year(card);
    InflateRect(&o, dp(3), dp(3));
    if (on) ui_round(c, o, dp(13), C_AMBER);
    ui_round(c, r, dp(10), C_PANEL);
    draw_poster(c, e, p);
    ui_corners(c, p, dp(10), on ? C_AMBER : C_BG, C_LEFT);
    RECT t = { p.right + dp(18), 0, r.right - dp(16), 0 };
    int th = text_h(F_NAME, e->n.title, t.right - t.left);
    if (th > dp(72)) th = dp(72);
    t.top = r.top + (dp(168) - th - dp(66)) / 2;
    t.bottom = t.top + th;
    ui_text(c->dc, F_NAME, C_TEXT, e->n.title, t, DT_WORDBREAK | DT_EDITCONTROL);
    if (year) append(meta, 80, L"%d", year);
    add_quality(meta, 80, e);
    t.top = t.bottom + dp(6);
    t.bottom = t.top + dp(20);
    ui_text(c->dc, F_TEXT, C_PDIM, meta, t, DT_SINGLELINE);
    OffsetRect(&t, 0, dp(20));
    _snwprintf(s, 63, n == 1 ? L"%d temporada" : L"%d temporadas", n);
    ui_text(c->dc, F_TEXT, C_PDIM, s, t, DT_SINGLELINE);
    OffsetRect(&t, 0, dp(20));
    _snwprintf(s, 63, card->count == 1 ? L"%d episodio" : L"%d episodios", card->count);
    ui_text(c->dc, F_TEXT, C_PDIM, s, t, DT_SINGLELINE);
}

/* Franja superior de la pantalla de una serie. */
static void draw_series_head(Canvas *c)
{
    const Entry *e = &L.scan->e[L.next_ep];
    const Card *card = &L.cards[find_series(L.series)];
    int top = -L.scroll, fw = c->w - dp(560) < dp(540) ? c->w - dp(560) : dp(540), side = dp(SIDE_DP);
    int n = count_seasons(card), year = series_year(card);
    wchar_t meta[200] = L"", s[80], name[200];
    ui_fill(c->dc, 0, top, c->w, top + dp(304), C_PANEL);
    if (fw < 0) fw = 0;
    draw_frame(c, e, (RECT){ c->w - fw, top, c->w, top + dp(304) }, I_WIDE);
    RECT t = { side, top + dp(72), c->w - fw - dp(36), top + dp(130) };
    int huge = text_h(F_HUGE, L.series, t.right - t.left) <= dp(62);
    ui_text(c->dc, huge ? F_HUGE : F_TITLE, C_TEXT, L.series, t, huge ? DT_SINGLELINE | DT_VCENTER : DT_WORDBREAK);
    if (year) append(meta, 200, L"%d", year);
    add_quality(meta, 200, entry(find_series(L.series)));
    append(meta, 200, n == 1 ? L"%d temporada" : L"%d temporadas", n);
    append(meta, 200, card->count == 1 ? L"%d episodio" : L"%d episodios", card->count);
    t.top = t.bottom + dp(4);
    t.bottom = t.top + dp(24);
    ui_text(c->dc, F_META, C_PDIM, meta, t, DT_SINGLELINE);
    int d = dp(72), y = top + dp(200);
    draw_play(c, side, y, d, lit((Ref){ K_HERO, L.next_ep }));
    t = (RECT){ side + d + dp(16), y + dp(14), c->w - fw - dp(20), y + dp(34) };
    _snwprintf(s, 79, L"%ls T%d E%d", L.next_started ? L"Seguir con" : L"Empezar con", e->n.season, e->n.episode);
    ui_text(c->dc, F_TEXT, C_PDIM, s, t, DT_SINGLELINE);
    OffsetRect(&t, 0, dp(22));
    if (e->n.ep_title[0]) lstrcpynW(name, e->n.ep_title, 200); else episode_name(e, name, 200);
    ui_text(c->dc, F_STRONG, C_TEXT, name, t, DT_SINGLELINE);
}

static void draw_episode(Canvas *c, int i, RECT r)
{
    const Entry *e = &L.scan->e[i];
    int on = lit((Ref){ K_EPISODE, i });
    RECT p = { r.left + dp(8), r.top + dp(8), r.left + dp(168), r.top + dp(98) };
    wchar_t name[200], meta[160] = L"", left[64];
    if (on) ui_round(c, r, dp(8), C_HOVER);
    draw_frame(c, e, p, I_THUMB);
    double f = remaining(e, left, 64);
    if (f > 0) {
        ui_fill(c->dc, p.left, p.bottom - dp(4), p.right, p.bottom, C_TRACK);
        ui_fill(c->dc, p.left, p.bottom - dp(4), p.left + (int)((p.right - p.left) * f), p.bottom, C_AMBER);
    }
    ui_corners(c, p, dp(6), on ? C_HOVER : C_BG, C_ALL);
    episode_name(e, name, 200);
    add_minutes(meta, 160, e);
    add_quality(meta, 160, e);
    if (left[0]) append(meta, 160, L"%ls", left);
    int x = p.right + dp(20), mid = (r.top + r.bottom) / 2;
    ui_text(c->dc, F_NAME, C_TEXT, name, (RECT){ x, mid - dp(24), r.right - dp(12), mid + dp(1) }, DT_SINGLELINE);
    ui_text(c->dc, F_TEXT, C_DIM, meta, (RECT){ x, mid + dp(3), r.right - dp(12), mid + dp(24) }, DT_SINGLELINE);
}

static void draw_season(Canvas *c, int season, RECT r)
{
    const Card *card = &L.cards[find_series(L.series)];
    int n = 0, cur = season == L.season;
    wchar_t s[40];
    for (int k = card->first; k < card->first + card->count; k++) n += L.scan->e[k].n.season == season;
    if (cur || lit((Ref){ K_SEASON, season })) ui_round(c, r, dp(8), cur ? C_SEL : C_HOVER);
    r.left += dp(14);
    r.right -= dp(14);
    if (season) _snwprintf(s, 39, L"Temporada %d", season); else wcscpy(s, L"Especiales");
    ui_text(c->dc, cur ? F_STRONG : F_TEXT, C_TEXT, s, r, DT_SINGLELINE | DT_VCENTER);
    _snwprintf(s, 39, L"%d ep.", n);
    ui_text(c->dc, F_SMALL, cur ? C_PDIM : C_DIM, s, r, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
}

static void draw_link(Canvas *c, Ref ref, RECT r, int n)
{
    wchar_t s[40];
    if (lit(ref)) ui_round(c, r, dp(8), C_HOVER);
    _snwprintf(s, 39, L"Ver las %d", n);
    ui_text(c->dc, F_TEXT, C_AMBER, s, r, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

static void draw_item(Canvas *c, const Item *it, RECT r)
{
    int k = it->ref.kind;
    const wchar_t *icon = k == K_SEARCH ? L"search" : k == K_OPEN ? L"open" : k == K_REFRESH ? L"refresh" : k == K_FOLDER ? L"folder" : NULL;
    if (icon) {
        if (lit(it->ref)) ui_round(c, r, dp(8), C_HOVER);
        icon_draw(c->dc, icon, &r, dp(24));
    } else if (k == K_SUPPORT) {
        if (lit(it->ref)) ui_round(c, r, dp(8), C_HOVER);
        ui_text(c->dc, F_TEXT, lit(it->ref) || L.support ? C_TEXT : C_DIM, L"Apoyar CHPLAYER", r, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    } else if (k == K_BACK) {
        if (lit(it->ref)) ui_round(c, r, dp(8), L.view == V_SERIES ? C_SEL : C_HOVER);
        RECT b = { r.left + dp(8), r.top, r.left + dp(32), r.bottom };
        icon_draw(c->dc, L"back", &b, dp(24));
        b = (RECT){ r.left + dp(42), r.top, r.right, r.bottom };
        ui_text(c->dc, F_TEXT, C_TEXT, L"Biblioteca", b, DT_SINGLELINE | DT_VCENTER);
    }
    else if (k == K_HERO) { if (L.view == V_HOME) draw_hero(c, r); }
    else if (k == K_MOVIE) draw_movie(c, it->ref.id, r);
    else if (k == K_SERIES) draw_series(c, it->ref.id, r);
    else if (k == K_EPISODE) draw_episode(c, it->ref.id, r);
    else if (k == K_SEASON) draw_season(c, it->ref.id, r);
    else if (k == K_ALL_MOVIES) draw_link(c, it->ref, r, L.nmovies);
    else if (k == K_ALL_SERIES) draw_link(c, it->ref, r, L.ncards - L.nmovies);
}

static void heading(Canvas *c, int font, const wchar_t *s, int y)
{
    ui_text(c->dc, font, C_TEXT, s, (RECT){ dp(SIDE_DP), y - L.scroll, c->w, y - L.scroll + dp(44) }, DT_SINGLELINE | DT_VCENTER);
}

/* Flechas a los lados de la fila de peliculas, si hay mas por ver. */
static RECT arrow_rect(int right)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    int y = L.row_y - L.scroll + dp(POSTER_H) / 2 - dp(24), x = right ? r.right - dp(60) : dp(12);
    return (RECT){ x, y, x + dp(48), y + dp(48) };
}

static int arrow_on(int right)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    return !in_setup() && L.view == V_HOME && (right ? L.hscroll < L.row_w - r.right : L.hscroll > 0);
}

/* Tarjeta de apoyo: fija en la esquina, bajo los botones; solo sale si se pide. */
static RECT card_rect(int id)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    int x = r.right - dp(SIDE_DP + 340), y = dp(68);
    if (id == D_CLOSE) return (RECT){ x + dp(340 - 46), y + dp(6), x + dp(340 - 6), y + dp(46) };
    if (id == D_OPEN) return (RECT){ x + dp(20), y + dp(148), x + dp(340 - 20), y + dp(190) };
    return (RECT){ x, y, x + dp(340), y + dp(210) };
}

static int card_on(void) { return L.support && !in_setup(); }

static void draw_card(Canvas *c)
{
    RECT r = card_rect(D_BODY), b = card_rect(D_CLOSE);
    ui_round(c, r, dp(12), C_TRACK);
    InflateRect(&r, -1, -1);
    ui_round(c, r, dp(12) - 1, C_PANEL);
    if (L.hover.kind == K_CARD && L.hover.id == D_CLOSE) ui_round(c, b, dp(8), C_SEL);
    icon_draw(c->dc, L"close", &b, dp(24));
    ui_text(c->dc, F_NAME, C_TEXT, L"Apoyar CHPLAYER", (RECT){ r.left + dp(20), r.top + dp(8), b.left, r.top + dp(48) },
            DT_SINGLELINE | DT_VCENTER);
    ui_text(c->dc, F_TEXT, C_PDIM, L"CHPLAYER es gratis y de c\u00f3digo abierto. Si te gusta, puedes apoyar a su autor con una "
            L"donaci\u00f3n. Es voluntario: el programa funciona igual.",
            (RECT){ r.left + dp(20), r.top + dp(54), r.right - dp(20), r.top + dp(142) }, DT_WORDBREAK);
    b = card_rect(D_OPEN);
    ui_round(c, b, dp(6), L.hover.kind == K_CARD && L.hover.id == D_OPEN ? RGB(250, 188, 84) : C_AMBER);
    ui_text(c->dc, F_STRONG, C_BG, L"Abrir GitHub Sponsors", b, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

static RECT thumb_rect(void)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    if (L.total <= r.bottom) return (RECT){ 0, 0, 0, 0 };
    int h = MulDiv(r.bottom, r.bottom, L.total), y;
    if (h < dp(40)) h = dp(40);
    y = MulDiv(r.bottom - h, L.scroll, L.total - r.bottom);
    return (RECT){ r.right - dp(12), y, r.right, y + h };
}

static void paint_library(Canvas *c)
{
    if (L.view != V_SERIES) {
        int y = -L.scroll;
        if (L.view == V_HOME) {
            image_draw(c->dc, L"app_128", dp(SIDE_DP), y + dp(17), dp(34), dp(34));
            ui_text(c->dc, F_NAME, C_TEXT, L"CHPLAYER", (RECT){ dp(SIDE_DP + 48), y, c->w / 2, y + dp(68) }, DT_SINGLELINE | DT_VCENTER);
        }
        if (L.view == V_SEARCH) {
            RECT b = L.search_box;
            OffsetRect(&b, 0, -L.scroll);
            ui_round(c, b, dp(8), C_PANEL);
        }
    } else {
        draw_series_head(c);
    }
    if (L.view == V_HOME && L.nmovies) heading(c, F_SECTION, L"Pel\u00edculas", L.movies_y);
    if (L.view == V_HOME && L.ncards > L.nmovies) heading(c, F_SECTION, L"Series", L.series_y);
    if (L.view == V_MOVIES) heading(c, F_TITLE, L"Pel\u00edculas", dp(68));
    if (L.view == V_ALL_SERIES) heading(c, F_TITLE, L"Series", dp(68));
    int titles = 0;
    for (int i = 0; i < L.nitems; i++) {
        RECT r = on_screen(&L.items[i]);
        titles += L.items[i].ref.kind == K_MOVIE || L.items[i].ref.kind == K_SERIES;
        if (r.bottom < -dp(4) || r.top > c->h + dp(4) || r.right < -dp(4) || r.left > c->w + dp(4)) continue;
        draw_item(c, &L.items[i], r);
    }
    for (int i = 0; i < 2; i++) if (arrow_on(i)) {
        RECT r = arrow_rect(i);
        ui_round(c, r, dp(24), L.hover.kind == K_ARROW && L.hover.id == i ? C_TRACK : C_PANEL);
        ui_chevron(c, (r.left + r.right) / 2, (r.top + r.bottom) / 2, dp(7), i, C_TEXT);
    }
    const wchar_t *msg = !L.ncards ? L.scanning || !L.scan ? L"Buscando videos..." :
        !L.scan->count && L.scan->missing ? L"No se puede abrir alguna carpeta. \u00bfEst\u00e1 conectado el disco?" :
        L"No hay videos en tus carpetas." :
        L.view == V_SEARCH && L.query[0] && !titles ? L"No hay ning\u00fan t\u00edtulo con ese texto." :
        L.view == V_SEARCH && !L.query[0] ? L"Escribe parte del t\u00edtulo de una pel\u00edcula o serie." : NULL;
    if (msg) ui_text(c->dc, F_META, C_DIM, msg, (RECT){ dp(20), c->h / 2 - dp(20), c->w - dp(20), c->h / 2 + dp(60) }, DT_CENTER | DT_WORDBREAK);
}

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    RECT r;
    Canvas c;
    HDC dc = BeginPaint(w, &ps);
    GetClientRect(w, &r);
    if (canvas_begin(&c, dc, r.right, r.bottom)) {
        ui_fill(c.dc, 0, 0, c.w, c.h, C_BG);
        if (in_setup()) paint_setup(&c); else paint_library(&c);
        r = thumb_rect();
        if (r.bottom) {
            r.left += L.hover.kind == K_THUMB || L.drag ? dp(3) : dp(6);
            r.right -= dp(3);
            ui_round(&c, r, dp(5), L.hover.kind == K_THUMB || L.drag ? C_DIM : C_TRACK);
        }
        if (card_on()) draw_card(&c);
        canvas_end(&c, dc);
    }
    EndPaint(w, &ps);
}

/* ---------- Entrada ---------- */

static Ref hit(POINT p)
{
    RECT r = thumb_rect();
    if (r.bottom && p.x >= r.left) return (Ref){ K_THUMB, 0 };
    if (in_setup()) return setup_hit(p);
    if (card_on()) for (int i = D_OPEN; i >= D_BODY; i--) { r = card_rect(i); if (PtInRect(&r, p)) return (Ref){ K_CARD, i }; }
    for (int i = 0; i < 2; i++) { r = arrow_rect(i); if (arrow_on(i) && PtInRect(&r, p)) return (Ref){ K_ARROW, i }; }
    for (int i = 0; i < L.nitems; i++) { r = on_screen(&L.items[i]); if (PtInRect(&r, p)) return L.items[i].ref; }
    return NONE;
}

static void click_setup(int id)
{
    if (id == S_ADD) choose_folder();
    else if (id == S_COVERS) toggle_extra(&L.covers, L"Elige la carpeta donde guardas las portadas");
    else if (id == S_SUBS) toggle_extra(&L.subs, L"Elige la carpeta donde guardas los subt\u00edtulos");
    else if (id == S_BROWSER) choose_browser();
    else if (id == S_DONE) { L.setup = L.scroll = 0; refresh(); }
    else if (id >= S_REMOVE && id - S_REMOVE < L.nroots) { remove_root(id - S_REMOVE); roots_changed(); }
}

static void show_support(int on)
{
    L.support = on;
    L.hover = NONE;
    InvalidateRect(L.wnd, NULL, FALSE);
}

static void activate(Ref r)
{
    RECT c;
    switch (r.kind) {
    case K_SETUP:      click_setup(r.id); break;
    case K_SEARCH:     library_search(); break;
    case K_OPEN:       PostMessageW(GetAncestor(L.wnd, GA_ROOT), WM_KEYDOWN, 'O', 0); break;
    case K_REFRESH:    rescan(); break;
    case K_SUPPORT:    show_support(!L.support); break;
    case K_CARD:
        if (r.id == D_BODY) break;
        show_support(0);
        if (r.id == D_OPEN) browse(SPONSOR_URL, L"");
        break;
    case K_FOLDER:     L.support = 0; L.setup = 1; L.scroll = 0; refresh(); break;
    case K_BACK:       go_back(); break;
    case K_HERO:
    case K_EPISODE:    play_entry(r.id); break;
    case K_MOVIE:      play_entry(L.cards[r.id].first); break;
    case K_SERIES:     open_series(r.id); break;
    case K_SEASON:     L.season = r.id; relayout(); break;
    case K_ALL_MOVIES: open_view(V_MOVIES); break;
    case K_ALL_SERIES: open_view(V_ALL_SERIES); break;
    case K_ARROW:
        GetClientRect(L.wnd, &c);
        set_hscroll(L.hscroll + (r.id ? 1 : -1) * (c.right - dp(200)));
        break;
    }
}

static void select_item(const Item *it)
{
    RECT c, r;
    L.sel = it->ref;
    GetClientRect(L.wnd, &c);
    if (L.view == V_HOME && it->ref.kind == K_MOVIE) {
        r = on_screen(it);
        if (r.left < dp(SIDE_DP)) set_hscroll(L.hscroll - (dp(SIDE_DP) - r.left));
        else if (r.right > c.right - dp(SIDE_DP)) set_hscroll(L.hscroll + r.right - c.right + dp(SIDE_DP));
    }
    r = on_screen(it);
    if (it->r.top < dp(80)) set_scroll(0);
    else if (r.top < dp(16)) set_scroll(L.scroll - (dp(16) - r.top));
    else if (r.bottom > c.bottom - dp(16)) set_scroll(L.scroll + r.bottom - c.bottom + dp(16));
    InvalidateRect(L.wnd, NULL, FALSE);
}

/* Al elemento mas cercano en esa direccion, segun se ve en pantalla. */
static void move_selection(WPARAM k)
{
    const Item *from = find_item(L.sel), *best = NULL;
    long cost = LONG_MAX;
    if (!from) {
        static const int FIRST[] = { K_HERO, K_MOVIE, K_SERIES };
        for (int k2 = 0; k2 < 3; k2++)
            for (int i = 0; i < L.nitems; i++) if (L.items[i].ref.kind == FIRST[k2]) { select_item(&L.items[i]); return; }
        return;
    }
    RECT a = on_screen(from);
    for (int i = 0; i < L.nitems; i++) {
        const Item *it = &L.items[i];
        RECT b = on_screen(it);
        long dx, dy, d;
        if (it == from) continue;
        if (k == VK_LEFT || k == VK_RIGHT) {
            dx = k == VK_RIGHT ? b.left - a.left : a.left - b.left;
            if (dx <= 0 || b.top >= a.bottom || b.bottom <= a.top) continue;
            d = dx + labs(b.top - a.top) * 4;
        } else {
            dy = k == VK_DOWN ? b.top - a.top : a.top - b.top;
            if (dy <= 0 || (k == VK_DOWN ? b.top < a.bottom : b.bottom > a.top)) continue;
            d = dy * 4 + labs(b.left - a.left);
        }
        if (d < cost) { cost = d; best = it; }
    }
    if (best) select_item(best);
    else if (k == VK_DOWN) set_scroll(L.scroll + dp(80));
    else if (k == VK_UP) set_scroll(L.scroll - dp(80));
}

void library_key(WPARAM k)
{
    RECT r;
    GetClientRect(L.wnd, &r);
    if (in_setup()) {
        if (k == VK_RETURN) click_setup(L.nroots ? S_DONE : S_ADD);
        else if (k == VK_ESCAPE && L.nroots) click_setup(S_DONE);
        else if (k == VK_UP || k == VK_DOWN) set_scroll(L.scroll + (k == VK_UP ? -dp(60) : dp(60)));
        return;
    }
    switch (k) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: move_selection(k); break;
    case VK_PRIOR:  set_scroll(L.scroll - r.bottom * 9 / 10); break;
    case VK_NEXT:   set_scroll(L.scroll + r.bottom * 9 / 10); break;
    case VK_HOME:   set_scroll(0); break;
    case VK_END:    set_scroll(L.total); break;
    case VK_RETURN:
        if (card_on() && L.sel.kind == K_SUPPORT) activate((Ref){ K_CARD, D_OPEN });
        else if (find_item(L.sel)) activate(L.sel);
        break;
    case VK_BACK:
    case VK_ESCAPE: if (card_on()) show_support(0); else go_back(); break;
    case VK_F3:     library_search(); break;
    case VK_F5:     rescan(); break;
    case VK_DELETE:
        if (find_item(L.sel) && (L.sel.kind == K_MOVIE || L.sel.kind == K_EPISODE)) {
            const Entry *e = L.sel.kind == K_MOVIE ? entry(L.sel.id) : &L.scan->e[L.sel.id];
            wchar_t *path = _wcsdup(e->path);           /* la lista puede cambiar mientras se pregunta */
            int episode = e->n.is_series;
            if (can_delete(path)) delete_video(path, episode, GetKeyState(VK_SHIFT) < 0);
            free(path);
        }
        break;
    }
}

static LRESULT CALLBACK edit_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_TAB)) return 0;
    if (m == WM_KEYDOWN && wp == VK_ESCAPE) { go_back(); return 0; }
    if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_DOWN || wp == VK_TAB)) {
        for (int i = 0; i < L.nitems; i++)
            if (L.items[i].ref.kind == K_MOVIE || L.items[i].ref.kind == K_SERIES) {
                SetFocus(GetAncestor(w, GA_ROOT));
                select_item(&L.items[i]);
                break;
            }
        return 0;
    }
    return CallWindowProcW(L.edit_base, w, m, wp, lp);
}

static void drag_thumb(int y)
{
    RECT r, t = thumb_rect();
    GetClientRect(L.wnd, &r);
    int room = r.bottom - (t.bottom - t.top);
    if (room > 0) set_scroll(MulDiv(y - L.drag_y, L.total - r.bottom, room));
}

static LRESULT CALLBACK lib_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    switch (m) {
    case WM_PAINT: paint(w); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (L.wnd && LOWORD(lp)) relayout(); return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, C_TEXT);
        SetBkColor((HDC)wp, C_PANEL);
        SetDCBrushColor((HDC)wp, C_PANEL);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_COMMAND:
        if (HIWORD(wp) == EN_CHANGE && L.view == V_SEARCH) {
            GetWindowTextW(L.edit, L.query, 100);
            L.scroll = 0;
            L.sel = NONE;
            relayout();
        }
        return 0;
    case WM_LBUTTONDOWN: {
        RECT t = thumb_rect();
        SetFocus(GetAncestor(w, GA_ROOT));
        if (hit(p).kind == K_THUMB) {
            L.drag = 1;
            L.drag_y = PtInRect(&t, p) ? p.y - t.top : (t.bottom - t.top) / 2;
            SetCapture(w);
            drag_thumb(p.y);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (L.drag) { L.drag = 0; ReleaseCapture(); InvalidateRect(w, NULL, FALSE); }
        else activate(hit(p));
        return 0;
    case WM_CAPTURECHANGED: L.drag = 0; return 0;
    case WM_RBUTTONUP: card_menu(hit(p), p); return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, w, 0 };
        if (L.drag) { drag_thumb(p.y); return 0; }
        Ref h = hit(p);
        TrackMouseEvent(&t);
        if (!same_ref(h, L.hover)) { L.hover = h; InvalidateRect(w, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE: L.hover = NONE; InvalidateRect(w, NULL, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == w) {
            SetCursor(LoadCursorW(NULL, (LPCWSTR)(L.hover.kind == K_NONE || L.hover.kind == K_THUMB ||
                      (L.hover.kind == K_CARD && L.hover.id == D_BODY) ? IDC_ARROW : IDC_HAND)));
            return TRUE;
        }
        break;
    case WM_MOUSEWHEEL:
        if (GetKeyState(VK_SHIFT) < 0) set_hscroll(L.hscroll - GET_WHEEL_DELTA_WPARAM(wp) * dp(176) / WHEEL_DELTA);
        else set_scroll(L.scroll - GET_WHEEL_DELTA_WPARAM(wp) * dp(110) / WHEEL_DELTA);
        return 0;
    case WM_MOUSEHWHEEL: set_hscroll(L.hscroll + GET_WHEEL_DELTA_WPARAM(wp) * dp(176) / WHEEL_DELTA); return 0;
    case WM_SCANNED:
        scan_release(L.scan);
        L.scan = (Scan *)lp;
        L.scanning = 0;
        L.sel = NONE;                   /* los numeros de tarjeta pueden haber cambiado */
        for (int i = 0; i < L.depth; i++) L.back[i].sel = NONE;
        refresh();
        return 0;
    case WM_PROBED: {
        uint64_t key = (uint64_t)(uint32_t)wp << 32 | (uint32_t)lp;
        for (int i = 0; i < CACHE_MAX; i++) if (L.cache[i].key == key) image_drop(&L.cache[i]);
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    }
    return DefWindowProcW(w, m, wp, lp);
}

/* ---------- Vida ---------- */

void library_set_style(void)
{
    for (int i = 0; i < CACHE_MAX; i++) image_drop(&L.cache[i]);    /* van a la medida de la pantalla */
    if (!L.wnd) return;
    SendMessageW(L.edit, WM_SETFONT, (WPARAM)ui_font(F_META), TRUE);
    relayout();
}

void library_set_paused(int paused)
{
    if (paused) { ResetEvent(L.ev_run); return; }
    SetEvent(L.ev_run);
    refresh();                              /* lo que se acaba de ver cambia el destacado */
}

HWND library_create(HWND parent, HINSTANCE inst, library_play_fn play)
{
    WNDCLASSEXW c = {0};
    wchar_t dir[MAX_PATH + 64];
    L.inst = inst;
    L.play = play;
    L.hero = -1;
    CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&L.wic);
    data_path(L"", dir, MAX_PATH + 64);
    CreateDirectoryW(dir, NULL);
    data_path(L"portadas", dir, MAX_PATH + 64);
    CreateDirectoryW(dir, NULL);
    data_path(L"miniaturas", dir, MAX_PATH + 64);
    CreateDirectoryW(dir, NULL);
    InitializeCriticalSection(&L.lock);
    load_roots();
    progress_load();
    L.measure = CreateCompatibleDC(NULL);
    L.scanning = L.nroots > 0;
    c.cbSize = sizeof c;
    c.lpfnWndProc = lib_proc;
    c.hInstance = inst;
    c.lpszClassName = L"CHPLAYER_LIB";
    RegisterClassExW(&c);
    L.wnd = CreateWindowExW(0, c.lpszClassName, NULL, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                            0, 0, 0, 0, parent, NULL, inst, NULL);
    L.ev_quit = CreateEventW(NULL, TRUE, FALSE, NULL);
    L.ev_cmd = CreateEventW(NULL, TRUE, FALSE, NULL);
    L.ev_run = CreateEventW(NULL, TRUE, TRUE, NULL);
    if (L.wnd) {
        L.edit = CreateWindowExW(0, L"EDIT", NULL, WS_CHILD | ES_AUTOHSCROLL, 0, 0, 0, 0, L.wnd, NULL, inst, NULL);
        SendMessageW(L.edit, EM_SETLIMITTEXT, 99, 0);
        SendMessageW(L.edit, WM_SETFONT, (WPARAM)ui_font(F_META), TRUE);
        L.edit_base = (WNDPROC)SetWindowLongPtrW(L.edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);
        L.thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    }
    return L.wnd;
}

void library_shutdown(void)
{
    SetEvent(L.ev_quit);
    if (L.thread) WaitForSingleObject(L.thread, 5000);
    for (int i = 0; i < CACHE_MAX; i++) image_drop(&L.cache[i]);
    if (L.wic) IWICImagingFactory_Release(L.wic);
    DeleteDC(L.measure);
    free(L.items);
}
