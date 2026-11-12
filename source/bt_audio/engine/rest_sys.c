/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X.
 * SystemStateMgr signals its transitions on the "SceSystemStateMgrStatus"
 * event flag; bit 0x400 is the rest mode (standby) request. We only poll it
 * without clearing, so the system's own handling is not touched. */
#include "rest_sys.h"
#include "diag.h"
#include "dynmod.h"
#include "log.h"

#include <ps5/kernel.h>

#include <stdint.h>

#define NID_OpenEventFlag  "1vDaenmJtyA"  /* sceKernelOpenEventFlag */
#define NID_PollEventFlag  "9lvj5DjHZiA"  /* sceKernelPollEventFlag */

#define SSM_FLAG_NAME   "SceSystemStateMgrStatus"
#define SSM_BIT_STANDBY 0x400ULL
#define EVF_WAITMODE_OR 0x02

typedef int (*fn_open)(void **ef, const char *name);
typedef int (*fn_poll)(void *ef, uint64_t bits, uint32_t mode, uint64_t *res);

static fn_poll s_poll;
static void *s_ef;
static int s_init, s_ok;

static void init(void)
{
    fn_open op;
    uint32_t h1 = 0, h2 = 0;
    int rv = -1;
    if (s_init) return;
    s_init = 1;
    op = (fn_open)bta_kernel_sym(NID_OpenEventFlag, "sceKernelOpenEventFlag", &h1);
    s_poll = (fn_poll)bta_kernel_sym(NID_PollEventFlag, "sceKernelPollEventFlag", &h2);
    if (!op || !s_poll) {
        /* not in the libkernel we see by name: ask the loader for libkernel_sys */
        char how[128];
        uint32_t h = bta_mod_open("libkernel_sys.sprx", how, sizeof how);
        bta_log("rest: libkernel_sys.sprx %s", how);
        if (!op) { op = (fn_open)bta_mod_sym(h, NID_OpenEventFlag, "sceKernelOpenEventFlag"); h1 = h; }
        if (!s_poll) { s_poll = (fn_poll)bta_mod_sym(h, NID_PollEventFlag, "sceKernelPollEventFlag"); h2 = h; }
    }
    bta_log("rest: open event flag %p (handle %#x), poll %p (handle %#x)", (void *)op, h1, (void *)s_poll, h2);
    if (op && s_poll) {
        rv = op(&s_ef, SSM_FLAG_NAME);
        s_ok = rv == 0 && s_ef;
        bta_log("rest: open %s -> %#x", SSM_FLAG_NAME, (unsigned)rv);
    }
    if (s_ok)
        diag_set("rest mode watch", "on (system state flag; open %p h %#x, poll %p h %#x)", (void *)op, h1, (void *)s_poll, h2);
    else if (op && s_poll)
        diag_set("rest mode watch", "off: system state flag not open (%#x; open %p h %#x, poll %p h %#x)",
                 (unsigned)rv, (void *)op, h1, (void *)s_poll, h2);
    else
        diag_set("rest mode watch", "off: event flag calls not found (open %p h %#x, poll %p h %#x)",
                 (void *)op, h1, (void *)s_poll, h2);
    bta_log("rest: watch %s", s_ok ? "on" : "off, resume is still handled after the wake");
}

int bta_rest_sys_avail(void)
{
    init();
    return s_ok;
}

int bta_rest_sys_going_down(void)
{
    uint64_t res = 0;
    init();
    if (!s_ok) return 0;
    return s_poll(s_ef, SSM_BIT_STANDBY, EVF_WAITMODE_OR, &res) == 0 && (res & SSM_BIT_STANDBY);
}
