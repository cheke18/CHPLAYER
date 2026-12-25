/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_CHSR_LINK_H
#define CH_CHSR_LINK_H
#include <windows.h>

/* Conexion con CHSR por la tuberia "CHSR-control" (ver chsr/ui/remote.py en CHSR).
 * Un hilo propio habla con CHSR: la interfaz nunca espera por el. */

enum { LINK_CH = 7, LINK_PRESETS = 32 };        /* 0 = general; el resto, en el orden de LINK_ID */
extern const char *const LINK_ID[LINK_CH];

typedef struct {
    int active, mute, audible;                  /* active: suena con el perfil actual */
    float gain, rms, peak;                      /* dB */
} LinkChannel;

typedef struct {
    int connected, running, npresets;
    LinkChannel ch[LINK_CH];
    wchar_t mode[16], preset[128], presets[LINK_PRESETS][128];
} LinkState;

int link_start(HWND notify, UINT msg);          /* msg llega con cada estado nuevo */
void link_stop(void);
void link_active(int on);                       /* on: estado continuo; si no, solo al enviar algo */
void link_get(LinkState *out);
void link_gain(int ch, float db);
void link_mute(int ch);
void link_preset(const wchar_t *name);
void link_show(void);

#endif
