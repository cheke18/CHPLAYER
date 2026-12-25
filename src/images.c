/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Carga, escala y dibuja los PNG incrustados.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "images.h"

#define CACHE 80

static struct { wchar_t name[40]; int w, h; HBITMAP bmp; DWORD used; } cache[CACHE];
static IWICImagingFactory *wic;

static HBITMAP load(const wchar_t *name, int w, int h)
{
    HRSRC r = FindResourceW(NULL, name, (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    BYTE *data = g ? LockResource(g) : NULL;
    IWICStream *st = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *fr = NULL;
    IWICBitmapSource *src = NULL;       /* alfa premultiplicado, como pide AlphaBlend */
    IWICBitmapScaler *sc = NULL;
    HBITMAP bmp = NULL;
    void *bits;
    if (!data) return NULL;
    if (!wic && FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                        &IID_IWICImagingFactory, (void **)&wic))) return NULL;
    if (SUCCEEDED(IWICImagingFactory_CreateStream(wic, &st)) &&
        SUCCEEDED(IWICStream_InitializeFromMemory(st, data, SizeofResource(NULL, r))) &&
        SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(wic, (IStream *)st, NULL,
                                                             WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) &&
        SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppPBGRA, (IWICBitmapSource *)fr, &src)) &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(wic, &sc)) &&
        SUCCEEDED(IWICBitmapScaler_Initialize(sc, src, w, h, WICBitmapInterpolationModeFant))) {
        BITMAPINFO bi = {0};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp && FAILED(IWICBitmapScaler_CopyPixels(sc, NULL, w * 4, w * h * 4, bits))) {
            DeleteObject(bmp);
            bmp = NULL;
        }
    }
    if (sc) IWICBitmapScaler_Release(sc);
    if (src) IWICBitmapSource_Release(src);
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (st) IWICStream_Release(st);
    return bmp;
}

void image_draw(HDC dc, const wchar_t *name, int x, int y, int w, int h)
{
    static DWORD tick;
    int k = 0;
    if (w <= 0 || h <= 0) return;
    for (int i = 0; i < CACHE; i++) {
        if (cache[i].w == w && cache[i].h == h && !wcscmp(cache[i].name, name)) { k = i; goto found; }
        if (cache[i].used < cache[k].used) k = i;
    }
    if (cache[k].bmp) DeleteObject(cache[k].bmp);
    lstrcpynW(cache[k].name, name, 40);
    cache[k].w = w;
    cache[k].h = h;
    cache[k].bmp = load(name, w, h);
found:
    cache[k].used = ++tick;
    if (!cache[k].bmp) return;
    HDC mem = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mem, cache[k].bmp);
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    GdiAlphaBlend(dc, x, y, w, h, mem, 0, 0, w, h, bf);
    SelectObject(mem, old);
    DeleteDC(mem);
}

void icon_draw(HDC dc, const wchar_t *name, const RECT *b, int px)
{
    wchar_t res[40];
    int size = px <= 24 ? 24 : px <= 30 ? 30 : px <= 48 ? 48 : 96;
    _snwprintf(res, 40, L"%ls_%d", name, size);
    res[39] = 0;
    image_draw(dc, res, (b->left + b->right - px) / 2, (b->top + b->bottom - px) / 2, px, px);
}

void images_free(void)
{
    for (int i = 0; i < CACHE; i++) if (cache[i].bmp) DeleteObject(cache[i].bmp);
    memset(cache, 0, sizeof cache);
    if (wic) IWICImagingFactory_Release(wic);
    wic = NULL;
}
