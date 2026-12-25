/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_IMAGES_H
#define CH_IMAGES_H
#include <windows.h>

/* Imagenes originales de assets/, incrustadas en el ejecutable (ver app.rc). */

/* Icono 2D ("play", "folder"...) de px pixeles, centrado en box. */
void icon_draw(HDC dc, const wchar_t *name, const RECT *box, int px);

/* Cualquier imagen incrustada, ajustada a w x h pixeles. */
void image_draw(HDC dc, const wchar_t *resource, int x, int y, int w, int h);

void images_free(void);

#endif
