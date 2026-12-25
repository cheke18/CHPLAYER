/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Elegir en que navegador abrir las busquedas.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "browser.h"

#define MAX_BROWSERS 16
#define CLIENTS      L"SOFTWARE\\Clients\\StartMenuInternet"
#define FIRST_ID     100

typedef struct { wchar_t name[80], exe[MAX_PATH]; } Browser;

static int reg_text(HKEY root, const wchar_t *key, const wchar_t *value, wchar_t *out, DWORD bytes)
{
    return RegGetValueW(root, key, value, RRF_RT_REG_SZ, NULL, out, &bytes) == ERROR_SUCCESS && out[0];
}

/* "C:\...\chrome.exe" --opciones  ->  C:\...\chrome.exe */
static void only_exe(wchar_t *s)
{
    if (s[0] == L'"') {
        memmove(s, s + 1, wcslen(s) * sizeof *s);
        s[wcscspn(s, L"\"")] = 0;
    } else {
        for (wchar_t *p = s; *p; p++)
            if (!_wcsnicmp(p, L".exe", 4)) { p[4] = 0; break; }
    }
}

int browser_exists(const wchar_t *b)
{
    return !wcscmp(b, BROWSER_DEFAULT) || GetFileAttributesW(b) != INVALID_FILE_ATTRIBUTES;
}

/* Los navegadores instalados se anuncian en esta clave, para todos o solo para el usuario. */
static int list_browsers(Browser *out)
{
    static const HKEY ROOTS[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
    int n = 0;
    for (int r = 0; r < 2; r++) {
        HKEY k;
        wchar_t id[200], key[400], cmd[1024];
        if (RegOpenKeyExW(ROOTS[r], CLIENTS, 0, KEY_READ, &k)) continue;
        for (DWORD i = 0, len = 200; n < MAX_BROWSERS && !RegEnumKeyExW(k, i, id, &len, NULL, NULL, NULL, NULL); i++, len = 200) {
            Browser *b = &out[n];
            int dup = 0;
            if (!_wcsicmp(id, L"IEXPLORE.EXE")) continue;       /* Windows ya no lo abre */
            _snwprintf(key, 399, CLIENTS L"\\%ls\\shell\\open\\command", id);
            key[399] = 0;
            if (!reg_text(ROOTS[r], key, NULL, cmd, sizeof cmd)) continue;
            only_exe(cmd);
            if (wcslen(cmd) >= MAX_PATH || !browser_exists(cmd)) continue;
            wcscpy(b->exe, cmd);
            for (int j = 0; j < n; j++) dup |= !_wcsicmp(out[j].exe, b->exe);
            if (dup) continue;
            _snwprintf(key, 399, CLIENTS L"\\%ls", id);
            key[399] = 0;
            if (!reg_text(ROOTS[r], key, NULL, b->name, sizeof b->name)) { lstrcpynW(b->name, id, 80); }
            n++;
        }
        RegCloseKey(k);
    }
    return n;
}

void browser_name(const wchar_t *browser, wchar_t *out, int cap)
{
    Browser list[MAX_BROWSERS];
    if (!wcscmp(browser, BROWSER_DEFAULT)) { lstrcpynW(out, L"el predeterminado de Windows", cap); return; }
    int n = list_browsers(list);
    for (int i = 0; i < n; i++)
        if (!_wcsicmp(list[i].exe, browser)) { lstrcpynW(out, list[i].name, cap); return; }
    const wchar_t *base = wcsrchr(browser, L'\\');
    lstrcpynW(out, base ? base + 1 : browser, cap);
}

int browser_ask(HWND owner, const wchar_t *current, wchar_t *out, int cap, int *remember)
{
    Browser list[MAX_BROWSERS];
    TASKDIALOG_BUTTON b[MAX_BROWSERS + 1];
    TASKDIALOGCONFIG c = { .cbSize = sizeof c };
    int n = list_browsers(list), id = 0;
    BOOL keep = TRUE;
    *remember = 0;
    lstrcpynW(out, BROWSER_DEFAULT, cap);
    if (n < 2) return 1;
    c.nDefaultButton = FIRST_ID + n;
    for (int i = 0; i < n; i++) {
        b[i] = (TASKDIALOG_BUTTON){ FIRST_ID + i, list[i].name };
        if (current && !_wcsicmp(current, list[i].exe)) c.nDefaultButton = FIRST_ID + i;
    }
    b[n] = (TASKDIALOG_BUTTON){ FIRST_ID + n, L"El predeterminado de Windows" };
    c.hwndParent = owner;
    c.dwFlags = TDF_USE_COMMAND_LINKS_NO_ICON | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW |
                TDF_VERIFICATION_FLAG_CHECKED;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.pszWindowTitle = L"CHPLAYER";
    c.pszMainInstruction = L"\u00bfEn qu\u00e9 navegador quieres buscar?";
    c.pszContent = L"Se usa para las portadas y los subt\u00edtulos. Puedes cambiarlo en la pantalla Carpetas.";
    c.pszVerificationText = L"Recordar mi elecci\u00f3n";
    c.cButtons = n + 1;
    c.pButtons = b;
    if (FAILED(TaskDialogIndirect(&c, &id, NULL, &keep))) return 1;
    if (id < FIRST_ID || id > FIRST_ID + n) return 0;
    if (id < FIRST_ID + n) lstrcpynW(out, list[id - FIRST_ID].exe, cap);
    *remember = keep;
    return 1;
}

/* url solo lleva caracteres codificados con %, asi que puede ir entre comillas sin mas. */
int browser_open(HWND owner, const wchar_t *browser, const wchar_t *url)
{
    wchar_t arg[2200];
    if (!wcscmp(browser, BROWSER_DEFAULT))
        return (INT_PTR)ShellExecuteW(owner, L"open", url, NULL, NULL, SW_SHOWNORMAL) > 32;
    _snwprintf(arg, 2199, L"\"%ls\"", url);
    arg[2199] = 0;
    return (INT_PTR)ShellExecuteW(owner, L"open", browser, arg, NULL, SW_SHOWNORMAL) > 32;
}
