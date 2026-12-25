/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_LIBRARY_H
#define CH_LIBRARY_H
#include <windows.h>

/* Se llama al elegir algo: paths[0] se reproduce y el resto queda en cola. */
typedef void (*library_play_fn)(const wchar_t *const *paths, int count);

HWND library_create(HWND parent, HINSTANCE inst, library_play_fn play);
void library_set_style(void);            /* tras ui_set_dpi */
void library_set_paused(int paused);    /* no analizar mientras hay un video */
void library_key(WPARAM key);
void library_search(void);               /* abre la busqueda por titulo */
void library_shutdown(void);
void quality_label(int w, int h, wchar_t *out, int cap);
const wchar_t *library_subs_dir(void);  /* NULL si solo se buscan junto al video */
void library_search_subs(const wchar_t *title, int year, int season, int episode);

/* Carpeta de datos del programa (%LOCALAPPDATA%\CHPLAYER), con "sub" al final. */
void data_path(const wchar_t *sub, wchar_t *out, int cap);
char *to_utf8(const wchar_t *w);

#endif
