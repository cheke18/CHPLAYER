/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Integracion con CHSR - Audio Control (https://github.com/cheke18/CHSR).
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Con la tuberia "CHSR-control" (chsr_link.c) el panel es como el overlay de CHSR: niveles
 * reales, barras deslizables y perfiles. Las versiones de CHSR sin ella solo ofrecen sus
 * atajos globales (que el usuario puede cambiar; estan en datos\ajustes.ini), asi que
 * entonces hay botones de subir, bajar y silenciar, y no se ven los niveles. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "chsr.h"
#include "images.h"
#include "chsr_link.h"
#include "ui.h"

#define PIPE     L"\\\\.\\pipe\\CHSR-single-instance"
#define CONTROL  L"\\\\.\\pipe\\CHSR-control"
#define EXE      L"CHSR-AudioControl.exe"
#define ROWS     7
#define T_REPEAT 1
#define T_CHECK  2
#define WM_LINK  (WM_APP + 1)
#define MIN_DB   (-40.0f)       /* los mismos limites que las barras de CHSR */
#define MAX_DB   12.0f
#define RUN_KEY  L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define UNINST   L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{B7D4C2A1-6E5F-4C3B-9A1D-2F8E7C5B4A90}_is1"

typedef struct { int mods, vk; } Combo;
enum { UP, DOWN, MUTE, KINDS };
enum { HIT_NONE = -1, HIT_CLOSE = 100, HIT_SHOW, HIT_PROFILE, HIT_NEXT, HIT_BAR = 200, HIT_MUTE = 300 };
enum { V_OFF, V_BUTTONS, V_BARS };      /* cerrado, sin tuberia de control, completo */

static const struct { const char *id; const wchar_t *name; } ROW[ROWS] = {     /* orden de CHSR */
    { "master", L"General" }, { "fl", L"Frontal izquierda" }, { "fr", L"Frontal derecha" },
    { "center", L"Centro" }, { "sub", L"Subwoofer" }, { "bl", L"Trasera izquierda" }, { "br", L"Trasera derecha" },
};

static struct {
    HWND wnd;
    int hover, down, view, cols;
    POINT anchor;
    LinkState link;
    float drag_db;                      /* manda sobre el estado mientras se arrastra... */
    int drag_ch;
    DWORD drag_until;                   /* ...y un momento despues, hasta que CHSR lo confirme */
    int next_pending, wheel;
    chsr_message_fn message;
    DWORD pid;
    Combo keys[ROWS][KINDS][2];
    wchar_t preset[128], mode[16];
} P;

/* ---------- Leer los ajustes de CHSR (solo lectura) ---------- */

/* Valor de una clave del .ini de Qt, sin comillas ni escapes. */
static int ini_value(const char *text, const char *key, wchar_t *out, int cap)
{
    size_t k = strlen(key);
    const char *p = text;
    int n = 0;
    while (p && !(strncmp(p, key, k) == 0 && p[k] == '=')) {
        p = strchr(p, '\n');
        if (p) p++;
    }
    if (!p) return 0;
    for (p += k + 1; *p && *p != '\r' && *p != '\n' && n < cap - 1; p++) {
        if (*p == '"') continue;
        if (*p != '\\') { out[n++] = (unsigned char)*p; continue; }
        p++;
        if (*p == 'x') {
            char *end;
            unsigned long v = strtoul(p + 1, &end, 16);
            out[n++] = (wchar_t)v;
            p = end - 1;
        } else if (*p) {
            out[n++] = (unsigned char)*p;
        } else {
            break;
        }
    }
    out[n] = 0;
    return 1;
}

static void default_keys(void)
{
    static const int UP2[ROWS] = { VK_UP, VK_NUMPAD1, VK_NUMPAD2, VK_PRIOR, VK_RIGHT, VK_NUMPAD5, VK_NUMPAD6 };
    static const int DOWN2[ROWS] = { VK_DOWN, 0, 0, VK_NEXT, VK_LEFT, 0, 0 };
    const int ca = MOD_CONTROL | MOD_ALT;
    memset(P.keys, 0, sizeof P.keys);
    for (int i = 0; i < ROWS; i++) {
        P.keys[i][UP][0] = (Combo){ ca, '0' + i };
        P.keys[i][UP][1] = (Combo){ ca, UP2[i] };
        P.keys[i][DOWN][0] = (Combo){ ca | MOD_SHIFT, '0' + i };
        if (DOWN2[i]) P.keys[i][DOWN][1] = (Combo){ ca, DOWN2[i] };
        P.keys[i][MUTE][0] = (Combo){ ca, VK_F1 + (i ? i : 7) - 1 };
    }
}

/* JSON de CHSR: "fl+": [[3, 49], null]  (null = sin atajo) */
static void saved_keys(const wchar_t *json)
{
    static const wchar_t *const SUFFIX[KINDS] = { L"+", L"-", L"_mute" };
    for (int i = 0; i < ROWS; i++)
        for (int k = 0; k < KINDS; k++) {
            wchar_t key[32];
            Combo c[2] = { { 0, 0 }, { 0, 0 } };
            _snwprintf(key, 32, L"\"%hs%ls\": [", ROW[i].id, SUFFIX[k]);
            const wchar_t *p = wcsstr(json, key);
            if (!p) continue;           /* CHSR usa entonces el valor por defecto */
            p += wcslen(key);
            for (int s = 0; s < 2; s++) {
                while (*p == L' ' || *p == L',') p++;
                if (*p == L'[') {
                    if (swscanf(p, L"[%d, %d]", &c[s].mods, &c[s].vk) != 2) c[s] = (Combo){ 0, 0 };
                    p = wcschr(p, L']');
                    if (!p) break;
                    p++;
                } else if (!wcsncmp(p, L"null", 4)) {
                    p += 4;
                } else {
                    break;
                }
            }
            P.keys[i][k][0] = c[0];
            P.keys[i][k][1] = c[1];
        }
}

static DWORD find_process(wchar_t *path, DWORD cap)
{
    PROCESSENTRY32W e = { .dwSize = sizeof e };
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    DWORD pid = 0;
    path[0] = 0;
    if (s == INVALID_HANDLE_VALUE) return 0;
    for (BOOL ok = Process32FirstW(s, &e); ok && !pid; ok = Process32NextW(s, &e))
        if (!_wcsicmp(e.szExeFile, EXE)) pid = e.th32ProcessID;
    CloseHandle(s);
    HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    if (p) {
        if (!QueryFullProcessImageNameW(p, 0, path, &cap)) path[0] = 0;
        CloseHandle(p);
    }
    return pid;
}

static void read_settings(void)
{
    wchar_t path[1024], *slash;
    default_keys();
    P.preset[0] = P.mode[0] = 0;
    P.pid = find_process(path, 1000);
    if (!(slash = wcsrchr(path, L'\\'))) return;
    wcscpy(slash + 1, L"datos\\ajustes.ini");
    FILE *f = _wfopen(path, L"rb");
    char *text = calloc(1, 65536);
    wchar_t *json = calloc(16384, sizeof *json);
    if (f && text && json) {
        fread(text, 1, 65535, f);
        ini_value(text, "preset", P.preset, 128);
        ini_value(text, "mode", P.mode, 16);
        if (ini_value(text, "hotkeys", json, 16384)) saved_keys(json);
    }
    if (f) fclose(f);
    free(text);
    free(json);
}

/* Sin conectarse: conectarse a PIPE haria que CHSR mostrara su ventana. */
static int pipe_exists(const wchar_t *name)
{
    return WaitNamedPipeW(name, 1) || GetLastError() != ERROR_FILE_NOT_FOUND;
}

static int running(void) { return pipe_exists(PIPE) || pipe_exists(CONTROL); }

/* Ruta del .exe segun el inicio con Windows o el instalador. */
static int find_exe(wchar_t *out, DWORD cap)
{
    static const HKEY ROOT[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
    for (int i = 0; i < 3; i++) {
        DWORD bytes = cap * sizeof *out;
        if (RegGetValueW(i ? ROOT[i - 1] : HKEY_CURRENT_USER, i ? UNINST : RUN_KEY, i ? L"DisplayIcon" : L"CHSR-AudioControl",
                         RRF_RT_REG_SZ, NULL, out, &bytes)) continue;
        if (out[0] == L'"') {
            memmove(out, out + 1, wcslen(out) * sizeof *out);
            out[wcscspn(out, L"\"")] = 0;
        }
        if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return 1;
    }
    return 0;
}

int chsr_available(void)
{
    wchar_t exe[1024];
    return running() || find_exe(exe, 1024);
}

/* ---------- Ordenes ---------- */

/* CHSR no registra los Ctrl+Alt (AltGr) que escriben un simbolo en este teclado. */
static int types_character(const Combo *c)
{
    BYTE state[256] = {0};
    wchar_t buf[8];
    if ((c->mods & (MOD_CONTROL | MOD_ALT)) != (MOD_CONTROL | MOD_ALT)) return 0;
    state[VK_CONTROL] = state[VK_MENU] = 0x80;
    if (c->mods & MOD_SHIFT) state[VK_SHIFT] = 0x80;
    int n = ToUnicodeEx(c->vk, MapVirtualKeyW(c->vk, 0), state, buf, 8, 4, GetKeyboardLayout(0));
    return n < 0 || (n > 0 && buf[0] >= L' ');
}

static const Combo *usable(int row, int kind)
{
    for (int s = 0; s < 2; s++) {
        const Combo *c = &P.keys[row][kind][s];
        if (c->vk && !types_character(c)) return c;
    }
    return NULL;
}

static void press(const Combo *c)
{
    static const struct { int mod; WORD vk; } M[] = {
        { MOD_CONTROL, VK_CONTROL }, { MOD_ALT, VK_MENU }, { MOD_SHIFT, VK_SHIFT }, { MOD_WIN, VK_LWIN } };
    INPUT in[10];
    int n = 0;
    memset(in, 0, sizeof in);
    for (int i = 0; i < 4; i++) if (c->mods & M[i].mod) in[n++].ki.wVk = M[i].vk;
    DWORD ext = c->vk >= VK_PRIOR && c->vk <= VK_DELETE ? KEYEVENTF_EXTENDEDKEY : 0;
    in[n].ki.wVk = c->vk;
    in[n++].ki.dwFlags = ext;
    in[n].ki.wVk = c->vk;
    in[n++].ki.dwFlags = ext | KEYEVENTF_KEYUP;
    for (int i = 3; i >= 0; i--) if (c->mods & M[i].mod) {
        in[n].ki.wVk = M[i].vk;
        in[n++].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    for (int i = 0; i < n; i++) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wScan = (WORD)MapVirtualKeyW(in[i].ki.wVk, 0);
    }
    SendInput(n, in, sizeof *in);
}

static void show_chsr(void)
{
    DWORD n;
    wchar_t exe[1024];
    if (P.view == V_OFF) {
        if (find_exe(exe, 1024)) ShellExecuteW(NULL, L"open", exe, L"--minimized --autostart", NULL, SW_SHOWNORMAL);
        return;
    }
    if (!P.pid) P.pid = find_process(exe, 1000);
    if (P.pid) AllowSetForegroundWindow(P.pid);
    if (P.link.connected) { link_show(); return; }
    HANDLE h = CreateFileW(PIPE, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, "show", 4, &n, NULL);
    CloseHandle(h);
}

/* ---------- Panel ---------- */

/* Medidas a 96 ppp. La vista de barras sigue las del overlay de CHSR. */
enum { W = 330, TOP = 62, ROW_H = 36, BOTTOM = 52,
       COL_W = 68, SIDE = 12, BAR_TOP = 92, BAR_H = 170, BARS_H = BAR_TOP + BAR_H + 98 };

/* Columna n-esima -> canal; las bocinas que no suenan con el perfil no aparecen. */
static int column(int n)
{
    for (int i = 0; i < LINK_CH; i++) if (P.link.ch[i].active && !n--) return i;
    return -1;
}

static int width(void)
{
    int w = SIDE * 2 + P.cols * COL_W;
    return P.view != V_BARS || w < W ? W : w;
}

static int height(void) { return P.view == V_BARS ? BARS_H : P.view == V_OFF ? 160 : TOP + ROWS * ROW_H + BOTTOM; }

/* Columna completa; la barra ocupa el centro. */
static RECT col_rect(int n)
{
    int w = (width() - SIDE * 2) / (P.cols ? P.cols : 1), x = SIDE + n * w;
    return (RECT){ dp(x), dp(BAR_TOP), dp(x + w), dp(BAR_TOP + BAR_H) };
}

static RECT hit_rect(int id)
{
    int w = width(), h = height();
    if (id == HIT_CLOSE) return (RECT){ dp(w - 40), dp(8), dp(w - 8), dp(40) };
    if (id == HIT_SHOW) return (RECT){ dp(14), dp(h - 44), dp(w - 14), dp(h - 12) };
    if (id == HIT_PROFILE) return (RECT){ dp(14), dp(44), dp(w - 54), dp(74) };
    if (id == HIT_NEXT) return (RECT){ dp(w - 50), dp(44), dp(w - 14), dp(74) };
    static const int X[KINDS] = { 238, 194, 284 };      /* subir, bajar, silenciar */
    int y = TOP + id / KINDS * ROW_H + 2, x = X[id % KINDS];
    return (RECT){ dp(x), dp(y), dp(x + 34), dp(y + ROW_H - 6) };
}

static int hit(POINT p)
{
    static const int BUTTONS[] = { HIT_CLOSE, HIT_SHOW, HIT_PROFILE, HIT_NEXT };
    RECT r;
    for (int i = 0; i < (P.view == V_BARS ? 4 : 2); i++) {
        r = hit_rect(BUTTONS[i]);
        if (PtInRect(&r, p)) return BUTTONS[i];
    }
    if (P.view == V_BUTTONS)
        for (int i = 0; i < ROWS * KINDS; i++) { r = hit_rect(i); if (PtInRect(&r, p)) return i; }
    if (P.view == V_BARS)
        for (int n = 0; n < P.cols; n++) {
            r = col_rect(n);
            r.top -= dp(6);
            r.bottom += dp(4);
            if (PtInRect(&r, p)) return HIT_BAR + column(n);
            r.top = r.bottom;
            r.bottom += dp(44);
            if (PtInRect(&r, p)) return HIT_MUTE + column(n);
        }
    return HIT_NONE;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static float gain_of(int ch)
{
    return P.drag_ch == ch ? P.drag_db : P.link.ch[ch].gain;
}

#define C_MUTE   RGB(229, 72, 77)
#define C_KNOB   RGB(255, 255, 255)

static void paint_bars(Canvas *c)
{
    static const wchar_t *const SHORT[LINK_CH] = { L"GENERAL", L"L", L"R", L"C", L"SUB", L"RL", L"RR" };
    const UINT mid = DT_SINGLELINE | DT_VCENTER | DT_CENTER;
    wchar_t s[160];
    RECT b = hit_rect(HIT_PROFILE), t = b;
    ui_round(c, (RECT){ b.left, b.top, b.right, b.bottom }, dp(4), P.hover == HIT_PROFILE ? C_SEL : C_PANEL);
    _snwprintf(s, 159, L"Perfil:  %ls", P.link.connected ? P.link.preset : L"conectando...");
    s[159] = 0;
    t.left += dp(12);
    t.right -= dp(30);
    ui_text(c->dc, F_STRONG, C_TEXT, s, t, DT_SINGLELINE | DT_VCENTER);
    int cx = b.right - dp(17), cy = (b.top + b.bottom) / 2;
    for (int i = 0; i < dp(5); i++) ui_fill(c->dc, cx - dp(5) + i, cy - dp(2) + i, cx + dp(5) - i, cy - dp(2) + i + 1, C_DIM);
    b = hit_rect(HIT_NEXT);
    ui_round(c, (RECT){ b.left, b.top, b.right, b.bottom }, dp(4), P.hover == HIT_NEXT ? C_SEL : C_PANEL);
    icon_draw(c->dc, L"next", &b, dp(18));

    for (int n = 0; n < P.cols; n++) {
        int ch = column(n);
        const LinkChannel *st = &P.link.ch[ch];
        RECT r = col_rect(n);
        int x = (r.left + r.right) / 2, hw = dp(9), h = r.bottom - r.top, over = P.hover == HIT_BAR + ch || P.drag_ch == ch;
        float g = gain_of(ch), f = (clampf(g, MIN_DB, MAX_DB) - MIN_DB) / (MAX_DB - MIN_DB);
        int y = r.bottom - (int)(h * f + 0.5f), zero = r.bottom - (int)(h * -MIN_DB / (MAX_DB - MIN_DB) + 0.5f);
        ui_round(c, (RECT){ x - hw, r.top, x + hw, r.bottom }, dp(3), C_TRACK);
        if (ch && st->audible && !P.link.ch[0].mute && st->rms > -60) {
            int m = (int)(h * (clampf(st->rms, -60, 0) + 60) / 60), pk = (int)(h * (clampf(st->peak, -60, 0) + 60) / 60);
            ui_round(c, (RECT){ x - hw, r.bottom - m, x + hw, r.bottom }, dp(3),
                       st->peak > -3 ? C_MUTE : st->peak > -10 ? RGB(245, 217, 10) : RGB(48, 164, 108));
            ui_fill(c->dc, x - hw, r.bottom - pk, x + hw, r.bottom - pk + dp(2), C_TEXT);
        }
        ui_fill(c->dc, x - hw - dp(8), zero, x - hw - dp(3), zero + 1, C_DIM);      /* 0 dB */
        ui_fill(c->dc, x + hw + dp(3), zero, x + hw + dp(8), zero + 1, C_DIM);
        ui_round(c, (RECT){ x - hw - dp(7), y - dp(4), x + hw + dp(7), y + dp(4) }, dp(3),
                   st->mute ? C_DIM : over ? RGB(255, 188, 78) : C_AMBER);

        if (P.hover == HIT_MUTE + ch)
            ui_round(c, (RECT){ r.left + dp(4), r.bottom + dp(6), r.right - dp(4), r.bottom + dp(48) }, dp(4), C_TRACK);
        ui_text(c->dc, F_STRONG, st->audible ? C_TEXT : C_DIM, SHORT[ch],
             (RECT){ r.left, r.bottom + dp(7), r.right, r.bottom + dp(27) }, mid);
        if (st->mute) wcscpy(s, L"MUTE"); else _snwprintf(s, 20, L"%+.1f", g);
        ui_text(c->dc, F_TEXT, st->mute ? C_MUTE : C_DIM, s, (RECT){ r.left, r.bottom + dp(26), r.right, r.bottom + dp(46) }, mid);
    }
}

static void paint_buttons(Canvas *c)
{
    for (int i = 0; i < ROWS; i++) {
        int y = TOP + i * ROW_H;
        ui_text(c->dc, i ? F_TEXT : F_STRONG, C_TEXT, ROW[i].name, (RECT){ dp(14), dp(y), dp(190), dp(y + ROW_H - 2) },
             DT_SINGLELINE | DT_VCENTER);
        for (int k = 0; k < KINDS; k++) {
            int id = i * KINDS + k, ok = usable(i, k) != NULL;
            RECT b = hit_rect(id);
            ui_round(c, b, dp(8), ok && (P.down == id || P.hover == id) ? C_SEL : C_PANEL);
            if (k == MUTE) {
                if (ok) icon_draw(c->dc, L"mute", &b, dp(20));
            } else {
                int cx = (b.left + b.right) / 2, cy = (b.top + b.bottom) / 2, l = dp(6);
                COLORREF k2 = ok ? C_TEXT : C_TRACK;
                ui_fill(c->dc, cx - l, cy - dp(1), cx + l, cy + dp(1), k2);
                if (k == UP) ui_fill(c->dc, cx - dp(1), cy - l, cx + dp(1), cy + l, k2);
            }
        }
    }
}

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    RECT r, b;
    Canvas canvas, *c = &canvas;
    HDC dc = BeginPaint(w, &ps);
    wchar_t s[200];
    int wd = width();
    GetClientRect(w, &r);
    if (!canvas_begin(c, dc, r.right, r.bottom)) { EndPaint(w, &ps); return; }
    ui_fill(c->dc, 0, 0, r.right, r.bottom, C_SEL);
    ui_fill(c->dc, 1, 1, r.right - 1, r.bottom - 1, C_BG);

    const wchar_t *mode = P.view == V_BARS ? P.link.mode : P.mode;
    const wchar_t *out = !wcscmp(mode, L"analog") ? L"Salida anal\u00f3gica" : !wcscmp(mode, L"hdmi") ? L"Salida HDMI" : L"";
    ui_text(c->dc, F_STRONG, C_TEXT, L"CHSR", (RECT){ dp(14), dp(10), dp(70), dp(34) }, DT_SINGLELINE | DT_VCENTER);
    b = hit_rect(HIT_CLOSE);
    if (P.hover == HIT_CLOSE) ui_round(c, b, dp(8), C_TRACK);
    icon_draw(c->dc, L"close", &b, dp(18));
    if (P.view != V_OFF)
        ui_text(c->dc, F_TEXT, C_DIM, P.view == V_BARS && P.link.connected && !P.link.running ? L"Audio detenido en CHSR" : out,
             (RECT){ dp(62), dp(10), dp(wd - 46), dp(34) }, DT_SINGLELINE | DT_VCENTER);
    if (P.view == V_BARS) {
        paint_bars(c);
    } else if (P.view == V_BUTTONS) {
        _snwprintf(s, 199, L"Perfil: %ls", P.preset);
        s[199] = 0;
        ui_text(c->dc, F_TEXT, C_DIM, s, (RECT){ dp(14), dp(34), dp(wd - 14), dp(56) }, DT_SINGLELINE);
        paint_buttons(c);
    } else {
        ui_text(c->dc, F_TEXT, C_TEXT, L"CHSR est\u00e1 cerrado. Al abrirlo, este panel se conecta solo.",
             (RECT){ dp(14), dp(50), dp(wd - 14), dp(110) }, DT_WORDBREAK);
    }
    b = hit_rect(HIT_SHOW);
    ui_round(c, (RECT){ b.left, b.top, b.right, b.bottom }, dp(4), P.hover == HIT_SHOW ? C_SEL : C_PANEL);
    ui_text(c->dc, F_STRONG, C_TEXT, P.view == V_OFF ? L"Iniciar CHSR" : L"Abrir CHSR", b, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    canvas_end(c, dc);
    EndPaint(w, &ps);
}

static void act(int id)
{
    const Combo *c = usable(id / KINDS, id % KINDS);
    if (c && pipe_exists(PIPE)) press(c);
}

/* Encima del boton de audio, dentro de la pantalla. */
static void place(void)
{
    MONITORINFO mi = { .cbSize = sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(P.anchor, MONITOR_DEFAULTTONEAREST), &mi);
    int w = dp(width()), h = dp(height()), x = P.anchor.x - w / 2, y = P.anchor.y - h;
    if (x + w > mi.rcMonitor.right) x = mi.rcMonitor.right - w;
    if (x < mi.rcMonitor.left) x = mi.rcMonitor.left;
    if (y < mi.rcMonitor.top) y = mi.rcMonitor.top;
    SetWindowPos(P.wnd, HWND_TOP, x, y, w, h, SWP_NOACTIVATE);
    InvalidateRect(P.wnd, NULL, FALSE);
}

static void refresh(void)
{
    int view = P.view, cols = P.cols;
    P.cols = 0;
    for (int i = 0; i < LINK_CH; i++) P.cols += P.link.ch[i].active;
    P.view = P.link.connected || pipe_exists(CONTROL) ? V_BARS : pipe_exists(PIPE) ? V_BUTTONS : V_OFF;
    if (P.view == V_BUTTONS) read_settings();       /* el perfil o los atajos pueden haber cambiado */
    if (view != P.view || cols != P.cols) place();
    else InvalidateRect(P.wnd, NULL, FALSE);
}

static void set_gain(int ch, float db)
{
    db = clampf(db, MIN_DB, MAX_DB);
    db = (float)((int)(db * 2 + (db < 0 ? -0.5f : 0.5f))) / 2;      /* de medio en medio dB, como CHSR */
    P.drag_until = GetTickCount() + 500;
    if (P.drag_ch == ch && P.drag_db == db) return;
    P.drag_ch = ch;
    P.drag_db = db;
    link_gain(ch, db);
    InvalidateRect(P.wnd, NULL, FALSE);
}

static void drag_to(int y)
{
    RECT r = col_rect(0);
    set_gain(P.down - HIT_BAR, MIN_DB + (MAX_DB - MIN_DB) * (r.bottom - y) / (r.bottom - r.top));
}

static void use_preset(int i)
{
    if (i < 0 || i >= P.link.npresets) return;
    link_preset(P.link.presets[i]);
    if (P.message) P.message(P.link.presets[i]);
}

static void next_preset(void)
{
    int i = 0;
    while (i < P.link.npresets && wcscmp(P.link.presets[i], P.link.preset)) i++;
    use_preset(i + 1 < P.link.npresets ? i + 1 : 0);
}

static void profile_menu(void)
{
    LinkState s = P.link;           /* puede cambiar con el menu abierto */
    HMENU m = CreatePopupMenu();
    RECT b = hit_rect(HIT_PROFILE);
    POINT p = { b.left, b.bottom + dp(2) };
    for (int i = 0; i < s.npresets; i++) {
        wchar_t name[256], *d = name;
        for (const wchar_t *c = s.presets[i]; *c; c++) { if (*c == L'&') *d++ = L'&'; *d++ = *c; }
        *d = 0;
        AppendMenuW(m, MF_STRING | (wcscmp(s.presets[i], s.preset) ? 0 : MF_CHECKED), i + 1, name);
    }
    ClientToScreen(P.wnd, &p);
    int sel = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, GetWindow(P.wnd, GW_OWNER), NULL);
    DestroyMenu(m);
    if (!sel) return;
    link_preset(s.presets[sel - 1]);
    if (P.message) P.message(s.presets[sel - 1]);
}

static void link_changed(void)
{
    link_get(&P.link);
    if (P.next_pending) {
        P.next_pending = 0;
        if (P.link.connected) next_preset();
        if (!chsr_panel_visible()) link_active(0);
    }
    if (!chsr_panel_visible()) return;
    if (P.drag_ch >= 0 && P.down == HIT_NONE && (int)(GetTickCount() - P.drag_until) > 0) P.drag_ch = -1;
    refresh();
}

static LRESULT CALLBACK panel_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    switch (m) {
    case WM_LINK: link_changed(); return 0;
    case WM_PAINT: paint(w); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;    /* el teclado sigue en el reproductor */
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, w, 0 };
        if (P.down >= HIT_BAR && P.down < HIT_MUTE) { drag_to(p.y); return 0; }
        int h = hit(p);
        TrackMouseEvent(&t);
        if (h != P.hover) { P.hover = h; InvalidateRect(w, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE: P.hover = HIT_NONE; InvalidateRect(w, NULL, FALSE); return 0;
    case WM_MOUSEWHEEL: {
        ScreenToClient(w, &p);
        int h = hit(p), ch = h >= HIT_MUTE ? h - HIT_MUTE : h - HIT_BAR;
        if (P.view != V_BARS || !P.link.connected || h < HIT_BAR) return 0;
        P.wheel += GET_WHEEL_DELTA_WPARAM(wp);
        int n = P.wheel / WHEEL_DELTA;
        P.wheel -= n * WHEEL_DELTA;
        if (n) set_gain(ch, gain_of(ch) + n);
        return 0;
    }
    case WM_LBUTTONDOWN:
        P.down = hit(p);
        SetCapture(w);
        if (P.down >= HIT_BAR && P.down < HIT_MUTE) {
            drag_to(p.y);
        } else if (P.down >= 0 && P.down < ROWS * KINDS) {
            act(P.down);
            if (P.down % KINDS != MUTE) SetTimer(w, T_REPEAT, 400, NULL);
        }
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int d = P.down;
        if (GetCapture() == w) ReleaseCapture();
        P.hover = hit(p);
        InvalidateRect(w, NULL, FALSE);
        if (d != P.hover) return 0;
        if (d == HIT_CLOSE) chsr_panel_close();
        else if (d == HIT_SHOW) show_chsr();
        else if (d == HIT_PROFILE) profile_menu();
        else if (d == HIT_NEXT) next_preset();
        else if (d >= HIT_MUTE) link_mute(d - HIT_MUTE);
        return 0;
    }
    case WM_CAPTURECHANGED: KillTimer(w, T_REPEAT); P.down = HIT_NONE; return 0;
    case WM_TIMER:
        if (wp == T_CHECK) { if (P.down == HIT_NONE) refresh(); }
        else if (P.down >= 0 && P.down < ROWS * KINDS) {
            act(P.down);
            SetTimer(w, T_REPEAT, 90, NULL);
        }
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int chsr_panel_visible(void) { return P.wnd && IsWindowVisible(P.wnd); }

void chsr_panel_close(void)
{
    if (!chsr_panel_visible()) return;
    link_active(0);
    KillTimer(P.wnd, T_CHECK);
    ShowWindow(P.wnd, SW_HIDE);
}

void chsr_set_style(void) { chsr_panel_close(); }     /* se vuelve a medir al abrirlo */

int chsr_init(HWND owner, HINSTANCE inst, chsr_message_fn message)
{
    WNDCLASSEXW c = {0};
    c.cbSize = sizeof c;
    c.lpfnWndProc = panel_proc;
    c.hInstance = inst;
    c.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    c.lpszClassName = L"CHPLAYER_CHSR";
    RegisterClassExW(&c);
    P.message = message;
    P.drag_ch = -1;
    P.hover = P.down = HIT_NONE;
    P.wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, c.lpszClassName, L"Bocinas (CHSR)", WS_POPUP,
                            0, 0, 0, 0, owner, NULL, inst, NULL);
    return P.wnd && link_start(P.wnd, WM_LINK);
}

void chsr_shutdown(void) { link_stop(); }

void chsr_panel_toggle(POINT anchor)
{
    if (chsr_panel_visible()) { chsr_panel_close(); return; }
    if (!P.wnd || !chsr_available()) return;
    P.anchor = anchor;
    P.hover = P.down = HIT_NONE;
    P.drag_ch = -1;
    link_active(1);
    refresh();
    place();
    ShowWindow(P.wnd, SW_SHOWNOACTIVATE);
    SetTimer(P.wnd, T_CHECK, 2000, NULL);
}

/* La respuesta llega por WM_LINK: hace falta el estado para saber cual toca. */
int chsr_next_preset(void)
{
    if (!P.wnd || !pipe_exists(CONTROL)) return 0;
    P.next_pending = 1;
    link_active(1);
    return 1;
}
