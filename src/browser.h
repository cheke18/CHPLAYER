/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_BROWSER_H
#define CH_BROWSER_H
#include <windows.h>

/* El navegador se guarda como la ruta de su .exe; BROWSER_DEFAULT es el de Windows. */
#define BROWSER_DEFAULT L"*"

/* Pregunta que navegador usar. Devuelve 0 si se cancela; *remember dice si guardarlo.
 * Si no hay al menos dos donde elegir, devuelve el de Windows sin preguntar. */
int browser_ask(HWND owner, const wchar_t *current, wchar_t *out, int cap, int *remember);
int browser_open(HWND owner, const wchar_t *browser, const wchar_t *url);
int browser_exists(const wchar_t *browser);
void browser_name(const wchar_t *browser, wchar_t *out, int cap);

#endif
