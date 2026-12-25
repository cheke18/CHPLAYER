/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_UI_H
#define CH_UI_H
#include <windows.h>

/* Estilo comun: colores, letras y formas con bordes suaves (GDI no los suaviza). */

#define C_BG      RGB(23, 25, 35)
#define C_PANEL   RGB(37, 40, 54)
#define C_SEL     RGB(53, 57, 72)
#define C_HOVER   RGB(48, 50, 59)
#define C_TEXT    RGB(240, 241, 245)
#define C_DIM     RGB(163, 166, 177)
#define C_PDIM    RGB(185, 188, 201)        /* secundario sobre un panel */
#define C_AMBER   RGB(240, 168, 48)
#define C_TRACK   RGB(74, 77, 88)

enum { F_HUGE, F_TITLE, F_SECTION, F_NAME, F_STRONG, F_META, F_TEXT, F_SMALL, F_COUNT };

typedef struct {
    HDC dc;
    int w, h;
    HBITMAP bmp;
    HGDIOBJ old;
    DWORD *px;
} Canvas;

void ui_set_dpi(int dpi);
int dp(int v);
HFONT ui_font(int f);
void ui_free(void);

int canvas_begin(Canvas *c, HDC target, int w, int h);
void canvas_end(Canvas *c, HDC target);

void ui_fill(HDC dc, int l, int t, int r, int b, COLORREF color);
void ui_round(Canvas *c, RECT r, int radius, COLORREF color);
/* Redondea lo ya dibujado en r, pintando fuera de las esquinas del color de fondo. */
enum { C_LEFT = 1, C_RIGHT = 2, C_ALL = 3 };
void ui_corners(Canvas *c, RECT r, int radius, COLORREF background, int sides);
void ui_chevron(Canvas *c, int cx, int cy, int size, int right, COLORREF color);
void ui_text(HDC dc, int font, COLORREF color, const wchar_t *s, RECT r, UINT flags);
int ui_text_height(HDC dc, int font, const wchar_t *s, int width);

#endif
