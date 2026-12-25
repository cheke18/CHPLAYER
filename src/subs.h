/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_SUBS_H
#define CH_SUBS_H
#include <wchar.h>

typedef struct {
    wchar_t *path;
    char lang[4];           /* "es", "en"... o "" */
} SubFile;

/* Busca los subtitulos de un video: en su carpeta, en subcarpetas tipo "Subs" y en
 * subs_dir (puede ser NULL). El mejor va primero. Cada path se libera con free. */
int find_subs(const wchar_t *video, const wchar_t *subs_dir, SubFile *out, int cap);

#endif
