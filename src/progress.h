/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CH_PROGRESS_H
#define CH_PROGRESS_H
#include <wchar.h>

/* Hasta donde se vio cada video (progreso.txt en la carpeta de datos). */
typedef struct {
    unsigned long long id;      /* de progress_id */
    double pos, dur;            /* segundos */
    long long when;             /* hora de la ultima vez */
} Progress;

unsigned long long progress_id(const wchar_t *path);
void progress_load(void);
void progress_set(const wchar_t *path, double pos, double dur);
const Progress *progress_get(const wchar_t *path);     /* NULL si no se ha visto */
int progress_seen(const Progress *p);                  /* terminado, salvo los creditos */

#endif
