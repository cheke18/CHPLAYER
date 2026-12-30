/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* CHPLAYER - reproductor local de video para Windows.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * La interfaz usa solo Win32/GDI; la reproduccion la hace libmpv (FFmpeg).
 * Regla importante: libmpv crea su ventana de video dentro de la nuestra desde
 * otro hilo. Si el hilo de la interfaz se queda esperando a libmpv, ambos se
 * bloquean. Por eso, una vez iniciado, aqui solo se usan llamadas asincronas. */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <commctrl.h>
#define COBJMACROS
#include <shobjidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <objbase.h>
#include <mpv/client.h>
#include "library.h"
#include "images.h"
#include "chsr.h"
#include "progress.h"
#include "ui.h"
#include "names.h"
#include "subs.h"

#define APP_NAME   L"CHPLAYER"
#define WM_MPV     (WM_APP + 1)
#define TIMER_UI   1
#define TIMER_SUBS 2
#define TIMER_FADE 3
#define BAR_DP     132
#define OVER_DP    96           /* la barra superpuesta de pantalla completa es mas baja */
#define OVER_ALPHA 212          /* de 255 */
#define VOL_MAX    200          /* por encima de 100 se amplifica la senal */
#define MAX_TRACKS 128
#define MAX_PATHW  32768
#define ID_TRACK   1000
#define ID_OFF     900
#define ID_LOADSUB 901
#define ID_FINDSUB 902
#define ID_CHSR    903

enum { B_PLAY, B_PREV, B_NEXT, B_BACK, B_FWD, B_MUTE, B_AUDIO, B_SUB, B_INFO, B_FULL, B_COUNT };
enum { DRAG_NONE, DRAG_SEEK, DRAG_VOL };
enum { P_TIME = 1, P_DUR, P_PAUSE, P_VOL, P_MUTE, P_TITLE, P_IDLE, P_TRACKS, P_EOF, P_PATH, P_VW, P_VH };

typedef struct {
    int64_t id;
    char type;              /* 'v', 'a' o 's' */
    int spanish;
    int selected;
    wchar_t label[256];
} Track;

static struct {
    HINSTANCE inst;
    HWND main, video, lib, tips, back;
    HWND bar, docked, over; /* bar: la que se usa ahora, bajo el video o superpuesta */
    mpv_handle *mpv;
    int dpi;
    double time, duration, volume;
    int paused, muted, idle, eof;
    Track tracks[MAX_TRACKS];
    int ntracks;
    RECT btn[B_COUNT], seek, vol, info;
    int hover, drag;
    double drag_pos;
    int fullscreen, bar_visible, alpha, menu_open;
    DWORD moved_at, vol_until;
    POINT last_mouse;
    WINDOWPLACEMENT placement;
    int closing, subs_off;  /* subs_off: el usuario los desactivo */
    wchar_t path[2048];     /* archivo en reproduccion */
    wchar_t name[340], year[8];
    double seen_pos, seen_dur;              /* lo ultimo que se supo de ese archivo */
    DWORD saved_at;
    int vw, vh, back_hot;
} g;

static const wchar_t *const BTN_TIP[B_COUNT] = {
    L"Reproducir o pausar (Espacio)", L"Anterior (Re P\u00e1g)", L"Siguiente (Av P\u00e1g)",
    L"Retroceder 10 segundos (\u2190)", L"Avanzar 10 segundos (\u2192)", L"Silencio (M)",
    L"Audio (A)", L"Subt\u00edtulos (S)",
    L"Informaci\u00f3n del archivo (I)", L"Pantalla completa (F)"
};

/* ---------- Texto ---------- */

char *to_utf8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = n > 0 ? malloc(n) : NULL;
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

static void from_utf8(const char *s, wchar_t *out, int cap)
{
    wchar_t *w = NULL;
    int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
    out[0] = 0;
    if (n > 0 && (w = malloc(n * sizeof *w))) {
        MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, n);
        lstrcpynW(out, w, cap);
        free(w);
    }
}

static void format_time(double t, wchar_t *out, int cap)
{
    int s = t > 0 ? (int)t : 0;
    if (s >= 3600)
        _snwprintf(out, cap, L"%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else
        _snwprintf(out, cap, L"%d:%02d", s / 60, s % 60);
    out[cap - 1] = 0;
}

/* ---------- Ordenes a libmpv ---------- */

static void cmd(const char *a, const char *b, const char *c)
{
    const char *args[] = { a, b, c, NULL };
    if (g.mpv && !g.closing) mpv_command_async(g.mpv, 0, args);
}

static void toggle_pause(void)
{
    if (g.eof) {
        cmd("seek", "0", "absolute");
        cmd("set", "pause", "no");
    } else {
        cmd("cycle", "pause", NULL);
    }
}

static void seek_to(double t)
{
    char buf[64];
    snprintf(buf, sizeof buf, "%.3f", t);
    cmd("seek", buf, "absolute");
}

static void set_volume(double v)
{
    char buf[32];
    if (v < 0) v = 0;
    if (v > VOL_MAX) v = VOL_MAX;
    snprintf(buf, sizeof buf, "%.0f", v);
    cmd("set", "volume", buf);
}

/* Avisa en la barra y, como puede estar oculta, tambien sobre la pelicula. */
static void volume_changed(void)
{
    char buf[40];
    g.vol_until = GetTickCount() + 1500;
    if (g.idle) return;
    if (g.muted) strcpy(buf, "Silencio");
    else snprintf(buf, sizeof buf, "Volumen %.0f %%", g.volume);
    cmd("show-text", buf, "1200");
}

/* Rueda: 5 % por muesca. Las ruedas finas y los paneles tactiles mandan fracciones. */
static void wheel(int delta)
{
    static int rest;
    if ((rest > 0) != (delta > 0)) rest = 0;
    rest += delta;
    int n = rest / WHEEL_DELTA;
    if (!n) return;
    rest -= n * WHEEL_DELTA;
    char buf[16];
    snprintf(buf, sizeof buf, "%d", n * 5);
    cmd("add", "volume", buf);
}

static void layout(void);

/* La biblioteca ocupa toda la ventana cuando no se reproduce nada. */
static void show_library(int show)
{
    ShowWindow(g.lib, show ? SW_SHOWNA : SW_HIDE);
    ShowWindow(g.video, show ? SW_HIDE : SW_SHOWNA);
    library_set_paused(!show);
    layout();
}

/* Para "Seguir viendo" y "Visto" en la biblioteca. */
static void save_progress(void)
{
    if (g.seen_pos > 0) progress_set(g.path, g.seen_pos, g.seen_dur);
    g.saved_at = GetTickCount();
}

/* Guarda por donde ibas, salvo que el video ya haya terminado. */
static void remember_position(void)
{
    if (g.idle) return;
    save_progress();
    if (g.eof || (g.seen_dur > 0 && g.seen_pos >= g.seen_dur * 0.92)) cmd("delete-watch-later-config", NULL, NULL);
    else cmd("write-watch-later-config", NULL, NULL);
}

static void back_to_library(void)
{
    if (g.idle) return;
    remember_position();
    cmd("stop", NULL, NULL);
}

static void change_video(const char *order)
{
    remember_position();
    cmd(order, NULL, NULL);
}

static void show_info(void)
{
    const char *args[] = { "expand-properties", "show-text",
        "${filename}\n"
        "Formato: ${file-format}   Tamaño: ${file-size}\n"
        "Video: ${video-codec}\n"
        "Resolución: ${video-params/w}x${video-params/h}   ${container-fps} fps\n"
        "Color: ${video-params/primaries} / ${video-params/gamma}   ${video-params/pixelformat}\n"
        "Decodificación por hardware: ${hwdec-current}\n"
        "Audio: ${audio-codec}   ${audio-params/channels}   ${audio-params/samplerate} Hz",
        "8000", NULL };
    if (g.mpv && !g.closing && !g.idle) mpv_command_async(g.mpv, 0, args);
}

/* Solo se abren archivos que existen en el equipo o en la red local (SMB). */
static int open_file(const wchar_t *path, int append)
{
    wchar_t *full = malloc(MAX_PATHW * sizeof *full);
    DWORD n = full ? GetFullPathNameW(path, MAX_PATHW, full, NULL) : 0;
    DWORD attr = n && n < MAX_PATHW ? GetFileAttributesW(full) : INVALID_FILE_ATTRIBUTES;
    int ok = attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
    if (ok) {
        char *u = to_utf8(full);
        if (u) {
            if (!append) remember_position();
            cmd("loadfile", u, append ? "append" : "replace");
            if (!append) { cmd("set", "pause", "no"); show_library(0); }
        }
        free(u);
    }
    free(full);
    return ok;
}

static void open_or_warn(const wchar_t *path)
{
    if (!open_file(path, 0))
        MessageBoxW(g.main, L"No se encontr\u00f3 ese archivo en el equipo.", APP_NAME, MB_ICONWARNING);
}

static int pick_file(const wchar_t *title, const wchar_t *filter, wchar_t *out, int cap)
{
    OPENFILENAMEW of = {0};
    of.lStructSize = sizeof of;
    out[0] = 0;
    of.hwndOwner = g.main;
    of.lpstrTitle = title;
    of.lpstrFilter = filter;
    of.lpstrFile = out;
    of.nMaxFile = cap;
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_EXPLORER;
    return GetOpenFileNameW(&of);
}

static void open_dialog(void)
{
    static wchar_t path[MAX_PATHW];
    if (pick_file(L"Abrir video",
            L"Video\0*.mkv;*.mp4;*.m4v;*.avi;*.mov;*.webm;*.wmv;*.flv;*.mpg;*.mpeg;*.ts;*.m2ts;*.mts;"
            L"*.vob;*.ogv;*.ogm;*.3gp;*.rm;*.rmvb;*.asf;*.divx;*.mxf;*.y4m;*.ivf\0"
            L"Todos los archivos\0*.*\0", path, MAX_PATHW))
        open_or_warn(path);
}

/* Siempre empieza en la carpeta del video. GetOpenFileName no sirve: a veces prefiere la ultima usada. */
static void load_subtitle_dialog(void)
{
    static const COMDLG_FILTERSPEC F[] = {
        { L"Subt\u00edtulos", L"*.srt;*.ass;*.ssa;*.sub;*.idx;*.vtt;*.sup;*.smi" }, { L"Todos los archivos", L"*.*" } };
    IFileOpenDialog *d = NULL;
    IShellItem *it = NULL;
    PWSTR path = NULL;
    DWORD opt = 0;
    wchar_t dir[2048], *slash;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                (void **)&d))) return;
    IFileOpenDialog_GetOptions(d, &opt);
    IFileOpenDialog_SetOptions(d, opt | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    IFileOpenDialog_SetFileTypes(d, 2, F);
    IFileOpenDialog_SetTitle(d, L"Cargar subt\u00edtulos");
    wcscpy(dir, g.path);
    for (wchar_t *c = dir; *c; c++) if (*c == L'/') *c = L'\\';
    if ((slash = wcsrchr(dir, L'\\'))) {
        slash[slash > dir && slash[-1] == L':'] = 0;            /* "C:\\" conserva la barra */
        if (SUCCEEDED(SHCreateItemFromParsingName(dir, NULL, &IID_IShellItem, (void **)&it))) {
            IFileOpenDialog_SetFolder(d, it);
            IShellItem_Release(it);
        }
    }
    it = NULL;
    if (SUCCEEDED(IFileOpenDialog_Show(d, g.main)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &it)))
        IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &path);
    if (it) IShellItem_Release(it);
    IFileOpenDialog_Release(d);
    if (path) {
        char *u = to_utf8(path);
        if (u) cmd("sub-add", u, "select");
        g.subs_off = 0;
        free(u);
        CoTaskMemFree(path);
    }
}

/* ---------- Pistas ---------- */

static const mpv_node *node_get(const mpv_node *map, const char *key)
{
    if (map->format != MPV_FORMAT_NODE_MAP) return NULL;
    for (int i = 0; i < map->u.list->num; i++)
        if (!strcmp(map->u.list->keys[i], key)) return &map->u.list->values[i];
    return NULL;
}

static const char *node_str(const mpv_node *map, const char *key)
{
    const mpv_node *n = node_get(map, key);
    return n && n->format == MPV_FORMAT_STRING ? n->u.string : NULL;
}

static int64_t node_int(const mpv_node *map, const char *key)
{
    const mpv_node *n = node_get(map, key);
    if (!n) return 0;
    if (n->format == MPV_FORMAT_INT64) return n->u.int64;
    if (n->format == MPV_FORMAT_FLAG) return n->u.flag;
    return 0;
}

static const wchar_t *language_name(const char *code)
{
    static const struct { const char *code; const wchar_t *name; } L[] = {
        {"es", L"Espa\u00f1ol"}, {"spa", L"Espa\u00f1ol"}, {"en", L"Ingl\u00e9s"}, {"eng", L"Ingl\u00e9s"},
        {"fr", L"Franc\u00e9s"}, {"fre", L"Franc\u00e9s"}, {"fra", L"Franc\u00e9s"},
        {"de", L"Alem\u00e1n"}, {"ger", L"Alem\u00e1n"}, {"deu", L"Alem\u00e1n"},
        {"it", L"Italiano"}, {"ita", L"Italiano"}, {"pt", L"Portugu\u00e9s"}, {"por", L"Portugu\u00e9s"},
        {"ja", L"Japon\u00e9s"}, {"jpn", L"Japon\u00e9s"}, {"ko", L"Coreano"}, {"kor", L"Coreano"},
        {"zh", L"Chino"}, {"chi", L"Chino"}, {"zho", L"Chino"}, {"ru", L"Ruso"}, {"rus", L"Ruso"},
    };
    for (size_t i = 0; code && i < sizeof L / sizeof *L; i++)
        if (!_stricmp(code, L[i].code)) return L[i].name;
    return NULL;
}

static void update_tracks(const mpv_node *list)
{
    g.ntracks = 0;
    if (list->format != MPV_FORMAT_NODE_ARRAY) return;
    for (int i = 0; i < list->u.list->num && g.ntracks < MAX_TRACKS; i++) {
        const mpv_node *m = &list->u.list->values[i];
        const char *type = node_str(m, "type"), *lang = node_str(m, "lang");
        const char *title = node_str(m, "title"), *codec = node_str(m, "codec");
        const wchar_t *known = language_name(lang);
        wchar_t wl[32], wt[128], wc[32], ch[24] = L"";
        Track *t = &g.tracks[g.ntracks];
        if (!type) continue;
        t->id = node_int(m, "id");
        t->type = type[0];
        t->spanish = lang && !_strnicmp(lang, "es", 2) && (!lang[2] || lang[2] == '-' || !_stricmp(lang, "esp"));
        if (lang && !_stricmp(lang, "spa")) t->spanish = 1;
        t->selected = (int)node_int(m, "selected");
        from_utf8(lang, wl, 32);
        from_utf8(title, wt, 128);
        from_utf8(codec, wc, 32);
        int channels = (int)node_int(m, "demux-channel-count");
        if (type[0] == 'a' && channels > 0) _snwprintf(ch, 23, channels == 1 ? L", %d canal" : L", %d canales", channels);
        _snwprintf(t->label, 255, L"%d. %ls%ls%ls (%ls%ls)", (int)t->id,
                   known ? known : wl[0] ? wl : L"Sin idioma",
                   wt[0] ? L" - " : L"", wt, wc, ch);
        t->label[255] = 0;
        g.ntracks++;
    }
}

/* Lo que dice el nombre del archivo que se esta viendo. */
static void parse_path(ParsedName *n)
{
    wchar_t *p = _wcsdup(g.path), *name, *dir = L"", *up = L"", *s;
    memset(n, 0, sizeof *n);
    if (!p) return;
    for (s = p; *s; s++) if (*s == L'/') *s = L'\\';
    name = p;
    if ((s = wcsrchr(p, L'\\'))) {
        name = s + 1;
        *s = 0;
        if ((s = wcsrchr(p, L'\\'))) {
            dir = s + 1;
            *s = 0;
            if ((s = wcsrchr(p, L'\\'))) up = s + 1;
        }
    }
    if ((s = wcsrchr(name, L'.'))) *s = 0;
    parse_name(name, dir, up, n);
    free(p);
}

/* Titulo y ano para la barra. */
static void name_video(void)
{
    ParsedName n;
    parse_path(&n);
    if (!n.is_series) lstrcpynW(g.name, n.title, 340);
    else _snwprintf(g.name, 339, n.ep_title[0] ? L"%ls \u00b7 T%d E%d \u00b7 %ls" : L"%ls \u00b7 T%d E%d",
                    n.title, n.season, n.episode, n.ep_title);
    g.name[339] = 0;
    g.year[0] = 0;
    if (n.year) _snwprintf(g.year, 8, L"%d", n.year);
}

/* Abre en el navegador la busqueda del video que se esta viendo. */
static void find_subtitles(void)
{
    ParsedName n;
    parse_path(&n);
    library_search_subs(n.title, n.is_series ? 0 : n.year, n.season, n.episode);
}

/* Perfil de CHSR recien elegido. */
static void preset_message(const wchar_t *name)
{
    wchar_t t[160];
    if (g.idle) return;
    _snwprintf(t, 159, L"Perfil: %ls", name);
    t[159] = 0;
    char *u = to_utf8(t);
    if (u) cmd("show-text", u, "2000");
    free(u);
}

static int bar_height(void) { return dp(g.fullscreen ? OVER_DP : BAR_DP); }

/* Panel de bocinas de CHSR, encima del boton de audio. */
static void toggle_speakers(void)
{
    const RECT *b = &g.btn[B_AUDIO];
    RECT r;
    GetClientRect(g.main, &r);
    POINT p = { r.right - dp(270), r.bottom - dp(20) };         /* en la biblioteca no hay barra */
    if (!g.idle) p = (POINT){ (b->left + b->right) / 2, r.bottom - bar_height() - dp(4) };
    ClientToScreen(g.main, &p);
    chsr_panel_toggle(p);
}

static void track_menu(char type)
{
    HMENU menu = CreatePopupMenu();
    int any = 0, count = 0;
    POINT p;
    for (int i = 0; i < g.ntracks; i++) {
        wchar_t text[520], *d = text;
        if (g.tracks[i].type != type) continue;
        for (const wchar_t *s = g.tracks[i].label; *s; s++) {   /* & es especial en los menus */
            if (*s == L'&') *d++ = L'&';
            *d++ = *s;
        }
        *d = 0;
        AppendMenuW(menu, MF_STRING | (g.tracks[i].selected ? MF_CHECKED : 0), ID_TRACK + i, text);
        any |= g.tracks[i].selected;
        count++;
    }
    if (!count)
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    type == 'a' ? L"No hay pistas de audio" : L"No hay subt\u00edtulos");
    else
        AppendMenuW(menu, MF_STRING | (any ? 0 : MF_CHECKED), ID_OFF, L"Desactivar");
    if (type == 'a' && chsr_available()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING | (chsr_panel_visible() ? MF_CHECKED : 0), ID_CHSR, L"Bocinas (CHSR)\tC");
    }
    if (type == 's') {
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING | (g.idle ? MF_GRAYED : 0), ID_LOADSUB, L"Cargar archivo de subt\u00edtulos...");
        AppendMenuW(menu, MF_STRING | (g.path[0] && !g.idle ? 0 : MF_GRAYED), ID_FINDSUB,
                    L"Buscar en OpenSubtitles (abre el navegador)");
    }
    /* Se copian los ids: la lista puede cambiar mientras el menu esta abierto. */
    int64_t ids[MAX_TRACKS];
    for (int i = 0; i < g.ntracks; i++) ids[i] = g.tracks[i].id;
    GetCursorPos(&p);
    g.menu_open = 1;
    int sel = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN, p.x, p.y, 0, g.main, NULL);
    g.menu_open = 0;
    DestroyMenu(menu);
    const char *prop = type == 'a' ? "aid" : "sid";
    if (type == 's' && (sel == ID_OFF || sel >= ID_TRACK)) g.subs_off = sel == ID_OFF;
    if (sel == ID_CHSR) {
        toggle_speakers();
    } else if (sel == ID_OFF) {
        cmd("set", prop, "no");
    } else if (sel == ID_LOADSUB) {
        load_subtitle_dialog();
    } else if (sel == ID_FINDSUB) {
        find_subtitles();
    } else if (sel >= ID_TRACK && sel < ID_TRACK + MAX_TRACKS) {
        char buf[32];
        snprintf(buf, sizeof buf, "%d", (int)ids[sel - ID_TRACK]);
        cmd("set", prop, buf);
    }
}

/* ---------- Ventana y pantalla completa ---------- */

static void bar_layout(int w);

/* En pantalla completa la barra flota sobre el video, que asi nunca cambia de tamano. */
static void layout(void)
{
    RECT r;
    GetClientRect(g.main, &r);
    int h = bar_height(), below = !g.idle && !g.fullscreen;
    if (h > r.bottom) h = r.bottom;
    g.bar = g.fullscreen ? g.over : g.docked;
    MoveWindow(g.video, 0, 0, r.right, r.bottom - (below ? h : 0), TRUE);
    MoveWindow(g.lib, 0, 0, r.right, r.bottom, TRUE);
    if (g.fullscreen) {
        POINT p = { 0, r.bottom - h };
        ClientToScreen(g.main, &p);
        SetWindowPos(g.over, NULL, p.x, p.y, r.right, h, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        MoveWindow(g.docked, 0, r.bottom - h, r.right, h, TRUE);
    }
    ShowWindow(g.docked, below ? SW_SHOWNA : SW_HIDE);
    bar_layout(r.right);
    InvalidateRect(g.bar, NULL, FALSE);
}

/* Al mostrarla hay que subirla: Windows puede haber dejado la ventana principal por encima. */
static void show_popup(HWND w, int show)
{
    if (show) SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else ShowWindow(w, SW_HIDE);
}

/* Aparece y se va con un fundido corto. */
static void show_overlay(int show)
{
    if (show == g.bar_visible) return;
    g.bar_visible = show;
    SetTimer(g.main, TIMER_FADE, 15, NULL);
}

static void fade_step(void)
{
    g.alpha += g.bar_visible ? 40 : -30;
    if (g.alpha <= 0 || g.alpha >= OVER_ALPHA) {
        g.alpha = g.alpha <= 0 ? 0 : OVER_ALPHA;
        KillTimer(g.main, TIMER_FADE);
    }
    SetLayeredWindowAttributes(g.over, 0, (BYTE)g.alpha, LWA_ALPHA);
    if (!!g.alpha != !!IsWindowVisible(g.over)) show_popup(g.over, g.alpha > 0);
}

/* Boton redondo de volver, encima del video. Es una ventana aparte porque el video tapa a las demas. */
static void draw_back(void)
{
    int d = dp(48);
    Canvas c;
    RECT all = { 0, 0, d, d };
    HDC screen = GetDC(NULL);
    if (canvas_begin(&c, screen, d, d)) {
        POINT zero = { 0, 0 };
        SIZE size = { d, d };
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 240, AC_SRC_ALPHA };
        ui_round(&c, all, d, RGB(255, 255, 255));       /* de aqui sale la transparencia */
        GdiFlush();
        BYTE *mask = malloc(d * d);
        for (int i = 0; mask && i < d * d; i++) mask[i] = (BYTE)c.px[i];
        ui_fill(c.dc, 0, 0, d, d, g.back_hot ? C_SEL : C_BG);
        icon_draw(c.dc, L"back", &all, dp(24));
        GdiFlush();
        for (int i = 0; mask && i < d * d; i++) {
            DWORD p = c.px[i], a = mask[i];
            c.px[i] = a << 24 | (p >> 16 & 255) * a / 255 << 16 | (p >> 8 & 255) * a / 255 << 8 | (p & 255) * a / 255;
        }
        UpdateLayeredWindow(g.back, screen, NULL, &size, c.dc, &zero, 0, &bf, ULW_ALPHA);
        free(mask);
        canvas_end(&c, NULL);
    }
    ReleaseDC(NULL, screen);
}

/* Se ve con el raton en movimiento; fuera de pantalla completa, tambien en pausa. */
static void update_back(int awake)
{
    POINT p = { dp(24), dp(24) };
    int show = !g.idle && !IsIconic(g.main) && (awake || (!g.fullscreen && g.paused));
    if (show) {
        ClientToScreen(g.main, &p);
        SetWindowPos(g.back, NULL, p.x, p.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (show != !!IsWindowVisible(g.back)) show_popup(g.back, show);
}

static LRESULT CALLBACK back_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONUP: back_to_library(); return 0;
    case WM_MOUSEWHEEL: return SendMessageW(g.main, m, wp, lp);
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, w, 0 };
        TrackMouseEvent(&t);
        if (!g.back_hot) { g.back_hot = 1; draw_back(); }
        return 0;
    }
    case WM_MOUSELEAVE: g.back_hot = 0; draw_back(); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void toggle_fullscreen(void)
{
    LONG_PTR style = GetWindowLongPtrW(g.main, GWL_STYLE);
    g.fullscreen = !g.fullscreen;
    KillTimer(g.main, TIMER_FADE);
    show_popup(g.over, 0);
    show_popup(g.back, 0);
    g.bar_visible = g.alpha = g.drag = 0;
    g.hover = -1;
    if (g.fullscreen) {
        MONITORINFO mi = { .cbSize = sizeof mi };
        g.placement.length = sizeof g.placement;
        GetWindowPlacement(g.main, &g.placement);
        GetMonitorInfoW(MonitorFromWindow(g.main, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongPtrW(g.main, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(g.main, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED);        /* con NOOWNERZORDER taparia a la barra y al boton */
    } else {
        SetWindowLongPtrW(g.main, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g.main, &g.placement);
        SetWindowPos(g.main, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    layout();
}

/* Con el raton quieto se esconden el boton de volver, el cursor y, en pantalla completa, la barra. */
static void update_controls(void)
{
    POINT p;
    RECT r;
    GetCursorPos(&p);
    GetWindowRect(g.main, &r);
    int inside = PtInRect(&r, p), panel = chsr_panel_visible();
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    int mine = pid == GetCurrentProcessId() && IsWindowEnabled(g.main);     /* sin otro programa ni un dialogo delante */
    /* Un roce de la mesa no cuenta como movimiento. */
    if (abs(p.x - g.last_mouse.x) + abs(p.y - g.last_mouse.y) > dp(3)) {
        g.last_mouse = p;
        if (inside) g.moved_at = GetTickCount();
    }
    /* Sobre la barra se espera algo mas, para dar tiempo a elegir. */
    int on_bar = g.fullscreen && g.bar_visible && p.y >= r.bottom - bar_height();
    int awake = inside && mine && GetTickCount() - g.moved_at < (on_bar ? 4000u : 2000u);
    update_back(awake);
    if (!g.fullscreen) return;
    if (!awake && inside && mine && WindowFromPoint(p) == g.video && !g.idle) SetCursor(NULL);
    show_overlay(!g.idle && !IsIconic(g.main) && (awake || g.drag || g.menu_open || panel));
}

/* ---------- Barra de controles ---------- */

static void bar_layout(int w)
{
    static const int MID[] = { B_PREV, B_BACK, B_PLAY, B_FWD, B_NEXT };
    int b = dp(44), big = dp(g.fullscreen ? 60 : 72), cy = dp(g.fullscreen ? 56 : 72), y = cy - b / 2, x = w - dp(20);
    g.seek = (RECT){ 0, 0, w, dp(20) };
    for (int i = B_FULL; i >= B_AUDIO; i--) {
        g.btn[i] = (RECT){ x - b, y, x, y + b };
        x -= b + dp(4);
    }
    g.vol = (RECT){ x - dp(112), y, x - dp(12), y + b };
    x = g.vol.left - dp(8);
    g.btn[B_MUTE] = (RECT){ x - b, y, x, y + b };
    int total = 4 * b + big + 4 * dp(14), left = (w - total) / 2, limit = x - b - dp(16) - total;
    if (left > limit) left = limit;             /* ventana estrecha: el grupo central se corre */
    g.info = (RECT){ dp(32), cy - dp(g.fullscreen ? 32 : 36), left - dp(16), cy + dp(36) };
    for (int i = 0; i < 5; i++) {
        int d = MID[i] == B_PLAY ? big : b;
        g.btn[MID[i]] = (RECT){ left, y + b / 2 - d / 2, left + d, y + b / 2 - d / 2 + d };
        left += d + dp(14);
    }
    for (int i = 0; g.tips && i < B_COUNT; i++) {
        TTTOOLINFOW t = { .cbSize = TTTOOLINFOW_V1_SIZE, .hwnd = g.bar, .uId = i, .rect = g.btn[i] };
        SendMessageW(g.tips, TTM_NEWTOOLRECTW, 0, (LPARAM)&t);
    }
}

static const wchar_t *button_icon(int b)
{
    int subs = 0;
    switch (b) {
    case B_PLAY:  return g.paused || g.idle || g.eof ? L"play" : L"pause";
    case B_PREV:  return L"previous";
    case B_NEXT:  return L"next";
    case B_BACK:  return L"back10";
    case B_FWD:   return L"forward10";
    case B_MUTE:  return g.muted || g.volume < 1 ? L"mute" : g.volume < 50 ? L"volume_low" : L"volume";
    case B_AUDIO: return L"audio";
    case B_INFO:  return L"info";
    case B_FULL:  return g.fullscreen ? L"fullscreen_exit" : L"fullscreen";
    }
    for (int i = 0; i < g.ntracks; i++) subs |= g.tracks[i].type == 's' && g.tracks[i].selected;
    return subs || g.idle ? L"subtitles" : L"subtitles_off";
}

/* Posicion en la barra de volumen; cerca del 100 % se queda en 100. */
static void volume_at(double f)
{
    double v = f * VOL_MAX;
    set_volume(v > 94 && v < 106 ? 100 : v);
}

static void draw_slider(Canvas *c, int l, int r, int cy, double f, int knob)
{
    int h = dp(2);
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    int x = l + (int)((r - l) * f);
    ui_round(c, (RECT){ l, cy - h, r, cy + h }, h, C_TRACK);
    ui_round(c, (RECT){ l, cy - h, x, cy + h }, h, C_AMBER);
    int k = x < l + knob ? l + knob : x > r - knob ? r - knob : x;
    ui_round(c, (RECT){ k - knob, cy - knob, k + knob, cy + knob }, knob, RGB(255, 255, 255));
}

static int text_fits(HDC dc, int font, const wchar_t *s, int w)
{
    SIZE z;
    HGDIOBJ old = SelectObject(dc, ui_font(font));
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &z);
    SelectObject(dc, old);
    return z.cx <= w;
}

/* "1927 · 4K · 1:04:12 de 2:33:00", o el volumen mientras cambia. */
static void info_line(double shown, int full, wchar_t *out, int cap)
{
    wchar_t a[32], b[32], q[16] = L"";
    if ((int)(g.vol_until - GetTickCount()) > 0) {
        if (g.muted) lstrcpynW(out, L"Silencio", cap);
        else _snwprintf(out, cap, L"Volumen %d %%", (int)(g.volume + 0.5));
        return;
    }
    if (g.vw && g.vh) quality_label(g.vw, g.vh, q, 16);
    format_time(shown, a, 32);
    format_time(g.duration, b, 32);
    if (!full) { _snwprintf(out, cap, L"%ls de %ls", a, b); return; }
    _snwprintf(out, cap, L"%ls%ls%ls%ls%ls de %ls", g.year, g.year[0] ? L" \u00b7 " : L"", q, q[0] ? L" \u00b7 " : L"", a, b);
    out[cap - 1] = 0;
}

static void paint_bar(HWND w)
{
    PAINTSTRUCT ps;
    RECT r;
    Canvas c;
    HDC dc = BeginPaint(w, &ps);
    GetClientRect(w, &r);
    if (canvas_begin(&c, dc, r.right, r.bottom)) {
        wchar_t line[120];
        ui_fill(c.dc, 0, 0, r.right, r.bottom, C_BG);
        double shown = g.drag == DRAG_SEEK ? g.drag_pos * g.duration : g.time;
        draw_slider(&c, 0, r.right, dp(8), g.duration > 0 ? shown / g.duration : 0, dp(7));
        int mid = (g.vol.left + g.vol.right) / 2, cy = (g.vol.top + g.vol.bottom) / 2;
        draw_slider(&c, g.vol.left, g.vol.right, cy, g.muted ? 0 : g.volume / VOL_MAX, dp(6));
        ui_fill(c.dc, mid, cy + dp(9), mid + dp(1), cy + dp(14), C_DIM);        /* marca del 100 % */
        if (!g.muted && g.volume > 100) {
            int x = g.vol.left + (int)((g.vol.right - g.vol.left) * g.volume / VOL_MAX) - dp(6);
            if (x > g.vol.right - dp(12)) x = g.vol.right - dp(12);
            ui_fill(c.dc, mid, cy - dp(2), x, cy + dp(2), RGB(226, 84, 58));
        }
        for (int i = 0; i < B_COUNT; i++) {
            RECT q = g.btn[i];
            if (i == B_PLAY) {
                ui_round(&c, q, dp(36), C_AMBER);
                InflateRect(&q, -dp(3), -dp(3));
                ui_round(&c, q, dp(36), g.hover == i ? C_TRACK : C_SEL);
            } else if (g.hover == i) {
                ui_round(&c, q, dp(8), C_HOVER);
            }
            icon_draw(c.dc, button_icon(i), &q, dp(i == B_PLAY ? 32 : 24));
        }
        info_line(shown, 1, line, 120);
        if (!text_fits(c.dc, F_TEXT, line, g.info.right - g.info.left)) info_line(shown, 0, line, 120);
        RECT t = { g.info.left, g.info.top, g.info.right, g.info.top + dp(38) };
        if (t.right > t.left + dp(60)) {
            int big = text_fits(c.dc, F_TITLE, g.name, t.right - t.left);
            ui_text(c.dc, big ? F_TITLE : F_NAME, C_TEXT, g.name, t, DT_SINGLELINE | DT_VCENTER);
            t.top = t.bottom;
            t.bottom = t.top + dp(24);
            ui_text(c.dc, F_TEXT, !g.muted && g.volume > 100 && (int)(g.vol_until - GetTickCount()) > 0 ?
                    RGB(240, 110, 84) : C_PDIM, line, t, DT_SINGLELINE | DT_VCENTER);
        }
        canvas_end(&c, dc);
    }
    EndPaint(w, &ps);
}

static double slider_pos(const RECT *r, int x)
{
    double f = r->right > r->left ? (double)(x - r->left) / (r->right - r->left) : 0;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

static void press(int b)
{
    switch (b) {
    case B_PLAY:  toggle_pause(); break;
    case B_PREV:  change_video("playlist-prev"); break;
    case B_NEXT:  change_video("playlist-next"); break;
    case B_MUTE:  cmd("cycle", "mute", NULL); break;
    case B_BACK:  cmd("seek", "-10", NULL); break;
    case B_FWD:   cmd("seek", "10", NULL); break;
    case B_AUDIO: track_menu('a'); break;
    case B_SUB:   track_menu('s'); break;
    case B_INFO:  show_info(); break;
    case B_FULL:  toggle_fullscreen(); break;
    }
}

static LRESULT CALLBACK bar_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    switch (m) {
    case WM_PAINT: paint_bar(w); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: if (w == g.over) return MA_NOACTIVATE; break;
    case WM_MOUSEWHEEL: return SendMessageW(g.main, m, wp, lp);
    case WM_LBUTTONDOWN:
        SetFocus(g.main);
        if (PtInRect(&g.seek, p) && g.duration > 0) {
            g.drag = DRAG_SEEK;
            g.drag_pos = slider_pos(&g.seek, p.x);
        } else if (PtInRect(&g.vol, p)) {
            g.drag = DRAG_VOL;
            volume_at(slider_pos(&g.vol, p.x));
        }
        if (g.drag) SetCapture(w);
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        int h = -1;
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, w, 0 };
        TrackMouseEvent(&t);
        if (g.drag == DRAG_SEEK) g.drag_pos = slider_pos(&g.seek, p.x);
        else if (g.drag == DRAG_VOL) volume_at(slider_pos(&g.vol, p.x));
        else for (int i = 0; i < B_COUNT; i++) if (PtInRect(&g.btn[i], p)) h = i;
        if (h != g.hover || g.drag) { g.hover = h; InvalidateRect(w, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE: g.hover = -1; InvalidateRect(w, NULL, FALSE); return 0;
    case WM_LBUTTONUP:
        if (g.drag) {
            if (g.drag == DRAG_SEEK) {
                g.time = g.drag_pos * g.duration;
                seek_to(g.time);
            }
            g.drag = DRAG_NONE;
            ReleaseCapture();
            InvalidateRect(w, NULL, FALSE);
        } else {
            for (int i = 0; i < B_COUNT; i++) if (PtInRect(&g.btn[i], p)) { press(i); break; }
        }
        return 0;
    case WM_CAPTURECHANGED: g.drag = DRAG_NONE; return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static LRESULT CALLBACK video_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(w, &ps);
        GetClientRect(w, &r);
        ui_fill(dc, 0, 0, r.right, r.bottom, 0);
        EndPaint(w, &ps);
        return 0;
    }
    /* libmpv desactiva su ventana hija, asi que el raton llega a esta. */
    switch (m) {
    case WM_LBUTTONDOWN: SetFocus(g.main); return 0;
    case WM_MOUSEWHEEL: return SendMessageW(g.main, m, wp, lp);
    case WM_LBUTTONDBLCLK: toggle_fullscreen(); return 0;
    case WM_RBUTTONUP: if (!g.idle) toggle_pause(); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

/* ---------- Eventos de libmpv ---------- */

static void on_property(uint64_t id, const mpv_event_property *p)
{
    int has = p->format != MPV_FORMAT_NONE;
    double d = has && p->format == MPV_FORMAT_DOUBLE ? *(double *)p->data : 0;
    int f = has && p->format == MPV_FORMAT_FLAG ? *(int *)p->data : 0;
    switch (id) {
    case P_TIME:
        if ((int)d == (int)g.time && g.duration > 600) { g.time = d; if (d > 0) g.seen_pos = d; return; }
        g.time = d;
        if (d > 0) g.seen_pos = d;
        break;
    case P_DUR:   g.duration = d; if (d > 0) g.seen_dur = d; break;
    case P_VW:    g.vw = has ? (int)*(int64_t *)p->data : 0; break;
    case P_VH:    g.vh = has ? (int)*(int64_t *)p->data : 0; break;
    case P_PAUSE: g.paused = f; break;
    case P_VOL:
        if ((int)d != (int)g.volume) { g.volume = d; volume_changed(); }
        g.volume = d;
        break;
    case P_MUTE:
        if (f != g.muted) { g.muted = f; volume_changed(); }
        break;
    case P_EOF:   g.eof = f; break;
    case P_PATH:                        /* al pasar solo al siguiente, el anterior queda visto */
        save_progress();
        from_utf8(has ? *(char **)p->data : "", g.path, 2048);
        g.seen_pos = g.seen_dur = 0;
        if (has) name_video();
        break;
    case P_IDLE:  g.idle = f; show_library(f); break;
    case P_TRACKS:
        if (has) update_tracks((const mpv_node *)p->data); else g.ntracks = 0;
        break;
    case P_TITLE: {
        wchar_t t[300], title[340] = APP_NAME;
        if (has) {
            from_utf8(*(char **)p->data, t, 300);
            _snwprintf(title, 339, L"%ls - " APP_NAME, t);
            title[339] = 0;
        }
        SetWindowTextW(g.main, title);
        return;
    }
    }
    InvalidateRect(g.bar, NULL, FALSE);
}

/* Anade los subtitulos locales de este video y activa el mejor, si hace falta. */
static void attach_subtitles(void)
{
    SubFile f[32];
    int n, choose = !g.subs_off;
    if (g.idle || !g.path[0]) return;
    wchar_t *p = _wcsdup(g.path);
    for (wchar_t *c = p; c && *c; c++) if (*c == L'/') *c = L'\\';
    n = p ? find_subs(p, library_subs_dir(), f, 32) : 0;
    for (int i = 0; i < g.ntracks; i++)     /* respeta el del video si ya es en espanol */
        if (g.tracks[i].type == 's' && g.tracks[i].selected &&
            (g.tracks[i].spanish || !n || strcmp(f[0].lang, "es"))) choose = 0;
    for (int i = 0; i < n; i++) {
        char *u = to_utf8(f[i].path);
        const wchar_t *name = wcsrchr(f[i].path, L'\\');
        char *title = to_utf8(name ? name + 1 : f[i].path);
        const char *args[] = { "sub-add", u, i == 0 && choose ? "select" : "auto", title,
                               f[i].lang[0] ? f[i].lang : NULL, NULL };
        if (u && title && g.mpv && !g.closing) mpv_command_async(g.mpv, 0, args);
        free(u);
        free(title);
        free(f[i].path);
    }
    if (g.subs_off) cmd("set", "sid", "no");
    free(p);
}

static void drain_events(void)
{
    static int played;   /* el archivo actual llegó a reproducirse */
    while (g.mpv) {
        mpv_event *e = mpv_wait_event(g.mpv, 0);
        if (e->event_id == MPV_EVENT_NONE) return;
        if (e->event_id == MPV_EVENT_SHUTDOWN) { g.closing = 1; PostQuitMessage(0); return; }
        if (e->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            on_property(e->reply_userdata, e->data);
        } else if (e->event_id == MPV_EVENT_FILE_LOADED) {
            /* Con un respiro, para que ya hayan llegado la ruta y las pistas. */
            SetTimer(g.main, TIMER_SUBS, 300, NULL);
        } else if (e->event_id == MPV_EVENT_START_FILE) {
            played = 0;
        } else if (e->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            played = 1;
        } else if (e->event_id == MPV_EVENT_END_FILE) {
            mpv_event_end_file *end = e->data;
            /* Sin salida de sonido, mpv da ese error al terminar aunque el video se haya visto entero. */
            int only_audio = played && end->error == MPV_ERROR_AO_INIT_FAILED;
            if (end->reason == MPV_END_FILE_REASON_ERROR && !only_audio) {
                wchar_t why[128], text[256];
                from_utf8(mpv_error_string(end->error), why, 128);
                _snwprintf(text, 255, L"No se pudo reproducir el archivo.\n\nDetalle: %ls", why);
                text[255] = 0;
                MessageBoxW(g.main, text, APP_NAME, MB_ICONWARNING);
            }
        }
    }
}

static void on_wakeup(void *ctx) { PostMessageW((HWND)ctx, WM_MPV, 0, 0); }

static int start_mpv(void)
{
    static const char *const opts[][2] = {
        { "config", "no" },               /* no hereda ajustes de otro mpv instalado */
        { "load-scripts", "no" }, { "ytdl", "no" }, { "osc", "no" },
        { "input-default-bindings", "no" }, { "input-vo-keyboard", "no" },
        { "idle", "yes" }, { "keep-open", "yes" },
        { "hwdec", "auto-safe" },         /* GPU si puede; si no, procesador */
        { "vo", "gpu-next,gpu,direct3d" },
        { "sub-auto", "no" },             /* de enlazarlos se ocupa subs.c */
        { "reset-on-next-file", "sid" },
        { "slang", "es,spa,en,eng" },
        { "osd-font-size", "28" }, { "osd-bar", "no" },
        { "volume-max", "200" },
        { "watch-later-options", "start,aid" },
    };
    char wid[32];
    if (!(g.mpv = mpv_create())) return 0;
    snprintf(wid, sizeof wid, "%lld", (long long)(intptr_t)g.video);
    mpv_set_option_string(g.mpv, "wid", wid);
    for (size_t i = 0; i < sizeof opts / sizeof *opts; i++)
        mpv_set_option_string(g.mpv, opts[i][0], opts[i][1]);
    wchar_t log[MAX_PATH];                /* diagnostico opcional */
    DWORD n = GetEnvironmentVariableW(L"CHPLAYER_LOG", log, MAX_PATH);
    if (n && n < MAX_PATH) {
        char *u = to_utf8(log);
        if (u) mpv_set_option_string(g.mpv, "log-file", u);
        free(u);
    }
    wchar_t later[MAX_PATH + 64];         /* por donde ibas en cada video */
    data_path(L"posiciones", later, MAX_PATH + 64);
    char *dir = to_utf8(later);
    if (dir) mpv_set_option_string(g.mpv, "watch-later-dir", dir);
    free(dir);
    mpv_set_wakeup_callback(g.mpv, on_wakeup, g.main);
    if (mpv_initialize(g.mpv) < 0) return 0;

    mpv_observe_property(g.mpv, P_TIME, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(g.mpv, P_DUR, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(g.mpv, P_PAUSE, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(g.mpv, P_VOL, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(g.mpv, P_MUTE, "mute", MPV_FORMAT_FLAG);
    mpv_observe_property(g.mpv, P_TITLE, "media-title", MPV_FORMAT_STRING);
    mpv_observe_property(g.mpv, P_IDLE, "idle-active", MPV_FORMAT_FLAG);
    mpv_observe_property(g.mpv, P_TRACKS, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(g.mpv, P_PATH, "path", MPV_FORMAT_STRING);
    mpv_observe_property(g.mpv, P_VW, "video-params/w", MPV_FORMAT_INT64);
    mpv_observe_property(g.mpv, P_VH, "video-params/h", MPV_FORMAT_INT64);
    mpv_observe_property(g.mpv, P_EOF, "eof-reached", MPV_FORMAT_FLAG);
    return 1;
}

static DWORD WINAPI destroy_thread(void *h) { mpv_terminate_destroy(h); return 0; }

/* Se cierra en otro hilo mientras este sigue atendiendo mensajes. */
static void stop_mpv(void)
{
    if (!g.mpv) return;
    mpv_set_wakeup_callback(g.mpv, NULL, NULL);
    HANDLE t = CreateThread(NULL, 0, destroy_thread, g.mpv, 0, NULL);
    g.mpv = NULL;
    if (!t) return;
    while (MsgWaitForMultipleObjects(1, &t, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    CloseHandle(t);
}

/* ---------- Ventana principal ---------- */

static void play_from_library(const wchar_t *const *paths, int count)
{
    int first = 1;
    for (int i = 0; i < count; i++) {
        if (open_file(paths[i], !first)) first = 0;
        else if (i == 0) { open_or_warn(paths[i]); return; }
    }
}

static void on_key(WPARAM k)
{
    if (GetKeyState(VK_CONTROL) < 0 && k == 'F' && GetKeyState(VK_MENU) >= 0) { if (g.idle) library_search(); return; }
    if (GetKeyState(VK_CONTROL) < 0) return;        /* son atajos de otros, como los de CHSR */
    if (g.idle && k != 'O' && k != 'F' && k != VK_F11 && k != 'M' && k != 'C' && k != 'P' && !(k == VK_ESCAPE && g.fullscreen)) {
        library_key(k);
        return;
    }
    switch (k) {
    case VK_SPACE:  if (!g.idle) toggle_pause(); break;
    case VK_LEFT:   cmd("seek", "-10", NULL); break;
    case VK_RIGHT:  cmd("seek", "10", NULL); break;
    case VK_UP:     cmd("add", "volume", "5"); break;
    case VK_DOWN:   cmd("add", "volume", "-5"); break;
    case VK_PRIOR:  change_video("playlist-prev"); break;
    case VK_NEXT:   change_video("playlist-next"); break;
    case VK_F11:
    case 'F':       toggle_fullscreen(); break;
    case VK_ESCAPE:
        if (chsr_panel_visible()) chsr_panel_close();
        else if (g.fullscreen) toggle_fullscreen();
        break;
    case 'B':
    case VK_BACK:   back_to_library(); break;
    case 'C':       toggle_speakers(); break;
    case 'P':       chsr_next_preset(); break;
    case 'M':       cmd("cycle", "mute", NULL); break;
    case 'A':       cmd("cycle", "audio", NULL); break;
    case 'S':       cmd("cycle", "sub", NULL); g.subs_off = 0; break;
    case 'I':       show_info(); break;
    case 'O':       open_dialog(); break;
    }
}

static LRESULT CALLBACK main_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MPV: drain_events(); return 0;
    case WM_MOVE: chsr_panel_close(); return 0;
    case WM_SIZE:
        chsr_panel_close();
        if (g.bar && wp != SIZE_MINIMIZED) layout();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_FADE) fade_step();
        else if (wp == TIMER_SUBS) { KillTimer(w, TIMER_SUBS); attach_subtitles(); }
        else {
            update_controls();
            if (!g.idle && !g.paused && GetTickCount() - g.saved_at > 60000) save_progress();
            if (g.vol_until && (int)(g.vol_until - GetTickCount()) <= 0) {
                g.vol_until = 0;
                InvalidateRect(g.bar, NULL, FALSE);
            }
        }
        return 0;
    case WM_KEYDOWN: on_key(wp); return 0;
    case WM_SYSCOMMAND:         /* un Ctrl+Alt de un atajo no debe abrir el menu de la ventana */
        if ((wp & 0xFFF0) == SC_KEYMENU && !lp) return 0;
        break;
    case WM_MOUSEWHEEL:
        if (g.idle) return SendMessageW(g.lib, m, wp, lp);
        wheel(GET_WHEEL_DELTA_WPARAM(wp));
        return 0;
    case WM_GETMINMAXINFO:
        if (g.dpi) ((MINMAXINFO *)lp)->ptMinTrackSize = (POINT){ dp(860), dp(480) };
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        g.dpi = HIWORD(wp);
        ui_set_dpi(g.dpi);
        library_set_style();
        chsr_set_style();
        draw_back();
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
        int first = 1;
        for (UINT i = 0; i < n; i++) {
            UINT len = DragQueryFileW(drop, i, NULL, 0) + 1;
            wchar_t *path = malloc(len * sizeof *path);
            if (path && DragQueryFileW(drop, i, path, len) && open_file(path, !first)) first = 0;
            free(path);
        }
        DragFinish(drop);
        return 0;
    }
    case WM_CLOSE:
        if (!g.closing) {
            ShowWindow(w, SW_HIDE);
            remember_position();
            cmd("quit", NULL, NULL);
            g.closing = 1;
        }
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static ATOM reg(const wchar_t *name, WNDPROC proc, UINT style)
{
    WNDCLASSEXW c = {0};
    c.cbSize = sizeof c;
    c.style = style;
    c.lpfnWndProc = proc;
    c.hInstance = g.inst;
    c.hIcon = LoadIconW(g.inst, MAKEINTRESOURCEW(1));
    c.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    c.hbrBackground = GetStockObject(BLACK_BRUSH);
    c.lpszClassName = name;
    return RegisterClassExW(&c);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR line, int show)
{
    (void)prev; (void)line;
    g.inst = inst;
    g.hover = -1;
    g.idle = 1;
    g.volume = 100;
    HDC screen = GetDC(NULL);
    g.dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    ui_set_dpi(g.dpi);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    reg(L"CHPLAYER_MAIN", main_proc, 0);
    reg(L"CHPLAYER_VIDEO", video_proc, CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW);
    reg(L"CHPLAYER_BAR", bar_proc, 0);
    reg(L"CHPLAYER_BACK", back_proc, 0);
    g.main = CreateWindowExW(WS_EX_ACCEPTFILES, L"CHPLAYER_MAIN", APP_NAME,
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             dp(1280), dp(800), NULL, NULL, inst, NULL);
    if (!g.main) return 1;
    g.video = CreateWindowExW(0, L"CHPLAYER_VIDEO", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, g.main, NULL, inst, NULL);
    g.docked = CreateWindowExW(0, L"CHPLAYER_BAR", NULL, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, g.main, NULL, inst, NULL);
    g.over = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"CHPLAYER_BAR", NULL, WS_POPUP,
                             0, 0, 0, 0, g.main, NULL, inst, NULL);
    g.bar = g.docked;
    g.back = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"CHPLAYER_BACK", NULL, WS_POPUP,
                             0, 0, 0, 0, g.main, NULL, inst, NULL);
    draw_back();
    chsr_init(g.main, inst, preset_message);
    g.lib = library_create(g.main, inst, play_from_library);
    show_library(1);
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_BAR_CLASSES };
    InitCommonControlsEx(&ic);
    g.tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                             CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, g.bar, NULL, inst, NULL);
    for (int i = 0; g.tips && i < 2 * B_COUNT; i++) {
        TTTOOLINFOW t = { .cbSize = TTTOOLINFOW_V1_SIZE, .uFlags = TTF_SUBCLASS, .hwnd = i < B_COUNT ? g.docked : g.over,
                          .uId = i % B_COUNT, .lpszText = (LPWSTR)BTN_TIP[i % B_COUNT] };
        SendMessageW(g.tips, TTM_ADDTOOLW, 0, (LPARAM)&t);
    }
    layout();
    ShowWindow(g.main, show);
    if (!start_mpv()) {
        MessageBoxW(g.main, L"No se pudo iniciar el motor de video (libmpv).", APP_NAME, MB_ICONERROR);
        return 1;
    }
    SetTimer(g.main, TIMER_UI, 100, NULL);

    int argc = 0, first = 1;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; i++) {
        if (open_file(argv[i], !first)) first = 0;
        else if (argc == 2) open_or_warn(argv[i]);
    }
    LocalFree(argv);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    stop_mpv();
    chsr_shutdown();
    library_shutdown();
    images_free();
    DestroyWindow(g.main);
    ui_free();
    return 0;
}
