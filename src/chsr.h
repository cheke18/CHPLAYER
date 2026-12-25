/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_CHSR_H
#define CH_CHSR_H
#include <windows.h>

/* Panel de bocinas: maneja CHSR - Audio Control desde CHPLAYER, si esta en el equipo. */
typedef void (*chsr_message_fn)(const wchar_t *preset);     /* se eligio otro perfil */

int chsr_init(HWND owner, HINSTANCE inst, chsr_message_fn message);
void chsr_shutdown(void);
int chsr_available(void);                   /* abierto o instalado */
void chsr_set_style(void);                  /* tras ui_set_dpi */
void chsr_panel_toggle(POINT anchor);       /* anchor: centro inferior, en pantalla */
int chsr_panel_visible(void);
void chsr_panel_close(void);
int chsr_next_preset(void);                 /* 0 si CHSR no lo admite o no esta abierto */

#endif
