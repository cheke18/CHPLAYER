/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Estilo comun de las pantallas. SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <string.h>
#include "ui.h"

static int dpi = 96;
static HFONT fonts[F_COUNT];

int dp(int v) { return MulDiv(v, dpi, 96); }

void ui_free(void)
{
    for (int i = 0; i < F_COUNT; i++) if (fonts[i]) DeleteObject(fonts[i]);
    memset(fonts, 0, sizeof fonts);
}

void ui_set_dpi(int value)
{
    static const struct { int size, weight; } S[F_COUNT] = {
        { 44, FW_SEMIBOLD }, { 26, FW_SEMIBOLD }, { 20, FW_SEMIBOLD }, { 17, FW_SEMIBOLD },
        { 14, FW_SEMIBOLD }, { 16, FW_NORMAL }, { 14, FW_NORMAL }, { 13, FW_NORMAL } };
    dpi = value;
    ui_free();
    for (int i = 0; i < F_COUNT; i++)
        fonts[i] = CreateFontW(-dp(S[i].size), 0, 0, 0, S[i].weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                               CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

HFONT ui_font(int f) { return fonts[f]; }

int canvas_begin(Canvas *c, HDC target, int w, int h)
{
    BITMAPINFO bi = {0};
    void *bits = NULL;
    memset(c, 0, sizeof *c);
    if (w <= 0 || h <= 0) return 0;
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    if (!(c->bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0))) return 0;
    c->dc = CreateCompatibleDC(target);
    c->old = SelectObject(c->dc, c->bmp);
    c->px = bits;
    c->w = w;
    c->h = h;
    SetBkMode(c->dc, TRANSPARENT);
    SetStretchBltMode(c->dc, HALFTONE);
    SetBrushOrgEx(c->dc, 0, 0, NULL);
    return 1;
}

void canvas_end(Canvas *c, HDC target)
{
    if (target) BitBlt(target, 0, 0, c->w, c->h, c->dc, 0, 0, SRCCOPY);
    SelectObject(c->dc, c->old);
    DeleteObject(c->bmp);
    DeleteDC(c->dc);
}

void ui_fill(HDC dc, int l, int t, int r, int b, COLORREF color)
{
    RECT q = { l, t, r, b };
    if (r <= l || b <= t) return;
    SetDCBrushColor(dc, color);
    FillRect(dc, &q, GetStockObject(DC_BRUSH));
}

static void blend(Canvas *c, int x, int y, COLORREF k, float a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    if (a > 1) a = 1;
    DWORD *p = &c->px[y * c->w + x], o = *p;
    int r = (int)((o >> 16 & 255) + (GetRValue(k) - (int)(o >> 16 & 255)) * a + 0.5f);
    int g = (int)((o >> 8 & 255) + (GetGValue(k) - (int)(o >> 8 & 255)) * a + 0.5f);
    int b = (int)((o & 255) + (GetBValue(k) - (int)(o & 255)) * a + 0.5f);
    *p = (o & 0xFF000000) | (DWORD)r << 16 | (DWORD)g << 8 | (DWORD)b;
}

/* Cuanto cubre la esquina redondeada el pixel (i, j), contado desde el vertice. */
static float cover(int i, int j, int rad)
{
    float x = rad - i - 0.5f, y = rad - j - 0.5f, a = rad - sqrtf(x * x + y * y) + 0.5f;
    return a < 0 ? 0 : a > 1 ? 1 : a;
}

static int fit_radius(const RECT *r, int rad)
{
    int w = r->right - r->left, h = r->bottom - r->top, m = (w < h ? w : h) / 2;
    return rad < m ? rad : m;
}

void ui_round(Canvas *c, RECT r, int rad, COLORREF k)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    rad = fit_radius(&r, rad);
    ui_fill(c->dc, r.left + rad, r.top, r.right - rad, r.bottom, k);
    ui_fill(c->dc, r.left, r.top + rad, r.left + rad, r.bottom - rad, k);
    ui_fill(c->dc, r.right - rad, r.top + rad, r.right, r.bottom - rad, k);
    GdiFlush();
    for (int j = 0; j < rad; j++)
        for (int i = 0; i < rad; i++) {
            float a = cover(i, j, rad);
            blend(c, r.left + i, r.top + j, k, a);
            blend(c, r.right - 1 - i, r.top + j, k, a);
            blend(c, r.left + i, r.bottom - 1 - j, k, a);
            blend(c, r.right - 1 - i, r.bottom - 1 - j, k, a);
        }
}

void ui_corners(Canvas *c, RECT r, int rad, COLORREF k, int sides)
{
    rad = fit_radius(&r, rad);
    GdiFlush();
    for (int j = 0; j < rad; j++)
        for (int i = 0; i < rad; i++) {
            float a = 1 - cover(i, j, rad);
            if (sides & C_LEFT) {
                blend(c, r.left + i, r.top + j, k, a);
                blend(c, r.left + i, r.bottom - 1 - j, k, a);
            }
            if (sides & C_RIGHT) {
                blend(c, r.right - 1 - i, r.top + j, k, a);
                blend(c, r.right - 1 - i, r.bottom - 1 - j, k, a);
            }
        }
}

void ui_chevron(Canvas *c, int cx, int cy, int size, int right, COLORREF k)
{
    float half = dp(2) / 2.0f + 0.3f;
    GdiFlush();
    for (int y = -size - 2; y <= size + 2; y++)
        for (int x = -size - 2; x <= size + 2; x++) {
            /* Dos trazos desde el vertice (size/2, 0) hasta (-size/2, +-size). */
            float px = right ? x : -x, py = fabsf((float)y), vx = -(float)size, vy = (float)size;
            float qx = px - size / 2.0f, t = (qx * vx + py * vy) / (vx * vx + vy * vy);
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float dx = qx - t * vx, dy = py - t * vy;
            blend(c, cx + x, cy + y, k, half - sqrtf(dx * dx + dy * dy) + 0.5f);
        }
}

void ui_text(HDC dc, int font, COLORREF color, const wchar_t *s, RECT r, UINT flags)
{
    HGDIOBJ old = SelectObject(dc, fonts[font]);
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

int ui_text_height(HDC dc, int font, const wchar_t *s, int width)
{
    RECT r = { 0, 0, width, 0 };
    HGDIOBJ old = SelectObject(dc, fonts[font]);
    DrawTextW(dc, s, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, old);
    return r.bottom;
}
