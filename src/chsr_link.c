/* SPDX-FileCopyrightText: 2026 Ezequiel Guzman (cheke18) */
/* Conexion con CHSR - Audio Control. SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "chsr_link.h"

#define PIPE      L"\\\\.\\pipe\\CHSR-control"
#define POLL_MS   40            /* mientras el panel esta abierto */
#define RETRY_MS  1000
#define REPLY_MS  2000          /* si CHSR tarda mas, se vuelve a conectar */
#define REPLY_CAP 32768

const char *const LINK_ID[LINK_CH] = { "master", "fl", "fr", "center", "sub", "bl", "br" };

static struct {
    HANDLE thread, quit, wake, io;
    CRITICAL_SECTION lock;
    HWND notify;
    UINT msg;
    volatile LONG active;
    /* protegido por lock */
    LinkState state;
    char orders[2048];
    float gain[LINK_CH];
    unsigned gains;             /* bits de gain[] sin enviar: solo cuenta el ultimo valor */
} K;

/* ---------- Hilo ---------- */

/* Espera una operacion de la tuberia, sin quedarse colgado si CHSR no responde. */
static int finish(HANDLE pipe, OVERLAPPED *o, BOOL ok, DWORD *n)
{
    HANDLE wait[2] = { o->hEvent, K.quit };
    if (!ok && GetLastError() != ERROR_IO_PENDING) return 0;
    if (!ok && WaitForMultipleObjects(2, wait, FALSE, REPLY_MS) != WAIT_OBJECT_0) {
        CancelIo(pipe);
        GetOverlappedResult(pipe, o, n, TRUE);
        return 0;
    }
    return GetOverlappedResult(pipe, o, n, FALSE) && *n;
}

static int send_text(HANDLE pipe, const char *s, int len)
{
    OVERLAPPED o = { .hEvent = K.io };
    DWORD n = 0;
    return finish(pipe, &o, WriteFile(pipe, s, len, NULL, &o), &n) && (int)n == len;
}

/* Lee hasta tener `replies` estados completos. */
static int receive(HANDLE pipe, char *buf, int replies)
{
    int len = 0, seen = 0, from = 0;
    while (seen < replies) {
        OVERLAPPED o = { .hEvent = K.io };
        DWORD n = 0;
        if (len >= REPLY_CAP - 1) return 0;
        if (!finish(pipe, &o, ReadFile(pipe, buf + len, REPLY_CAP - 1 - len, NULL, &o), &n)) return 0;
        len += n;
        buf[len] = 0;
        for (char *e; (e = strstr(buf + from, "\nend\n")); ) {
            if (++seen < replies) {         /* los anteriores ya no interesan */
                int used = (int)(e + 5 - buf);
                memmove(buf, buf + used, len - used + 1);
                len -= used;
            } else {
                e[1] = 0;
                break;
            }
        }
    }
    return 1;
}

static char *field(char **p)
{
    char *s = *p, *t = s ? strchr(s, '\t') : NULL;
    if (t) *t++ = 0;
    *p = t;
    return s ? s : "";
}

static void wide(const char *s, wchar_t *out, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap)) out[0] = 0;
}

static int parse(char *buf, LinkState *s)
{
    memset(s, 0, sizeof *s);
    for (char *line = buf, *next; line && *line; line = next) {
        if ((next = strchr(line, '\n'))) *next++ = 0;
        char *key = field(&line);
        if (!strcmp(key, "chsr")) s->connected = atoi(field(&line)) >= 1;
        else if (!strcmp(key, "mode")) wide(field(&line), s->mode, 16);
        else if (!strcmp(key, "running")) s->running = atoi(field(&line));
        else if (!strcmp(key, "preset")) wide(field(&line), s->preset, 128);
        else if (!strcmp(key, "presets")) {
            while (line && s->npresets < LINK_PRESETS) wide(field(&line), s->presets[s->npresets++], 128);
        } else if (!strcmp(key, "master")) {
            s->ch[0].gain = (float)atof(field(&line));
            s->ch[0].mute = atoi(field(&line));
            s->ch[0].active = 1;
            s->ch[0].audible = !s->ch[0].mute;
        } else if (!strcmp(key, "ch")) {
            char *id = field(&line);
            for (int i = 1; i < LINK_CH; i++) if (!strcmp(id, LINK_ID[i])) {
                LinkChannel *c = &s->ch[i];
                c->active = 1;
                c->gain = (float)atof(field(&line));
                c->mute = atoi(field(&line));
                c->audible = atoi(field(&line));
                c->rms = (float)atof(field(&line));
                c->peak = (float)atof(field(&line));
            }
        }
    }
    return s->connected;
}

/* Junta lo pendiente. Devuelve cuantas lineas (y por tanto respuestas) son. */
static int take_orders(char *out, int cap, int poll)
{
    int n = 0, lines = 0;
    EnterCriticalSection(&K.lock);
    n = snprintf(out, cap, "%s", K.orders);
    K.orders[0] = 0;
    for (int i = 0; i < LINK_CH; i++)
        if (K.gains >> i & 1) n += snprintf(out + n, cap - n, "gain %s %.1f\n", LINK_ID[i], K.gain[i]);
    K.gains = 0;
    LeaveCriticalSection(&K.lock);
    if (!n && poll) snprintf(out, cap, "get\n");
    for (const char *p = out; *p; p++) lines += *p == '\n';
    return lines;
}

static void publish(const LinkState *s)
{
    EnterCriticalSection(&K.lock);
    K.state = *s;
    if (!s->connected) { K.orders[0] = 0; K.gains = 0; }    /* no aplicarlo mucho despues */
    LeaveCriticalSection(&K.lock);
    PostMessageW(K.notify, K.msg, 0, 0);
}

static unsigned __stdcall run(void *arg)
{
    HANDLE wait[2] = { K.quit, K.wake }, pipe = INVALID_HANDLE_VALUE;
    char *buf = malloc(REPLY_CAP), orders[2600];
    LinkState *s = calloc(1, sizeof *s);
    DWORD pause = 0;
    (void)arg;
    while (buf && s && WaitForMultipleObjects(2, wait, FALSE, pause) != WAIT_OBJECT_0) {
        int fresh = pipe == INVALID_HANDLE_VALUE;
        if (fresh) {
            pipe = CreateFileW(PIPE, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
            if (pipe == INVALID_HANDLE_VALUE) {
                pause = K.active ? RETRY_MS : INFINITE;
                if (s->connected) { memset(s, 0, sizeof *s); publish(s); }
                continue;
            }
        }
        int n = take_orders(orders, sizeof orders, fresh || K.active);
        if (n) {
            if (send_text(pipe, orders, (int)strlen(orders)) && receive(pipe, buf, n) && parse(buf, s)) {
                publish(s);
            } else {
                CloseHandle(pipe);
                pipe = INVALID_HANDLE_VALUE;
                memset(s, 0, sizeof *s);
                publish(s);
                /* Una conexion vieja pudo quedar cerrada: se prueba otra enseguida. */
                pause = !K.active ? INFINITE : fresh ? RETRY_MS : 0;
                continue;
            }
        }
        pause = K.active ? POLL_MS : INFINITE;
    }
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    free(buf);
    free(s);
    return 0;
}

/* ---------- Interfaz ---------- */

int link_start(HWND notify, UINT msg)
{
    if (K.thread) return 1;
    InitializeCriticalSection(&K.lock);
    K.notify = notify;
    K.msg = msg;
    K.quit = CreateEventW(NULL, TRUE, FALSE, NULL);
    K.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    K.io = CreateEventW(NULL, TRUE, FALSE, NULL);
    K.thread = (HANDLE)_beginthreadex(NULL, 0, run, NULL, 0, NULL);
    return K.thread != NULL;
}

void link_stop(void)
{
    if (!K.thread) return;
    SetEvent(K.quit);
    WaitForSingleObject(K.thread, INFINITE);
    CloseHandle(K.thread);
    CloseHandle(K.quit);
    CloseHandle(K.wake);
    CloseHandle(K.io);
    DeleteCriticalSection(&K.lock);
    K.thread = NULL;
}

void link_active(int on)
{
    InterlockedExchange(&K.active, on);
    if (K.thread) SetEvent(K.wake);
}

void link_get(LinkState *out)
{
    memset(out, 0, sizeof *out);
    if (!K.thread) return;
    EnterCriticalSection(&K.lock);
    *out = K.state;
    LeaveCriticalSection(&K.lock);
}

static void order(const char *line)
{
    if (!K.thread) return;
    EnterCriticalSection(&K.lock);
    if (strlen(K.orders) + strlen(line) < sizeof K.orders) strcat(K.orders, line);
    LeaveCriticalSection(&K.lock);
    SetEvent(K.wake);
}

void link_gain(int ch, float db)
{
    if (!K.thread) return;
    EnterCriticalSection(&K.lock);
    K.gain[ch] = db;
    K.gains |= 1u << ch;
    LeaveCriticalSection(&K.lock);
    SetEvent(K.wake);
}

void link_mute(int ch)
{
    char s[32];
    snprintf(s, sizeof s, "mute %s\n", LINK_ID[ch]);
    order(s);
}

void link_preset(const wchar_t *name)
{
    char u[400], s[420];
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, u, sizeof u, NULL, NULL)) return;
    snprintf(s, sizeof s, "preset %s\n", u);
    order(s);
}

void link_show(void) { order("show\n"); }
