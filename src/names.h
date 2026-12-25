/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_NAMES_H
#define CH_NAMES_H
#include <wchar.h>

typedef struct {
    int is_series, year, season, episode;
    wchar_t title[200];     /* pelicula o serie */
    wchar_t ep_title[120];  /* solo si el nombre lo trae */
    wchar_t quality[8];     /* segun el nombre: "4K", "1080p"... o vacio */
} ParsedName;

/* name: archivo sin extension. parent y grandparent: carpetas que lo contienen,
 * o L"" si quedan fuera de la carpeta maestra. */
void parse_name(const wchar_t *name, const wchar_t *parent, const wchar_t *grandparent, ParsedName *out);

/* Mismo titulo aunque cambien separadores, acentos, articulos, orden o alguna letra. */
int same_title(const wchar_t *a, const wchar_t *b);

/* Carpeta tipica de subtitulos: "Subs", "Subtitulos", "Spanish"... */
int is_subs_folder(const wchar_t *name);

/* Decide si un subtitulo (nombre sin extension) es de ese video. mine: esta en una
 * carpeta que solo tiene ese video. lang recibe "es", "en"... o "". */
int sub_matches(const ParsedName *video, const wchar_t *sub, const wchar_t *dir, int mine, char lang[4]);

#endif
