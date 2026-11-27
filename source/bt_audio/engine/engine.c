/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* The engine: Bluetooth A2DP audio for the console.
 *
 * Saved device (headset.ini addr+key) -> reconnect; else Inquiry -> audio
 * CoD candidates -> SSP pair -> SDP A2DP Sink (0x110B) -> AVDTP (SNK+SBC) ->
 * Avcap2 capture -> SBC encode -> paced media packets. Streams until
 * bta_stop_requested(); reconnects when the link drops.
 *
 * Shares the controller with the system stack (never resets it).
 * Headphones/speaker: pairing mode for first use; powered on afterwards.
 * Developed by X-F1REBALL-X. Here it runs on a thread of the util daemon,
 * driven by the Toolbox (glue/service.cpp) instead of its own web page.
 */
#include "engine.h"
#include "volume.h"
#include "a2dp/a2dp.h"
#include "a2dp/avdtp.h"
#include "a2dp/btlink.h"
#include "a2dp/headset_ini.h"
#include "a2dp/paired.h"
#include "a2dp/devclass.h"
#include "a2dp/rate.h"
#include "a2dp/sbc.h"
#include "a2dp/sdp_a2dp.h"
#include "avcap2.h"
#include "diag.h"
#include "sysinfo.h"
#include "hci_cmd.h"
#include "hci_usb.h"
#include "adapter_pref.h"
#include "adapter.h"
#include "host_bdaddr.h"
#include "blocklist.h"
#include "btchip.h"
#include "realtek_fw.h"
#include "acl_track.h"
#include "log.h"
#include "stop.h"
#include "util.h"
#include "ctl.h"
#include "gain.h"
#include "hsprefs.h"
#include "eq.h"
#include "cswitch.h"
#include "rejoin.h"
#include "forgot.h"
#include "connreq.h"
#include "linkq.h"
#include "alerts.h"
#include "avrcp.h"
#include "night.h"
#include "linktune.h"
#include "rest_sys.h"
#include "utf8.h"

#include <pthread.h>
#include <time.h>

#include <sys/stat.h>

#include <errno.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STATE_DIR BTA_STATE_DIR
#define GAIN_PATH STATE_DIR "/gain"          /* text: linear gain, e.g. 5 */
#define KEYVOL_PATH STATE_DIR "/keyvol"      /* "0": earbud next / previous keys stay track keys */
#define DIAG_PATH STATE_DIR "/diag.txt"        /* diagnostics report */
#define CHIP_PATH STATE_DIR "/chip"            /* optional: "mediatek" or "marvell" forces the chip profile */

#define PCM_CAP_FRAMES  1024  /* matches Avcap2 READ_BYTES / (2*sizeof float) */

static void log_choice(const char *what, const headset_ini *ini)
{
    char astr[18];
    hci_addr_str(ini->addr, astr); /* console log only — never committed */
    bta_log("select: %s %s \"%s\" CoD %06x", what, astr,
             ini->name[0] ? ini->name : "-", (unsigned)ini->cod);
}

/* Encrypted ACL with the stored key, then strict SDP A2DP Sink check.
 * Returns 1 with link and psm set; 0 = connect failed; -1 = no sink. */
static int connect_abort(const unsigned char addr[6]);
/* 1 while the current attempt comes from the user (Connect / Reconnect /
 * a pick); background retries show "disconnected", not "connecting", and
 * use one short page per device. */
static int s_user_connect;
/* 1 during a background page nobody pressed for (rejoin after a drop, the
 * idle auto page): another saved headset calling in wins over it. */
static int s_bg_page;
/* Background pages of saved headsets (rejoin after a drop and idle auto
 * pages share it, #29). Reset only by a stream that came up, a Connect /
 * pick by the user, or a real console wake: a page reload, Scan or the
 * return to idle no longer starts a new round of pages. */
static int s_bg_pages;
static void note_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void set_why(const char *key);
static void ctl_set_state(const char *st, const char *dev);
static int probe_link(btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm);
static void idle_pump(hci_t hci, int ms);
static int s_kept_link;
static unsigned char s_target[6];        /* device being paged / paired / used */
static int s_have_target;
static int set_target(const unsigned char *a);
static btlink *s_ready;          /* headset already connected in (gentle rejoin) */
static unsigned s_ready_psm;
static long s_av_fail_ms;   /* last AVDTP failure: the headset needs a moment */     /* the current link is the kept pairing ACL */

/* Idle: keep reading HCI events (link tracking sees a headset that
 * connects by itself) instead of sleeping; nothing is answered here. */
static void idle_pump(hci_t hci, int ms)
{
    unsigned char ev[HCI_PKT_MAX];
    if (!hci.ops || hci.ops->pump(hci.ctx, ms) < 0) { usleep((useconds_t)ms * 1000); return; }
    while (hci.ops->next_event(hci.ctx, ev, (int)sizeof ev) > 0) { }
    while (hci.ops->next_acl(hci.ctx, ev, (int)sizeof ev) > 0) { }
}

/* The Bluetooth USB device is gone (rest mode resets it) and it was not a
 * Stop: everything has to be reopened. */
static int transport_dead(hci_t hci)
{
    if (!hci.ops || bta_stop_requested()) return 0;
    return hci.ops->pump(hci.ctx, 0) < 0 && !bta_stop_requested();
}

static long wall_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* Console slept since the last call (rest mode)? Checked by every idle loop. */
static long s_tick_mono, s_tick_wall;
static int woke_up(void)
{
    long m = now_ms(), w = wall_ms();
    int gap = bta_resume_gap(s_tick_mono, m, s_tick_wall, w, BTA_WAKE_GAP_MS);
    s_tick_mono = m;
    s_tick_wall = w;
    return gap;
}


/* Accept an inbound connection from this one saved device (only while the
 * user's Connect is running). 1 = encrypted link up on `link`. */
static int accept_one(btlink *link, const headset_ini *ini, int ms)
{
    unsigned char a[1][6], k[1][16], kt[1];
    int which = -1;
    memcpy(a[0], ini->addr, 6);
    memcpy(k[0], ini->link_key, 16);
    kt[0] = ini->key_type;
    return btlink_accept(link, (const unsigned char (*)[6])a,
                         (const unsigned char (*)[16])k, kt, 1, ms, &which) && which == 0;
}

/* How long a page may take. A headset that is there answers in a
 * second or two; this only bounds a miss. Long enough that a slow page
 * still finishes, short enough that we do not sit for half a minute. */
#define BTA_PAGE_MS 5000
#define AUTO_OFF_FILE STATE_DIR "/no_auto_connect"   /* kill switch: create the file to turn it off */
#define BTA_LW_MS 25000          /* listen window: full reads, no paging, while a page is open */
#define BTA_LW_REARM_MS 60000    /* a new window earliest this long after the last one ended */
#define BTA_LW_SEEN_MS 8000      /* the page counts as open this long after its last status poll */
#define BTA_DROPPED_LISTEN_MS 10000   /* page to a just-left headset failed: listen this long */
#define BTA_VOLQ_MS     15000   /* page open, no volume report this long: ask the headset again */
#define BTA_VOLQ_PAGE_MS 5000   /* page counts as open while it polled within this */
#define BTA_BATT_WAIT_MS 8000   /* no battery report by then: "Not shown by this headset" */
/* After a hang-up right after encryption: wait this long for its own call. */
#define BTA_CALLBACK_MS 2500
static int probe_after(hci_t hci, btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm);
static void turn_down_other_calls(hci_t hci, const unsigned char target[6]);

static int connect_and_probe(hci_t hci, headset_ini *ini, btlink **linkp,
                             unsigned *psm, int timeout_ms)
{
    btlink *link = NULL;

    *linkp = NULL;
    if (connect_abort(ini->addr)) {
        bta_log("select: connect aborted for a page command");
        return 0;
    }
    if (!s_user_connect && s_av_fail_ms && now_ms() - s_av_fail_ms < 2500) {
        long w = s_av_fail_ms + 2500;
        bta_log("select: waiting %ld ms after the last AVDTP failure", w - now_ms());
        while (now_ms() < w) idle_pump(hci, 50);
    }
    link = btlink_create(hci, 1021, 7);
    if (!link) return 0;
    turn_down_other_calls(hci, ini->addr);   /* nothing else holds the radio */
    (void)btlink_drop_stale(link, ini->addr);
    (void)btlink_pump(link, 50);              /* take in queued events (tracking) */
    {
        /* The headset may have connected to the controller by itself (it
         * pages its last host when it leaves the case). A link we did not
         * open: close it, then page. A request still waiting: accept it. */
        unsigned h = acl_track_handle(ini->addr);
        long age = acl_track_request_age(ini->addr, now_ms());
        if (h) {
            bta_log("select: an ACL to this device already exists (handle %#05x) — closing it", h);
            (void)btlink_drop_handle(link, h, 2500);
        } else if (age >= 0 && age < ACL_REQ_PENDING_MS) {
            /* Its own call is still waiting: take it (a page now fails 0x0b). */
            if (accept_one(link, ini, 2000)) return probe_after(hci, link, ini, linkp, psm);
        }
    }
    if (!btlink_connect(link, ini->addr, 0x01, 0, ini->link_key, ini->key_type,
                        ini->name, (int)sizeof ini->name, timeout_ms)) {
        int ok = 0;
        if (btlink_last_connect_fail() == 0x04 && !connect_abort(ini->addr)) {
            /* Page timeout: the device may connect in on power-up. Listen
             * for its own request during this Connect only. */
            bta_log("select: page timeout — listening briefly for the device to connect in");
            ok = accept_one(link, ini, 2000);
        } else if (!connect_abort(ini->addr) &&
                   (btlink_last_connect_fail() == 0x0B || btlink_last_connect_fail() == 0)) {
            unsigned h = acl_track_handle(ini->addr);
            if (h) {
                /* 0x0b: a link exists after all — close that handle, page once more. */
                bta_log("select: 0x0b — closing the existing link %#05x and paging again", h);
                (void)btlink_drop_handle(link, h, 2500);
                ok = btlink_connect(link, ini->addr, 0x01, 0, ini->link_key, ini->key_type,
                                    ini->name, (int)sizeof ini->name, timeout_ms);
            } else {
                /* No handle of ours. The page was cancelled in btlink.
                 * Do not guess a handle (that drops a pad) and do not sit. */
                long age = acl_track_request_age(ini->addr, now_ms());
                bta_log("select: 0x0b, no headset ACL of ours - page cancelled");
                if (age >= 0 && age < ACL_REQ_PENDING_MS) {
                    bta_log("select: it is calling us (%ld ms ago) - accepting that instead", age);
                    ok = accept_one(link, ini, 2000);
                } else {
                    /* Held elsewhere: most likely the console's own stack
                     * took it. Its Connection Complete may still be on its
                     * way to us: watch for the handle a moment, and if it
                     * shows up close that link (it is this headset's, not
                     * a pad's) and page once more. */
                    long w = now_ms() + 1500;
                    while (!(h = acl_track_any_handle(ini->addr)) && now_ms() < w && !connect_abort(ini->addr))
                        if (btlink_pump(link, 50) < 0) break;
                    if (h) {
                        bta_log("select: the console holds it on handle %#05x - closing that link and paging again", h);
                        (void)btlink_drop_handle(link, h, 2500);
                        ok = btlink_connect(link, ini->addr, 0x01, 0, ini->link_key, ini->key_type,
                                            ini->name, (int)sizeof ini->name, timeout_ms);
                    } else {
                        bta_log("select: held elsewhere and its link is not visible to us");
                    }
                }
            }
        }
        if (!ok) {
            btlink_destroy(link);
            return 0;
        }
    }
    if (!link) return 0;
    return probe_after(hci, link, ini, linkp, psm);
}

/* probe_link, and when a saved headset hangs up right after encryption,
 * give it a moment to call back before anyone pages it again. The Xbox
 * headset drops a link we opened (0x13, ~15 ms after its Device ID lookup)
 * and calls the console itself 0.2-1.1 s later (16 log); accepted, that
 * call streams (12 log). */
static int probe_after(hci_t hci, btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm)
{
    int pr = probe_link(link, ini, linkp, psm);
    if (pr == -2 && ini->ok && !connect_abort(ini->addr)) {
        btlink *in;
        bta_log("select: waiting %d ms for %s to call back", BTA_CALLBACK_MS,
                 ini->name[0] ? ini->name : "the headset");
        if (s_user_connect)
            note_event("%s hung up, waiting for it to call back", ini->name[0] ? ini->name : "The headset");
        in = btlink_create(hci, 1021, 7);
        if (!in) return pr;
        if (!accept_one(in, ini, BTA_CALLBACK_MS)) {
            bta_log("select: no call back");
            btlink_destroy(in);
            return pr;
        }
        pr = probe_link(in, ini, linkp, psm);   /* once: no loop */
    }
    return pr;
}

/* SDP check on an encrypted link; on success the link is handed out. */
static int probe_link(btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm)
{
    int sdp;
    {
        /* Short look for channels the headset opens itself; a link that
         * dropped meanwhile fails at once instead of SDP/AVDTP on a dead link. */
        /* A headset that called us usually opens SDP, then AVDTP itself:
         * give it 1.5 s before we open AVDTP on its link ourselves. */
        long w = now_ms() + (btlink_is_incoming(link) ? 1500 : 150);
        while (now_ms() < w) {
            if (btlink_pump(link, 30) < 0) break;
            if (!btlink_is_up(link) || btlink_chan_find_inbound(link, BTLINK_PSM_AVDTP)) break;
        }
        if (!btlink_is_up(link)) {
            bta_log("select: headset dropped the link right after encryption (reason %#04x)",
                     btlink_last_disc_reason());
            btlink_destroy(link);
            return -2;
        }
    }
    note_event("Connected securely");
    if (ini->ok && (btlink_chan_find_inbound(link, BTLINK_PSM_AVDTP) ||
                    btlink_chan_find_inbound(link, BTLINK_PSM_SDP))) {
        /* A saved audio device that opened SDP/AVDTP to us itself: no need
         * for our own SDP on top of its channels (it can stall them). */
        bta_log("select: headset opened its own channels — skipping our SDP");
        *psm = BTLINK_PSM_AVDTP;
        *linkp = link;
        return 1;
    }
    sdp = sdp_probe_a2dp_sink(link, 6000, psm);
    if (sdp == 0) {
        log_choice("no A2DP Sink in SDP — rejecting", ini);
        btlink_disconnect(link);
        btlink_destroy(link);
        return -1;
    }
    if (sdp < 0)
        bta_log("select: SDP inconclusive — trying AVDTP on PSM %#x "
                 "(Discover must show an Audio SNK)", *psm);
    *linkp = link;
    return 1;
}

#define DEVICES_JSON  STATE_DIR "/devices.json"
#define SELECT_TXT    STATE_DIR "/select.txt"
#define STATUS_TXT    STATE_DIR "/status.txt"
#define PAIRED_INI    STATE_DIR "/paired.ini"
#define SAVED_JSON    STATE_DIR "/saved.json"
#define SELECT_WAIT_S 86400 /* manual mode: wait for a choice indefinitely */
/* A scan (button or page refresh) runs inquiries back to back for
 * SCAN_WINDOW_S. Each result is written to devices.json as it arrives.
 * The list stays until the next scan. */
#define SCAN_WINDOW_S 12   /* short: the radio is shared with the DualSense */

static void write_status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void write_status(const char *fmt, ...)
{
    char line[128];
    FILE *f;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    /* For the Toolbox page: state = first word, detail = whole line. */
    CTL_LOCK(&bta_shared);
    snprintf(bta_shared.detail, sizeof bta_shared.detail, "%s", line);
    {
        size_t i = 0;
        while (line[i] && line[i] != ' ' && i + 1 < sizeof bta_shared.state) {
            bta_shared.state[i] = line[i];
            i++;
        }
        bta_shared.state[i] = 0;
    }
    CTL_UNLOCK(&bta_shared);
    f = fopen(STATUS_TXT ".tmp", "w");
    if (!f) return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
    rename(STATUS_TXT ".tmp", STATUS_TXT);
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

/* Runtime-only list of audio candidates for the chooser page. Written
 * atomically (tmp + rename). Addresses live only on the console. */
static int s_dev_quiet;               /* live updates during a scan: no log line */

static void write_devices(const a2dp_inq_dev *found, const int *order, int n)
{
    FILE *f = fopen(DEVICES_JSON ".tmp", "w");
    int i, w = 0;
    if (!f) {
        bta_log("select: cannot write %s", DEVICES_JSON);
        return;
    }
    fprintf(f, "{\n  \"version\": 1,\n  \"scanned_ms\": %ld,\n  \"devices\": [", now_ms());
    for (i = 0; i < n; i++) {
        const a2dp_inq_dev *d = &found[order[i]];
        char astr[18];
        if (bta_block_auto(d->addr, d->cod, d->name)) {
            char ba[18];
            hci_addr_str(d->addr, ba);
            bta_log("blocklist: %s CoD %06x \"%s\" is a game controller - auto-blocked", ba,
                     (unsigned)d->cod, d->name);
        }
        if (bta_block_has(d->addr)) continue;            /* #34: blocklist */
        if (bta_dev_rank(d->cod, d->name) < 0) continue;   /* never list TVs, phones, car kits */
        hci_addr_str(d->addr, astr);
        fprintf(f, "%s\n    {\"index\": %d, \"addr\": \"%s\", \"name\": ",
                w++ ? "," : "", i, astr);
        json_str(f, d->name);
        {
            const char *k = bta_dev_kind(d->cod, d->name);
            fprintf(f, ", \"cod\": \"%06x\", \"kind\": \"%s\", \"rssi\": ", (unsigned)d->cod,
                    k ? k : "audio");
        }
        if (d->have_rssi) fprintf(f, "%d}", d->rssi);
        else fprintf(f, "null}");
    }
    fprintf(f, "\n  ]\n}\n");
    fclose(f);
    rename(DEVICES_JSON ".tmp", DEVICES_JSON);
    if (!s_dev_quiet) bta_log("select: wrote %d device(s) to %s", w, DEVICES_JSON);
}


/* ---- last-seen devices: merged within a scan, kept until the next one -- */
static a2dp_inq_dev s_seen[A2DP_INQ_MAX];
static long s_seen_ms[A2DP_INQ_MAX];
static int s_nseen;

static void seen_clear(void)
{
    s_nseen = 0;
    a2dp_rank_log_reset();
}

static void seen_merge(const a2dp_inq_dev *devs, int n)
{
    long now = now_ms();
    int i, j;
    /* No time expiry: what the last scan found stays listed until the
     * next Scan press (seen_clear). */
    for (i = 0; i < n; i++) {
        for (j = 0; j < s_nseen; j++)
            if (!memcmp(s_seen[j].addr, devs[i].addr, 6)) break;
        if (j == s_nseen) {
            if (s_nseen >= A2DP_INQ_MAX) continue;
            s_nseen++;
            s_seen[j] = devs[i];
        } else {
            char keep[A2DP_NAME_MAX];
            memcpy(keep, s_seen[j].name, sizeof keep);
            s_seen[j] = devs[i];
            if (!s_seen[j].name[0]) memcpy(s_seen[j].name, keep, sizeof keep);
        }
        s_seen_ms[j] = now;
    }
}

/* Merge results and rewrite devices.json from the last-seen list. */
static int seen_publish(const a2dp_inq_dev *devs, int n, a2dp_inq_dev *found,
                        int *order, int *nfound)
{
    int ncand;
    seen_merge(devs, n);
    memcpy(found, s_seen, sizeof s_seen);
    *nfound = s_nseen;
    ncand = a2dp_rank_sinks(found, *nfound, NULL, order, A2DP_INQ_MAX);
    write_devices(found, order, ncand);
    return ncand;
}

static void inquiry_progress(const a2dp_inq_dev *devs, int n)
{
    a2dp_inq_dev f[A2DP_INQ_MAX];
    int o[A2DP_INQ_MAX], nf;
    s_dev_quiet = 1;
    (void)seen_publish(devs, n, f, o, &nf);
    s_dev_quiet = 0;
}

/* ---- web commands (select.txt) and the saved-device list ------------- */
enum { CMD_NONE, CMD_ADDR, CMD_INDEX, CMD_SCAN, CMD_RECONNECT, CMD_FORGET_CUR };
typedef struct { int kind, index, user; unsigned char addr[6]; } bta_cmd;   /* user: Scan button */

static headset_ini s_paired[PAIRED_MAX];
static int s_npaired;
static bta_cmd s_pending;              /* command that ended the last session */
static bta_cswitch s_cs;               /* codec switch that needs a reconnect */

static void publish_saved(const headset_ini *cur)
{
    char js[4096];
    int n = paired_json(s_paired, s_npaired, cur && cur->ok ? cur->addr : NULL, js, sizeof js);
    FILE *f;
    if (n < 0 || !(f = fopen(SAVED_JSON ".tmp", "w"))) return;
    fwrite(js, 1, (size_t)n, f);
    fclose(f);
    rename(SAVED_JSON ".tmp", SAVED_JSON);
}

/* The device the user picked last wins: for WANT_HOLD_S after a pick,
 * auto-reconnect only tries that one, so it cannot steal the link back
 * to the previous headset. */
#define WANT_HOLD_S 120
static unsigned char s_want[6];
static long s_want_until;

static void want_device(const unsigned char addr[6])
{
    memcpy(s_want, addr, 6);
    s_want_until = now_ms() + WANT_HOLD_S * 1000L;
}

static int want_blocks(const unsigned char addr[6])
{
    return s_want_until && now_ms() < s_want_until && memcmp(s_want, addr, 6) != 0;
}

/* Saved devices the user disconnected by hand: auto-reconnect leaves them
 * alone until Connect is pressed for them (or Bluetooth audio restarts). */
static unsigned char s_hold[PAIRED_MAX][6];
static unsigned char s_hold_man[PAIRED_MAX];   /* 1: Disconnect pressed for it */
static int s_nhold;

static long s_hold_ms;     /* when the last hold was set */
static int hold_idx(const unsigned char a[6])
{
    int i;
    for (i = 0; i < s_nhold; i++) if (!memcmp(s_hold[i], a, 6)) return i;
    return -1;
}
static int held(const unsigned char a[6])
{
    return hold_idx(a) >= 0;
}

/* Kept out of auto-accept and background pages right now. A manual
 * Disconnect holds it until the user picks it again (Connect, Reconnect,
 * a press on its row); a switch to another headset only for 30 s. */
static int held_now(const unsigned char a[6], long now)
{
    int i = hold_idx(a);
    return i >= 0 && (s_hold_man[i] || now - s_hold_ms < 30000);
}

static void hold_add(const unsigned char a[6], int manual)
{
    int i = hold_idx(a);
    s_hold_ms = now_ms();
    if (i >= 0) { if (manual) s_hold_man[i] = 1; return; }
    if (s_nhold >= PAIRED_MAX) return;
    s_hold_man[s_nhold] = (unsigned char)(manual != 0);
    memcpy(s_hold[s_nhold++], a, 6);
    bta_log("saved: auto-reconnect paused for the disconnected device%s",
             manual ? " (until it is picked again)" : "");
}

/* The saved headset we disconnected last (switch / Disconnect) and when.
 * Its callback right after is accepted and closed cleanly, never turned
 * down busy (the Xbox Wireless Headset stops answering pages after that
 * until power cycled). */
static bta_dropped s_dropped;
static struct { unsigned char addr[6]; long t; int on; } s_accdrop;

/* Accept a just-left headset's call and close it with 0x13 once its ACL is
 * up (see the conn-req tick). */
static void accept_drop(hci_t hci, const unsigned char a[6])
{
    btlink_accept_request(hci, a, 1);
    memcpy(s_accdrop.addr, a, 6);
    s_accdrop.t = now_ms();
    s_accdrop.on = 1;
}

static void hold_clear(const unsigned char a[6])
{
    int i;
    for (i = 0; i < s_nhold; i++)
        if (!memcmp(s_hold[i], a, 6)) {
            memmove(s_hold[i], s_hold[i + 1], (size_t)(s_nhold - i - 1) * 6);
            memmove(s_hold_man + i, s_hold_man + i + 1, (size_t)(s_nhold - i - 1));
            s_nhold--;
            return;
        }
}


/* Never lose a good name/CoD: fill blanks from the saved entry or the scan. */
static void keep_identity(headset_ini *d)
{
    int i, s = paired_find(s_paired, s_npaired, d->addr);
    int blank = !d->name[0] || !strcmp(d->name, "-");
    if (s >= 0) {
        if (blank && s_paired[s].name[0] && strcmp(s_paired[s].name, "-")) {
            snprintf(d->name, sizeof d->name, "%s", s_paired[s].name); blank = 0;
        }
        if (!d->cod) d->cod = s_paired[s].cod;
    }
    for (i = 0; i < s_nseen; i++)
        if (!memcmp(s_seen[i].addr, d->addr, 6)) {
            if (blank && s_seen[i].name[0]) { snprintf(d->name, sizeof d->name, "%s", s_seen[i].name); blank = 0; }
            if (!d->cod) d->cod = s_seen[i].cod;
        }
}

static void remember_device(const headset_ini *din)
{
    headset_ini dd = *din, *d = &dd;
    if (!d->ok) return;
    bta_forgot_clear(d->addr);
    keep_identity(d);
    paired_put(s_paired, &s_npaired, PAIRED_MAX, d);
    if (!paired_save(PAIRED_INI, s_paired, s_npaired))
        bta_log("saved: cannot write %s", PAIRED_INI);
    publish_saved(d);
}

/* Makes saved entry i the current headset (headset.ini). */
static int use_saved(int i, headset_ini *ini)
{
    if (i < 0 || i >= s_npaired) return 0;
    *ini = s_paired[i];
    ini->ok = ini->have_addr = 1;
    keep_identity(ini);
            if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
    publish_saved(ini);
    return 1;
}

/* A page command is waiting: long scans stop early for it. */
static unsigned s_cmd_seen;           /* last bta_shared.cmd_seq taken by poll_cmd */

static int cmd_waiting(void)
{
    unsigned seq;
    CTL_LOCK(&bta_shared);
    seq = bta_shared.cmd_seq;
    CTL_UNLOCK(&bta_shared);
    return seq != s_cmd_seen;
}

/* Another saved headset (not addr, not one just disconnected by hand) has
 * a call waiting at the controller: the user took it out of its case. */
static int other_saved_calling(const unsigned char addr[6])
{
    int i;
    long now = now_ms();
    for (i = 0; i < s_npaired; i++) {
        const unsigned char *a = s_paired[i].addr;
        long age;
        if (!memcmp(a, addr, 6)) continue;
        if (held_now(a, now)) continue;
        age = acl_track_request_age(a, now);
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(a)) {
            static long logged;
            if (now - logged > 2000) {
                logged = now;
                bta_log("select: another saved headset is calling in — stopping the background page for it");
            }
            return 1;
        }
    }
    return 0;
}

/* Stop the page / listen in progress for addr: a background attempt yields
 * to any page command; a user attempt yields to a Forget of it, a pick of
 * another device, Scan or Reconnect. */
static int s_rejoining;                    /* gentle_rejoin runs for s_rejoin_addr */
static unsigned char s_rejoin_addr[6];
static long s_lw_until;                    /* listen window open until (0 = none) */
static long s_lw_last_end;                 /* when the last window ended */
static int  s_lw_used;                     /* a window already ran in this idle period */
static int connect_abort(const unsigned char addr[6])
{
    FILE *f;
    char line[64];
    unsigned char a[6];
    int stop = 1, reset = 0, disc = 0;
    if (bta_stop_requested()) return 1;   /* Stop / exit: cancel the page now */
    CTL_LOCK(&bta_shared);
    reset = bta_shared.req_reset;
    disc = bta_shared.req_disconnect;
    if (bta_shared.req_adapter) { CTL_UNLOCK(&bta_shared); return 1; }  /* Settings: leave this radio */
    CTL_UNLOCK(&bta_shared);
    if (reset) return 1;                 /* drop our page, not anyone else's */
    if (disc) return 1;                  /* Disconnect pressed while it was connecting */
    if (!s_user_connect && (s_bg_page || (s_rejoining && !memcmp(addr, s_rejoin_addr, 6)))) {
        /* Disconnect pressed: no background page or rejoin of it goes on */
        int off;
        CTL_LOCK(&bta_shared);
        off = bta_shared.paused || bta_shared.req_disconnect;
        CTL_UNLOCK(&bta_shared);
        if (off) return 1;
    }
    if (s_bg_page && other_saved_calling(addr)) return 1;   /* taken out of its case: it wins */
    if (!cmd_waiting()) return 0;
    if (!s_user_connect) return 1;
    f = fopen(SELECT_TXT, "r");
    if (!f) return 0;
    if (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "forget ", 7))
            stop = headset_parse_addr(line + 7, a) && !memcmp(a, addr, 6);
        else if (!strcmp(line, "reconnect"))
            stop = 1;
        else if (!strcmp(line, "scan"))
            stop = 0;                    /* a refresh scan must not cancel this page */
        else if (!strcmp(line, "scanu"))
            stop = 1;                    /* the Scan button: the user wants the list */
        else if (headset_parse_addr(line, a))
            stop = 1;                    /* a new press starts again, same headset too */
    }
    fclose(f);
    return stop;
}

static int btlink_forget_abort(const unsigned char addr[6])
{
    return connect_abort(addr);
}

/* The waiting page command is a Connect / Reconnect that this headset
 * answers (its own address, or Reconnect while it is a saved one). */
static int press_is_for(const unsigned char addr[6])
{
    FILE *f;
    char line[64];
    unsigned char a[6];
    int yes = 0;
    if (!cmd_waiting()) return 0;
    f = fopen(SELECT_TXT, "r");
    if (!f) return 0;
    if (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "reconnect")) yes = paired_find(s_paired, s_npaired, addr) >= 0;
        else if (strncmp(line, "forget ", 7) && headset_parse_addr(line, a)) yes = !memcmp(a, addr, 6);
    }
    fclose(f);
    return yes;
}

/* A saved device answered a page or connected in: show "connecting" now. */
static void on_acl_up(const unsigned char addr[6])
{
    int i = paired_find(s_paired, s_npaired, addr);
    const char *nm = i >= 0 && s_paired[i].name[0] ? s_paired[i].name : "-";
    note_event("Connecting to %s", i >= 0 && s_paired[i].name[0] ? nm : "the headset");
    write_status("connecting %s", nm);
    ctl_set_state("connecting", i >= 0 ? s_paired[i].name : NULL);
}

static int s_stream_up;            /* run_session is streaming to ini */
/* Rest mode: the watcher asks the stream to stop (s_rest_stop), the stream
 * leaves s_rest_resume set, the watcher or the idle loop's own clock check
 * sees the wake (s_rest_wake) and the idle loop connects again. */
static volatile int s_rest_stop, s_rest_resume, s_rest_wake;
static void prefs_forget(const unsigned char addr[6]);

/* Deletes everything saved for addr: key (paired.ini, headset.ini when it
 * is the current one), its settings file, its saved.json row. It is then
 * not accepted or paged again until it is paired again. */
static void forget_device(const unsigned char addr[6], headset_ini *ini, int cur)
{
    if (paired_drop(s_paired, &s_npaired, addr)) paired_save(PAIRED_INI, s_paired, s_npaired);
    hold_clear(addr);
    if (!memcmp(s_want, addr, 6)) s_want_until = 0;
    prefs_forget(addr);
    bta_forgot_add(addr);
    acl_track_request_clear(addr);
    if (cur || (ini->ok && !memcmp(ini->addr, addr, 6))) {
        unlink(HEADSET_INI_PATH);
        memset(ini, 0, sizeof *ini);
    }
    publish_saved(ini);
}

/* Reads and deletes select.txt. "forget" is handled here; forgetting the
 * current headset turns into a scan (while streaming: CMD_FORGET_CUR, the
 * stream disconnects cleanly first and deletes after). */
static int poll_cmd(bta_cmd *c, headset_ini *ini)
{
    FILE *f;
    char line[64];
    CTL_LOCK(&bta_shared);
    s_cmd_seen = bta_shared.cmd_seq;           /* consumed, whether or not the file reads */
    CTL_UNLOCK(&bta_shared);
    f = fopen(SELECT_TXT, "r");
    memset(c, 0, sizeof *c);
    if (!f) return 0;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    unlink(SELECT_TXT);
    line[strcspn(line, "\r\n")] = 0;
    if (!strcmp(line, "scan")) c->kind = CMD_SCAN;
    else if (!strcmp(line, "scanu")) { c->kind = CMD_SCAN; c->user = 1; }
    else if (!strcmp(line, "reconnect")) c->kind = CMD_RECONNECT;
    else if (!strncmp(line, "forget ", 7) && headset_parse_addr(line + 7, c->addr)) {
        int cur = ini->ok && !memcmp(ini->addr, c->addr, 6);
        int fi = paired_find(s_paired, s_npaired, c->addr), shown = 0;
        if (fi >= 0 && s_paired[fi].name[0]) {
            CTL_LOCK(&bta_shared);
            shown = !strcmp(bta_shared.device, s_paired[fi].name);
            CTL_UNLOCK(&bta_shared);
        }
        /* shown: it is the one being connected right now (maybe not headset.ini) */
        if (bta_forget_action(cur, s_stream_up) == BTA_FORGET_AFTER_DISCONNECT) {
            bta_log("saved: Forget of the connected headset — disconnecting it first");
            c->kind = CMD_FORGET_CUR;
            bta_log("select: page command received: \"%s\"", line);
            return 1;
        }
        bta_log("saved: forgot a device%s", cur || shown ? " (the current one)" : "");
        forget_device(c->addr, ini, cur);
        if (cur || shown) {
            c->kind = CMD_SCAN;            /* disconnect it and show the chooser */
            ctl_set_state("scanning", NULL);
            CTL_LOCK(&bta_shared);
            bta_shared.device[0] = 0;
            CTL_UNLOCK(&bta_shared);
            write_status("scanning");
        }
        publish_saved(ini);
    } else if (headset_parse_addr(line, c->addr)) c->kind = CMD_ADDR;
    else if (line[0] >= '0' && line[0] <= '9') { c->kind = CMD_INDEX; c->index = atoi(line); }
    else if (line[0]) bta_log("select: ignoring \"%s\"", line);
    if (c->kind != CMD_NONE) bta_log("select: page command received: \"%s\"", line);
    return c->kind != CMD_NONE;
}

static int connect_and_probe(hci_t hci, headset_ini *ini, btlink **linkp,
                             unsigned *psm, int timeout_ms);

/* Status label for a connect_and_probe failure. */
static const char *conn_fail_label(int r)
{
    if (r == -1) return "not-a2dp-sink";
    if (btlink_last_connect_fail() == 0x04) return "page-timeout";
    if (btlink_last_connect_fail() == 0x0B) return "link-held-elsewhere";
    return "connect-failed";
}
static void set_why(const char *key);
static void ctl_set_state(const char *st, const char *dev);

/* Pair the chosen device (saves headset.ini), reconnect, SDP-check. */
static int try_device_(a2dp_session *asess, hci_t hci, const a2dp_inq_dev *d,
                       headset_ini *ini, btlink **linkp, unsigned *psm);
static int try_device(a2dp_session *asess, hci_t hci, const a2dp_inq_dev *d,
                      headset_ini *ini, btlink **linkp, unsigned *psm)
{
    unsigned char prev[6];
    int had, r;
    memcpy(prev, s_target, 6);
    had = set_target(d->addr);
    r = try_device_(asess, hci, d, ini, linkp, psm);
    set_target(had ? prev : NULL);
    return r;
}

static int try_device_(a2dp_session *asess, hci_t hci, const a2dp_inq_dev *d,
                       headset_ini *ini, btlink **linkp, unsigned *psm)
{
    a2dp_pair_result pr;

    bta_log("select: trying CoD %06x \"%s\"", (unsigned)d->cod,
             d->name[0] ? d->name : "-");
    write_status("pairing %s", d->name[0] ? d->name : "-");
    bta_notify("notify.bt_audio.pairing", d->name[0] ? d->name : "?");
    memset(&pr, 0, sizeof pr);
    *linkp = NULL;
    a2dp_pair_keep_acl = 1;
    {
        int okp = a2dp_pair(asess, d, &pr);
        a2dp_pair_keep_acl = 0;
        if (!okp || !headset_ini_load(ini)) {
            if (okp && pr.handle >= 0) {          /* no ini: release the kept link */
                btlink *t = btlink_create(hci, 1021, 7);
                if (t) { (void)btlink_drop_handle(t, (unsigned)pr.handle, 1500); btlink_destroy(t); }
            }
            if (pr.need_pair_mode)
                note_event("%s didn't pair. Put it in pairing mode (hold the pair button until it flashes fast) and try again.",
                           d->name[0] ? d->name : "The headset");
            write_status("error pair-failed");
            return 0;
        }
    }
    if (d->name[0] && (!ini->name[0] || !strcmp(ini->name, "-")))
        snprintf(ini->name, sizeof ini->name, "%s", d->name);
    if (!ini->cod) ini->cod = d->cod;
    keep_identity(ini);
    if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
    remember_device(ini);              /* paired: keep the key even if the next step fails */
    if (pr.handle >= 0) {
        /* Stay on the pairing link (some headsets stop answering pages once
         * it drops). Fresh L2CAP state, ~300 ms settle, then SDP. */
        btlink *k = btlink_create(hci, 1021, 7);
        int sdp = 0;
        if (k && btlink_adopt(k, (unsigned)pr.handle, ini->addr, ini->link_key,
                              ini->key_type, ini->name)) {
            long w = now_ms() + 300;
            while (now_ms() < w) if (btlink_pump(k, 30) < 0) break;
            if (btlink_chan_find_inbound(k, BTLINK_PSM_AVDTP)) {
                bta_log("select: headset opened AVDTP on the pairing link — skipping SDP");
                *psm = BTLINK_PSM_AVDTP;
                sdp = 1;
            } else if (btlink_is_up(k)) {
                /* One quick SDP try; a stuck channel means re-page instead. */
                btlink_set_cfg_timeout(k, 3500);
                sdp_one_round = 1;
                sdp = sdp_probe_a2dp_sink(k, 4000, psm);
                sdp_one_round = 0;
                btlink_set_cfg_timeout(k, 0);
            } else {
                sdp = -2;
            }
            if (sdp == 0) {
                log_choice("no A2DP Sink in SDP — rejecting", ini);
                btlink_disconnect(k);
                btlink_destroy(k);
                write_status("error not-a2dp-sink");
                return 0;
            }
            if (sdp > 0) {
                *linkp = k;
                s_kept_link = 1;
                log_choice("chosen", ini);
                write_status("connected %s", ini->name[0] ? ini->name : "-");
                return 1;
            }
        }
        if (k && !btlink_is_up(k) && !connect_abort(ini->addr)) {
            /* The headset itself dropped the new link: it usually comes
             * back on its own. Listen for it (stored key) before paging. */
            bta_log("select: headset closed the pairing link, listening up to %d s for its call before paging",
                     BTA_PAIR_CALLBACK_MS / 1000);
            btlink_destroy(k);
            k = btlink_create(hci, 1021, 7);          /* fresh state for the new link */
            if (k && accept_one(k, ini, BTA_PAIR_CALLBACK_MS)) {
                int pr2 = probe_link(k, ini, linkp, psm);
                if (pr2 == 1) {
                    log_choice("chosen", ini);
                    write_status("connected %s", ini->name[0] ? ini->name : "-");
                    return 1;
                }
                if (pr2 == -1) { write_status("error not-a2dp-sink"); return 0; }
                if (pr2 < 0) return 0;                                /* k freed */  /* k freed */
            }
        }
        /* SDP did not work on the kept link: close it, page as before. */
        bta_log("select: SDP on the pairing link failed (%d) — closing it and paging", sdp);
        if (k) {
            if (btlink_is_up(k)) btlink_disconnect(k);
            /* down already (headset closed it): nothing to close — handles
             * are reused controller-wide, never close one blindly */
            btlink_destroy(k);
        }
        {
            long w = now_ms() + 1000;
            while (now_ms() < w) idle_pump(hci, 50);
        }
    }
    {
        int r = connect_and_probe(hci, ini, linkp, psm, 45000);
        if (r != 1) {
            write_status("error %s", conn_fail_label(r));
            return 0;
        }
    }
    log_choice("chosen", ini);
    remember_device(ini);
    write_status("connected %s", ini->name[0] ? ini->name : "-");
    return 1;
}


/* Page scan: the headset connects in on its own (power on, out of the case).
 * 1 = encrypted link probed and handed out. */
static int listen_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm, int ms)
{
    btlink *link;
    int pr;
    if (!ini || !ini->ok || ms <= 0) return 0;
    link = btlink_create(hci, 1021, 7);
    if (!link) return 0;
    if (!accept_one(link, ini, ms)) {
        btlink_destroy(link);
        return 0;
    }
    if (press_is_for(ini->addr)) {
        /* The Connect press was for this headset, which joined by itself: done. */
        bta_cmd c;
        (void)poll_cmd(&c, ini);
        bta_log("select: that press is answered by the incoming link");
    }
    pr = probe_link(link, ini, linkp, psm);
    return pr == 1;
}

/* Idle: accept any saved headset that connects in (power on, out of its
 * case). Never one the user disconnected by hand until it is picked again;
 * one left by a switch only after 30 s. 1 = link probed and handed out, *ini is
 * then that headset (saved as the current one). */
static int listen_any_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm, int ms)
{
    unsigned char a[8][6], k[8][16], kt[8];
    int idx[8], n = 0, i, which = -1, pr;
    btlink *link;
    headset_ini cand;
    for (i = 0; i < s_npaired && n < 8; i++) {
        if (held_now(s_paired[i].addr, now_ms())) continue;
        memcpy(a[n], s_paired[i].addr, 6);
        memcpy(k[n], s_paired[i].link_key, 16);
        kt[n] = s_paired[i].key_type;
        idx[n++] = i;
    }
    if (!n) {                               /* nobody to listen for: wait, but in */
        long end = now_ms() + ms;           /* short slices so a press is seen */
        while (now_ms() < end && !bta_stop_requested() && !cmd_waiting())
            idle_pump(hci, 50);
        return 0;
    }
    link = btlink_create(hci, 1021, 7);
    if (!link) return 0;
    if (!btlink_accept(link, (const unsigned char (*)[6])a, (const unsigned char (*)[16])k, kt, n,
                       ms, &which) || which < 0 || which >= n) {
        btlink_destroy(link);
        return 0;
    }
    cand = s_paired[idx[which]];
    cand.ok = cand.have_addr = 1;
    if (press_is_for(cand.addr)) {          /* a press for it is answered by this link */
        bta_cmd c;
        (void)poll_cmd(&c, &cand);
    }
    if (held(cand.addr)) {                  /* a switch hold that ran out: auto-connect is back */
        hold_clear(cand.addr);
        CTL_LOCK(&bta_shared);
        bta_shared.paused = 0;
        CTL_UNLOCK(&bta_shared);
    }
    note_event("%s turned on, connecting", cand.name[0] ? cand.name : "Headset");
    pr = probe_link(link, &cand, linkp, psm);
    if (pr != 1) return 0;
    *ini = cand;
    keep_identity(ini);
    if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
    remember_device(ini);
    publish_saved(ini);
    return 1;
}

static int saved_peer(const unsigned char addr[6])
{
    return paired_find(s_paired, s_npaired, addr) >= 0 || bta_forgot_has(addr);
}

/* Connecting to target: a call still waiting from another of our saved (or
 * forgotten) headsets, e.g. the one just disconnected calling back, is
 * turned down first so the controller is not busy with it. */
static void turn_down_other_calls(hci_t hci, const unsigned char target[6])
{
    int i;
    long now = now_ms();
    for (i = 0; i < s_npaired + bta_forgot_count(); i++) {
        const unsigned char *a = i < s_npaired ? s_paired[i].addr : bta_forgot_at(i - s_npaired);
        long age;
        if (!a || !memcmp(a, target, 6)) continue;
        age = acl_track_request_age(a, now);
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(a)) {
            if (i < s_npaired && bta_dropped_recent(&s_dropped, a, now, BTA_DROPPED_MS)) accept_drop(hci, a);
            else btlink_reject_request(hci, a, 0x0D);
        }
    }
}

/* --- every incoming connection request gets an answer ----------------- */
static unsigned char s_stream_addr[6];   /* valid while s_stream_up */
static volatile int s_switch_req;        /* a saved headset called while we stream */
static unsigned char s_switch_addr[6];

static int set_target(const unsigned char *a)
{
    int had = s_have_target;
    if (a) { memcpy(s_target, a, 6); s_have_target = 1; }
    else s_have_target = 0;
    return had;
}

#define BTA_YIELD_MS 8000

static void conn_req_hook(hci_t hci, const unsigned char *ev, int n)
{
    long now = now_ms();
    if (ev && n >= 12) {
        const unsigned char *a = ev + 2;
        unsigned cod = (unsigned)ev[8] | ((unsigned)ev[9] << 8) | ((unsigned)ev[10] << 16);
        int si = paired_find(s_paired, s_npaired, a), d;
        bta_cr_in in;
        char astr[18];
        if (ev[11] != 0x01) return;                  /* SCO/eSCO: not ours */
        memset(&in, 0, sizeof in);
        if (bta_block_auto(a, cod, NULL)) {
            hci_addr_str(a, astr);
            bta_log("blocklist: %s CoD %06x is a game controller - auto-blocked", astr, cod);
        }
        in.blocked = bta_block_has(a);
        /* Audio class, or a saved headset (earbuds with an odd CoD were
         * allowed by name when paired) that is not a controller. */
        in.is_av = bta_cod_is_av(cod) ||
                   (si >= 0 && !bta_block_is_controller(cod, s_paired[si].name));
        in.saved = si >= 0;
        in.forgotten = bta_forgot_has(a);
        in.is_target = s_have_target && !memcmp(a, s_target, 6);
        in.streaming_other = s_stream_up && memcmp(a, s_stream_addr, 6) != 0;
        in.busy_other = (s_have_target && !in.is_target) ||
                        (s_stream_up && !memcmp(a, s_stream_addr, 6));
        in.held = held(a) && (s_stream_up || held_now(a, now));
        in.bg_page = s_bg_page && s_have_target && !in.is_target && !s_stream_up;
        in.just_dropped = in.saved && bta_dropped_recent(&s_dropped, a, now, BTA_DROPPED_MS);
        d = bta_connreq_decide(&in);
        hci_addr_str(a, astr);
        bta_log("conn-req: %s CoD %06x%s%s%s -> %s", astr, cod,
                 in.blocked ? " blocked" : "",
                 in.saved ? " saved" : in.forgotten ? " forgotten" : "",
                 in.is_target ? " (target)" : "", bta_connreq_name(d));
        switch (d) {
        case BTA_CR_REJECT_UNKNOWN: btlink_reject_request(hci, a, 0x0F); break;
        case BTA_CR_REJECT_BUSY:    btlink_reject_request(hci, a, 0x0D); break;
        case BTA_CR_ACCEPT_DROP:    accept_drop(hci, a); break;
        case BTA_CR_SWITCH:
            memcpy(s_switch_addr, a, 6);
            s_switch_req = 1;
            break;
        case BTA_CR_LEAVE:
            /* #34: not ours (a pad): we already took its request off the
             * pipe, so get out of the way for its retry and its pairing. */
            hci_usb_yield(BTA_YIELD_MS);
            break;
        default: break;                               /* TAKE: accepted by the state machine */
        }
        return;
    }
    {
        /* #34: tell the transport what our link needs (fewer reads armed =
         * more of the pad's traffic reaches the system). Sticky: a saved
         * headset that dropped is rejoining, so its call-back is caught. */
        hci_usb_hint(s_stream_up, s_have_target, s_rejoining || s_lw_until > 0);
        /* Safety net: a call from one of ours that nobody took within 5 s
         * is turned down (busy) before it blocks pages for ~25 s. */
        static long last;
        int i;
        if (s_accdrop.on) {
            /* A just-left headset we accepted: close it cleanly once up,
             * unless the user picked it again meanwhile. */
            unsigned h = acl_track_handle(s_accdrop.addr);
            if (s_have_target && !memcmp(s_target, s_accdrop.addr, 6)) {
                s_accdrop.on = 0;
                bta_log("conn-req: the headset that called back was picked again, keeping it");
            } else if (h) {
                btlink_hci_disconnect(hci, h, 0x13);
                s_accdrop.on = 0;
            } else if (now - s_accdrop.t > 5000) {
                s_accdrop.on = 0;
                bta_log("conn-req: the accepted call never came up");
            }
        }
        if (now - last < 500) return;
        last = now;
        for (i = 0; i < s_npaired + bta_forgot_count(); i++) {
            const unsigned char *a = i < s_npaired ? s_paired[i].addr : bta_forgot_at(i - s_npaired);
            long age;
            if (!a) continue;
            if (s_have_target && !memcmp(a, s_target, 6)) continue;
            if (s_switch_req && !memcmp(a, s_switch_addr, 6)) continue;
            age = acl_track_request_age(a, now);
            if (age < 5000 || age >= ACL_REQ_PENDING_MS || acl_track_handle(a)) continue;
            bta_log("conn-req: nobody took a call for %ld ms -> turning it down", age);
            btlink_reject_request(hci, a, i < s_npaired ? 0x0D : 0x0F);
        }
    }
}

/* Never leave a saved headset's call unanswered (it blocks our pages to it
 * with 0x0b until the controller times it out, ~25 s). One the user just
 * disconnected by hand is turned down; any other is accepted and connected.
 * Other devices (pads) are left to the system. 1 = link handed out. */
static int answer_saved_calls(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm)
{
    int i, take = 0;
    long now = now_ms();
    for (i = 0; i < bta_forgot_count(); i++) {        /* forgotten: not until paired again */
        const unsigned char *fa = bta_forgot_at(i);
        long age = acl_track_request_age(fa, now);
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(fa))
            btlink_reject_request(hci, fa, 0x0F);
    }
    for (i = 0; i < s_npaired; i++) {
        long age = acl_track_request_age(s_paired[i].addr, now);
        if (age < 0 || age >= ACL_REQ_PENDING_MS || acl_track_handle(s_paired[i].addr)) continue;
        if (bta_dropped_recent(&s_dropped, s_paired[i].addr, now, BTA_DROPPED_MS)) {
            accept_drop(hci, s_paired[i].addr);
            continue;
        }
        if (held_now(s_paired[i].addr, now)) {
            btlink_reject_request(hci, s_paired[i].addr, 0x0D);
            continue;
        }
        take = 1;
    }
    if (!take) return 0;
    return listen_any_saved(hci, ini, linkp, psm, 2500);
}

/* Reconnect with a saved key (no pairing). 1 = link ready. */
static int try_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm, int timeout_ms)
{
    int r, held_elsewhere;
    if (!ini->ok) return 0;
    log_choice("reconnecting saved", ini);
    if (s_user_connect) {
        note_event("Calling %s", ini->name[0] ? ini->name : "the headset");
        write_status("connecting %s", ini->name[0] ? ini->name : "-");
        ctl_set_state("connecting", ini->name);
    } else {
        write_status("disconnected waiting for %s", ini->name[0] ? ini->name : "-");
        ctl_set_state("disconnected", ini->name);
    }
    {
        unsigned char prev[6];
        int had;
        memcpy(prev, s_target, 6);
        had = set_target(ini->addr);
        r = connect_and_probe(hci, ini, linkp, psm, timeout_ms);
        set_target(had ? prev : NULL);
    }
    if (r == 1) {
        remember_device(ini);
        if (press_is_for(ini->addr)) {        /* a second press of it: already done */
            bta_cmd c;
            (void)poll_cmd(&c, ini);
        }
        return 1;
    }
    bta_log("select: saved device did not answer (%s)", conn_fail_label(r));
    if (s_user_connect && r != -1 && r != -2 &&
        bta_dropped_recent(&s_dropped, ini->addr, now_ms(), BTA_DROPPED_PAGE_MS)) {
        /* We left it a moment ago and it does not answer pages: some
         * (Xbox Wireless Headset) only come back by calling in. Listen for
         * it a while, then ask for a power cycle. */
        const char *nm = ini->name[0] ? ini->name : "the headset";
        int ok;
        unsigned char prev[6];
        int had;
        bta_log("select: %s left a moment ago, listening %d s for it to connect in", nm, BTA_DROPPED_LISTEN_MS / 1000);
        memcpy(prev, s_target, 6);
        had = set_target(ini->addr);
        ok = listen_saved(hci, ini, linkp, psm, BTA_DROPPED_LISTEN_MS);
        set_target(had ? prev : NULL);
        (void)woke_up();
        if (ok) {
            remember_device(ini);
            return 1;
        }
        if (cmd_waiting() || bta_stop_requested()) return 0;   /* stopped by a press, not a timeout */
        note_event("Turn %s off and on to reconnect", nm);
        set_why("powercycle");
        return 0;
    }
    /* 0x0b with no link of ours and not one we left a moment ago: another
     * host (the console's own stack) holds it. */
    held_elsewhere = btlink_last_connect_fail() == 0x0B && !acl_track_handle(ini->addr) &&
                     !bta_dropped_recent(&s_dropped, ini->addr, now_ms(), BTA_DROPPED_PAGE_MS);
    if (s_user_connect) {
        const char *nm = ini->name[0] ? ini->name : "headset";
        int f = btlink_last_connect_fail();
        if (r == -1) note_event("%s is not an audio headset", nm);
        else if (r == -2) note_event("%s hung up right after connecting", nm);
        else if (f == 0x04) note_event("%s did not answer. Is it off, in its case or too far?", nm);
        else if (f == 0x0B && held_elsewhere) {
            note_event("%s is connected to the PS5 itself", nm);
            note_event("Turn %s off and on, then press Connect", nm);
        } else if (f == 0x0B) note_event("%s is busy. Try again in a few seconds", nm);
        else note_event("Could not connect to %s", nm);
    }
    if (btlink_last_connect_fail() == 0x04) set_why("timeout");
    else if (held_elsewhere) {
        /* Not a moment's wait: paging again only repeats it. No more
         * background pages until it calls in or the user presses Connect. */
        set_why("powercycle");
        s_bg_pages = BTA_AUTO_PAGES > BTA_RE_PAGES ? BTA_AUTO_PAGES : BTA_RE_PAGES;
    }
    else if (btlink_last_connect_fail() == 0x0B) set_why("held");
    else set_why("failed");
    return 0;
}

/* Tries every saved headset, most recently used first (the list order).
 * Stops early when the page sends a command (left in s_pending). */
static int try_all_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm,
                         int first_ms, int rest_ms)
{
    int i, n = s_npaired;
    headset_ini order[PAIRED_MAX];
    memcpy(order, s_paired, sizeof order);
    for (i = 0; i < n && !bta_stop_requested(); i++) {
        headset_ini cand = order[i];
        bta_cmd c;
        cand.ok = cand.have_addr = 1;
        if (held(cand.addr)) {
            if (!s_user_connect) {
                bta_log("rotation: skip \"%s\" (disconnected by hand)", cand.name);
                continue;
            }
            hold_clear(cand.addr);       /* Reconnect was pressed: page it anyway */
        }
        if (want_blocks(cand.addr)) {
            bta_log("rotation: skip \"%s\" (another device was just picked)", cand.name);
            continue;
        }
        if (paired_find(s_paired, s_npaired, cand.addr) < 0) continue;   /* forgotten meanwhile */
        bta_log("rotation: %d/%d \"%s\"", i + 1, n, cand.name);
        if (try_saved(hci, &cand, linkp, psm, i ? rest_ms : first_ms)) {
            *ini = cand;
            keep_identity(ini);
            if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
            publish_saved(ini);
            return 1;
        }
        if (poll_cmd(&c, ini)) { s_pending = c; return 0; }
    }
    return 0;
}

/* Acts on a pick (address, list index) from the page. */
static int try_pick(a2dp_session *asess, hci_t hci, const bta_cmd *c,
                    const a2dp_inq_dev *found, const int *order, int n,
                    headset_ini *ini, btlink **linkp, unsigned *psm)
{
    a2dp_inq_dev pick;
    int i;
    s_user_connect = 1;
    memset(&pick, 0, sizeof pick);
    if (bta_block_has(c->kind == CMD_INDEX && c->index >= 0 && c->index < n ? found[order[c->index]].addr : c->addr)) {
        bta_log("select: that address is on the blocklist - not connecting");
        write_status("error %s -", conn_fail_label(0));
        return 0;
    }
    if (c->kind == CMD_INDEX) {
        if (c->index < 0 || c->index >= n) return 0;
        pick = found[order[c->index]];
        want_device(pick.addr);
        hold_clear(pick.addr);
    } else {
        want_device(c->addr);
        hold_clear(c->addr);
        bta_forgot_clear(c->addr);
        int s = paired_find(s_paired, s_npaired, c->addr);
        if (s >= 0) {                              /* already paired: use the key */
            use_saved(s, ini);
            if (try_saved(hci, ini, linkp, psm, BTA_PAGE_MS)) return 1;   /* one attempt */
            write_status("error %s %s", conn_fail_label(0), ini->name[0] ? ini->name : "-");
            bta_log("select: saved device did not connect — is it on?");
            return 0;
        }
        for (i = 0; i < n; i++)
            if (!memcmp(found[order[i]].addr, c->addr, 6)) pick = found[order[i]];
        if (memcmp(pick.addr, c->addr, 6) || bta_dev_rank(pick.cod, pick.name) < 0) {
            /* #34: not in the last scan as an audio sink (class unknown or a
             * pad): never page / pair it. */
            bta_log("select: refusing a device that is not a known audio sink");
            write_status("error %s -", conn_fail_label(0));
            return 0;
        }
    }
    publish_saved(NULL);                           /* the old one is no longer current */
    ctl_set_state("connecting", pick.name[0] ? pick.name : NULL);
    return try_device(asess, hci, &pick, ini, linkp, psm);
}

/* Chooser: scan, publish devices.json, act on the page's commands. The
 * saved headset (if any) is retried every RETRY_SAVED_S and on Reconnect. */
static int discover_and_select(a2dp_session *asess, hci_t hci, headset_ini *ini,
                               btlink **linkp, unsigned *psm, int scan_now)
{
    a2dp_inq_dev found[A2DP_INQ_MAX];
    int order[A2DP_INQ_MAX];
    int nfound = 0, ncand = 0;
    long t_end = now_ms() + SELECT_WAIT_S * 1000L, t_keep_err = -100000;
    long scan_until = 0;                   /* a Scan press searches for SCAN_WINDOW_S */
    bta_cmd c;

    if (scan_now) {
        seen_clear();
        a2dp_scan_evmask_sent = 0;
        scan_until = now_ms() + SCAN_WINDOW_S * 1000L;
        a2dp_scan_deadline_ms = scan_until;
    } else {
        if (now_ms() - t_keep_err > 10000 && strncmp(bta_shared.detail, "error", 5)) {
            write_status("disconnected");
            ctl_set_state("disconnected", NULL);
        }
        if (s_nseen) {                     /* keep the last list on the page */
            nfound = s_nseen;
            memcpy(found, s_seen, sizeof s_seen);
            ncand = a2dp_rank_sinks(found, nfound, NULL, order, A2DP_INQ_MAX);
        }
    }
    if (!ini->ok) bta_notify("notify.bt_audio.choose", NULL);
    while (now_ms() < t_end) {
        int disc;
        if (bta_stop_requested()) return 0;
        if (transport_dead(hci)) {
            bta_log("select: Bluetooth device went away");
            return 0;
        }
        CTL_LOCK(&bta_shared);
        disc = bta_shared.req_disconnect;
        bta_shared.req_disconnect = 0;
        CTL_UNLOCK(&bta_shared);
        if (disc) {                       /* Disconnect pressed: stop, stay idle */
            bta_log("select: stopped by Disconnect");
            return 0;
        }
        if (now_ms() < scan_until && !cmd_waiting()) {
            a2dp_inq_dev got[A2DP_INQ_MAX];
            int ngot = 0;
            if (now_ms() - t_keep_err > 10000) write_status("scanning");
            memset(got, 0, sizeof got);
            if (!a2dp_inquiry(asess, got, A2DP_INQ_MAX, &ngot)) {
                if (bta_stop_requested()) return 0;
                write_status("error inquiry-failed");
                return 0;
            }
            /* Full or cut short: everything seen goes into devices.json. */
            ncand = seen_publish(got, ngot, found, order, &nfound);
            /* Inquiries are chained for the whole window ("scanning"),
             * then the list stays and the page shows Not connected. */
            if (!bta_scan_slots_left(scan_until, now_ms())) {   /* no room for another inquiry: done */
                scan_until = 0;
                a2dp_scan_deadline_ms = 0;
                bta_log("scan: finished (%d device(s) listed)", ncand);
                if (now_ms() - t_keep_err > 10000) write_status("waiting-selection %d", ncand);
            }
        }
        {
            int go;
            CTL_LOCK(&bta_shared);
            go = bta_shared.req_connect;
            bta_shared.req_connect = 0;
            if (go) bta_shared.paused = 0;
            CTL_UNLOCK(&bta_shared);
            if (go && !cmd_waiting()) {
                /* plain Connect: the current (or most recent) saved device, once */
                headset_ini cand = *ini;
                if (!cand.ok && s_npaired) { cand = s_paired[0]; cand.ok = cand.have_addr = 1; }
                if (cand.ok) {
                    s_user_connect = 1;
                    hold_clear(cand.addr);
                    if (try_saved(hci, &cand, linkp, psm, BTA_PAGE_MS)) {
                        *ini = cand;
                        keep_identity(ini);
            if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
                        publish_saved(ini);
                        s_user_connect = 0;
                        return 1;
                    }
                    s_user_connect = 0;
                    write_status("error %s %s", conn_fail_label(0), cand.name[0] ? cand.name : "-");
                    t_keep_err = now_ms();
                }
            }
        }
        if (poll_cmd(&c, ini)) {
            int ok = 0;
            if (c.kind != CMD_SCAN) { scan_until = 0; a2dp_scan_deadline_ms = 0; }
            t_end = now_ms() + SELECT_WAIT_S * 1000L;
            if (c.kind == CMD_SCAN) {
                seen_clear();
                a2dp_scan_evmask_sent = 0;
                scan_until = now_ms() + SCAN_WINDOW_S * 1000L;
        a2dp_scan_deadline_ms = scan_until;
                continue;
            }
            s_user_connect = 1;
            if (c.kind == CMD_RECONNECT) ok = try_all_saved(hci, ini, linkp, psm, BTA_PAGE_MS, BTA_PAGE_MS);
            else ok = try_pick(asess, hci, &c, found, order, ncand, ini, linkp, psm);
            if (ok) return 1;
            if (c.kind != CMD_ADDR) write_status("waiting-selection %d", ncand);
            else t_keep_err = now_ms();
        }
        if (!cmd_waiting()) {
            idle_pump(hci, 100);
            /* A saved headset calling in while the list is up (power on,
             * or the Xbox calling back after it hung up on our page). */
            if (answer_saved_calls(hci, ini, linkp, psm)) return 1;
        }
    }
    bta_log("select: no choice within %d s", SELECT_WAIT_S);
    write_status("error selection-timeout");
    return 0;
}

/* Soft ~440 Hz triangle (no libm) into interleaved stereo s16; amp=0 → silence. */
static void fill_tone_s16(int16_t *out, int frames, int sample_rate,
                          double *phase, float amp)
{
    int i;
    /* phase in [0,1); step ≈ 440/sample_rate */
    double step = 440.0 / (double)(sample_rate > 0 ? sample_rate : 48000);
    int16_t s;

    if (amp < 0.f) amp = 0.f;
    if (amp > 0.4f) amp = 0.4f;
    for (i = 0; i < frames; i++) {
        float v = 0.f;
        if (amp > 0.f) {
            /* triangle: 0..0.5 → -1..+1, 0.5..1 → +1..-1 */
            double ph = *phase;
            float tri = ph < 0.5 ? (float)(ph * 4.0 - 1.0)
                                 : (float)(3.0 - ph * 4.0);
            v = tri * amp;
        }
        {
            int sample = (int)(v * 32767.f);
            if (sample > 32767) sample = 32767;
            if (sample < -32768) sample = -32768;
            s = (int16_t)sample;
        }
        out[i * 2] = s;
        out[i * 2 + 1] = s;
        *phase += step;
        if (*phase >= 1.0) *phase -= 1.0;
    }
}

/* sin(2*pi*x) for x in [0,1) without libm (odd polynomial, |err| < 1e-6). */
static double sin_turns(double x)
{
    double t, t2;
    x -= (double)(long)x;
    if (x < 0) x += 1.0;
    /* fold to [-0.25, 0.25] turns */
    if (x > 0.75) x -= 1.0;
    else if (x > 0.25) x = 0.5 - x;
    t = x * 6.283185307179586;
    t2 = t * t;
    return t * (1 - t2 / 6 * (1 - t2 / 20 * (1 - t2 / 42 * (1 - t2 / 72 *
           (1 - t2 / 110)))));
}

/* 1 kHz sine at -6 dBFS (0.5 full scale), both channels. */
static void fill_sine_1k(int16_t *out, int frames, int sample_rate, double *phase)
{
    double step = 1000.0 / (double)(sample_rate > 0 ? sample_rate : 48000);
    int i;
    for (i = 0; i < frames; i++) {
        int16_t v = (int16_t)(sin_turns(*phase) * 16383.0);
        out[i * 2] = out[i * 2 + 1] = v;
        *phase += step;
        if (*phase >= 1.0) *phase -= 1.0;
    }
}

static void set_why(const char *key)
{
    CTL_LOCK(&bta_shared);
    snprintf(bta_shared.why, sizeof bta_shared.why, "%s", key ? key : "");
    CTL_UNLOCK(&bta_shared);
}

static void ctl_set_state(const char *st, const char *dev)
{
    CTL_LOCK(&bta_shared);
    snprintf(bta_shared.state, sizeof bta_shared.state, "%s", st);
    if (!strcmp(st, "streaming")) bta_shared.why[0] = 0;
    if (dev) snprintf(bta_shared.device, sizeof bta_shared.device, "%s", dev);
    if (strcmp(st, "streaming")) ctl_clear_link(&bta_shared, !strcmp(st, "paused"));
    CTL_UNLOCK(&bta_shared);
}

/* Base gain percent from GAIN_PATH; default 250 (middle) when absent. */
static int read_gain_pct(void)
{
    FILE *f = fopen(GAIN_PATH, "r");
    char buf[32];
    int pct = -1;
    if (f) {
        if (fgets(buf, sizeof buf, f)) pct = gain_parse_pct(buf);
        fclose(f);
    }
    return pct < 0 ? BTA_GAIN_DEFAULT_PCT : pct;
}

/* Earbud next / previous changes volume: on unless the file says 0. */
static int read_key_vol(void)
{
    FILE *f = fopen(KEYVOL_PATH, "r");
    char buf[8] = "";
    if (f) { if (!fgets(buf, sizeof buf, f)) buf[0] = 0; fclose(f); }
    return buf[0] != '0';
}

static void write_key_vol(int on)
{
    FILE *f = fopen(KEYVOL_PATH ".tmp", "w");
    if (!f) return;
    fputs(on ? "1\n" : "0\n", f);
    fclose(f);
    rename(KEYVOL_PATH ".tmp", KEYVOL_PATH);
}

static void write_gain_pct(int pct)
{
    char buf[16];
    FILE *f = fopen(GAIN_PATH ".tmp", "w");
    if (!f) return;
    gain_format(pct, buf, sizeof buf);
    fputs(buf, f);
    fclose(f);
    rename(GAIN_PATH ".tmp", GAIN_PATH);
}


/* Per-headset settings (hsprefs.h) of the headset in use. */
static bta_prefs s_prefs;
static unsigned char s_prefs_addr[6];
static int s_prefs_have;
/* Page values -> s_prefs. Caller holds the lock. */
static void prefs_from_ctl(void)
{
    s_prefs.codec = bta_shared.codec_pref;
    s_prefs.latency_ms = bta_shared.latency_ms;
    s_prefs.lat_auto = bta_shared.latency_auto != 0;
    s_prefs.night = bta_shared.night;
    s_prefs.eq_on = bta_shared.eq_on;
    memcpy(s_prefs.eq_db, bta_shared.eq_db, sizeof s_prefs.eq_db);
    /* gain is not copied: only a slider move / Clean sound sets it
     * (persist_gain_if_dirty), so no other headset's gain lands here. */
}

/* Page values <- s_prefs. Caller holds the lock. */
static void prefs_to_ctl(void)
{
    bta_shared.codec_pref = s_prefs.codec;
    bta_shared.latency_ms = bta_latency_clamp(s_prefs.latency_ms);
    bta_shared.latency_auto = bta_prefs_lat_auto(&s_prefs);
    bta_shared.night = s_prefs.night;
    bta_shared.eq_on = s_prefs.eq_on;
    memcpy(bta_shared.eq_db, s_prefs.eq_db, sizeof bta_shared.eq_db);
    bta_shared.eq_seq++;
    bta_shared.gain_pct = bta_prefs_gain(&s_prefs);   /* the user's, else 250 */
}

static void persist_gain_if_dirty(void);

static void prefs_forget(const unsigned char addr[6])
{
    char path[160];
    bta_prefs_path(BTA_PREFS_DIR, addr, path, (int)sizeof path);
    if (unlink(path) == 0) bta_log("prefs: settings of the forgotten headset deleted");
    if (s_prefs_have && !memcmp(addr, s_prefs_addr, 6)) s_prefs_have = 0;   /* nothing saved back */
}

static void prefs_save(void)
{
    if (!s_prefs_have) return;
    if (bta_prefs_save(BTA_PREFS_DIR, s_prefs_addr, &s_prefs))
        bta_log("prefs: saved for this headset (codec %s, latency %d ms, EQ %s %d/%d/%d/%d/%d dB)",
                 bta_codec_key(s_prefs.codec), s_prefs.latency_ms, s_prefs.eq_on ? "on" : "off", s_prefs.eq_db[0], s_prefs.eq_db[1], s_prefs.eq_db[2],
                 s_prefs.eq_db[3], s_prefs.eq_db[4]);
    else
        bta_log("prefs: cannot write %s", BTA_PREFS_DIR);
}

/* A headset is connecting: its own settings, or (first time) what the page
 * shows now, which then becomes its settings. */
static void prefs_attach(const unsigned char addr[6])
{
    bta_prefs p;
    bta_prefs_default(&p);
    if (s_prefs_have && !memcmp(addr, s_prefs_addr, 6)) return;
    persist_gain_if_dirty();          /* a pending slider move belongs to the previous one */
    memcpy(s_prefs_addr, addr, 6);
    s_prefs_have = 1;
    if (bta_prefs_load(BTA_PREFS_DIR, addr, &p)) {
        s_prefs = p;
        CTL_LOCK(&bta_shared);
        prefs_to_ctl();
        bta_shared.prefs_dirty = 0;
        CTL_UNLOCK(&bta_shared);
        bta_log("prefs: loaded for this headset (codec %s, latency %d ms, gain %d%%%s)",
                 bta_codec_key(s_prefs.codec), s_prefs.latency_ms, bta_prefs_gain(&s_prefs),
                 s_prefs.gain_user ? " set by you" : " default");
    } else {
        s_prefs = p;
        CTL_LOCK(&bta_shared);
        prefs_from_ctl();
        /* No file yet: 200 ms, even if the page was still on the old 1 s mode.
         * A value already saved above is left alone. */
        bta_prefs_new_headset(&s_prefs);
        bta_shared.latency_ms = s_prefs.latency_ms;
        bta_shared.latency_auto = s_prefs.lat_auto = 1;   /* adaptive for a new headset */
        bta_shared.gain_pct = bta_prefs_gain(&s_prefs);   /* not set for it yet: 250 */
        CTL_UNLOCK(&bta_shared);
        prefs_save();
    }
}

/* Gain and per-headset settings (codec, latency, EQ) changed from the page:
 * write them down. */
static void persist_gain_if_dirty(void)
{
    int pct = -1, prefs = 0, kv = -1;
    CTL_LOCK(&bta_shared);
    if (bta_shared.key_vol_dirty) { kv = bta_shared.key_vol; bta_shared.key_vol_dirty = 0; }
    if (bta_shared.gain_dirty) {
        pct = bta_shared.gain_pct;
        bta_shared.gain_dirty = 0;
        if (s_prefs_have) {   /* the user moved it for this headset */
            s_prefs.gain_pct = pct;
            s_prefs.gain_user = 1;
            prefs = 1;
        }
    }
    if (bta_shared.prefs_dirty) { prefs_from_ctl(); prefs = 1; bta_shared.prefs_dirty = 0; }
    CTL_UNLOCK(&bta_shared);
    if (prefs) prefs_save();
    if (kv >= 0) {
        write_key_vol(kv);
        bta_log("avrcp: earbud next / previous %s", kv ? "change the volume" : "stay track keys");
    }
    if (pct >= 0) {
        write_gain_pct(pct);
        bta_log("volume: base gain %d%% saved", pct);
    }
}

static void note_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static volatile int s_rest_quit;

/* Rest mode watcher: polls the system's rest request every 250 ms. */
static pthread_t s_rest_thr;
static int s_rest_thr_up;
static void *rest_thread(void *arg)
{
    bta_rest r;
    long pm = now_ms(), pw = wall_ms();
    (void)arg;
    bta_rest_init(&r);
    CTL_LOCK(&bta_shared);
    bta_shared.rest_watch = bta_rest_sys_avail();
    CTL_UNLOCK(&bta_shared);
    if (!bta_shared.rest_watch) return NULL;
    while (!s_rest_quit && !bta_stop_requested()) {
        long m = now_ms(), w = wall_ms();
        int woke = bta_resume_gap(pm, m, pw, w, BTA_WAKE_GAP_MS);
        int a = bta_rest_step(&r, bta_rest_sys_going_down(), woke, s_stream_up, m);
        pm = m;
        pw = w;
        if (a == BTA_REST_STOP) {
            bta_log("rest: console going to rest mode — stopping the stream");
            s_rest_stop = 1;
        } else if (a == BTA_REST_RESUME) {
            bta_log("rest: awake again");
            s_rest_wake = 1;
        }
        usleep(250 * 1000);
    }
    return NULL;
}
/* One line in the log and on the page (last few codec switches / drops). */
static void note_event(const char *fmt, ...)
{
    char buf[BTA_EVENT_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    (void)bta_utf8_clean(buf);     /* a long name cut mid-character: no stray bytes */
    bta_log("%s", buf);
    ctl_event(&bta_shared, buf);
}

/* Codec change on the open link: the bta_cswitch in-place steps (asked
 * codec, then plain SBC). 1 = streaming again; 0 = the link is gone or the
 * headset refused both, s_cs then holds the reconnect steps. */
static int codec_switch_in_place(avdtp_session *av, btlink *link, int want, int no_xq)
{
    bta_cs_begin(&s_cs, want, no_xq);
    while (s_cs.step == BTA_CS_INPLACE || s_cs.step == BTA_CS_INPLACE_SBC) {
        int w = s_cs.step == BTA_CS_INPLACE ? s_cs.want : BTA_CODEC_SBC;
        int ok = avdtp_switch_codec(av, w, s_cs.no_xq);
        int up = btlink_is_up(link) && btlink_chan_is_open(link, av->sig_scid);
        if (!ok) bta_log("switch: in-place %s failed (link %s)", bta_codec_key(w), up ? "up" : "gone");
        bta_cs_next(&s_cs, ok, up);
    }
    if (s_cs.step == BTA_CS_DONE) {
        bta_log("switch: now %s, headset stayed connected", av->codec.name ? av->codec.name : "SBC");
        note_event("Sound quality changed");
        s_cs.step = BTA_CS_IDLE;
        return 1;
    }
    return 0;
}


/* Encode + send up to max_sbc frames from pcm[frames]. Returns packets sent. */
/* Packs SBC frames into media packets of up to per_pkt frames. */
typedef struct {
    avdtp_session *av;
    sbc_encoder *enc;
    btlink *link;
    bta_rate rate;
    int fsz, samples_per, per_pkt, mtu;
    bta_tune tune;        /* tuned frames/packet ceiling (tune.max_pp, 0 = MTU fit) */
    int queue_ms;        /* media queue target (latency slider), ms */
    long bl_sum, bl_n;   /* backlog samples since the last status (latency estimate) */
    int rate_hz;
    unsigned char buf[HCI_PKT_MAX];
    int nbytes, nframes;
    long pkts, frames;
} packer;

/* As many whole frames as the media MTU holds (RTP 12 + SBC header 1;
 * the NUM field is 4 bits, so at most 15), from the frame length at the
 * bitpool in use. */
/* Frames/packet without the tuner's ceiling: MTU fit, buffer, latency target. */
static int packer_fit(const packer *p)
{
    int pp = bta_frames_per_packet(p->mtu, p->fsz);       /* always MTU-capped */
    int lat_pp = bta_latency_frames_cap(p->queue_ms, p->rate_hz, p->samples_per);
    if (pp * p->fsz > (int)sizeof p->buf) pp = (int)sizeof p->buf / p->fsz;
    if (lat_pp > 0 && pp > lat_pp) pp = lat_pp;
    return pp < 1 ? 1 : pp;
}

static void packer_size(packer *p)
{
    p->fsz = (int)sbc_encoder_frame_bytes(p->enc);
    if (p->fsz <= 0) p->fsz = 29;
    p->per_pkt = packer_fit(p);
    if (p->tune.max_pp > 0 && p->per_pkt > p->tune.max_pp) p->per_pkt = p->tune.max_pp;
    if (p->link && p->rate_hz > 0)
        btlink_set_media_pace(p->link, (long)p->per_pkt * p->samples_per * 1000L / p->rate_hz);
}

static void packer_flush(packer *p)
{
    int bp;
    if (p->nframes <= 0) return;
    if (avdtp_send_media(p->av, p->buf, p->nbytes, p->samples_per * p->nframes,
                         p->nframes)) {
        p->pkts++;
        p->frames += p->nframes;
    }
    p->nbytes = p->nframes = 0;
    p->bl_sum += btlink_tx_backlog(p->link);
    p->bl_n++;
    /* Between packets: adapt the bitpool to what the radio delivers. */
    bp = bta_rate_update(&p->rate, now_ms(), btlink_tx_backlog(p->link),
                        btlink_media_cap(p->link), btlink_tx_dropped(p->link));
    if (bp != sbc_encoder_bitpool(p->enc)) {
        int old = sbc_encoder_bitpool(p->enc), old_pp = p->per_pkt;
        sbc_encoder_set_bitpool(p->enc, bp);
        packer_size(p);
        bta_log("media: bitpool %d -> %d (queue %d, dropped %ld): %d-byte frames, %d -> %d frames/packet",
                 old, bp, btlink_tx_backlog(p->link), btlink_tx_dropped(p->link),
                 p->fsz, old_pp, p->per_pkt);
    }
}

/* Once a second: measure what this link really delivers (credits returned
 * and packets sent per second, drops) and tune the media queue depth,
 * frames per packet and the bitpool ceiling from it. Same logic for every
 * headset or speaker. */
static void tune_link(packer *p, long now)
{
    static unsigned long l_sent, l_cred;
    static long l_drop, l_t;
    unsigned long sent = 0, cred = 0;
    long drops = btlink_tx_dropped(p->link), dt;
    int limit = 0, pkt_ms, cap, act;
    double need_pps, cred_pps;
    bta_tune_in in;

    btlink_tx_counters(p->link, &sent, &cred, &limit);
    if (!l_t || sent < l_sent) {                  /* new link */
        l_sent = sent; l_cred = cred; l_drop = drops; l_t = now;
        bta_tune_init(&p->tune);
        return;
    }
    dt = now - l_t;
    if (dt < 900) return;
    pkt_ms = p->rate_hz > 0 ? p->per_pkt * p->samples_per * 1000 / p->rate_hz : 25;
    if (pkt_ms < 1) pkt_ms = 1;
    need_pps = 1000.0 / pkt_ms;
    cred_pps = (double)(cred - l_cred) * 1000.0 / (double)dt;

    /* Queue: about queue_ms of audio (low latency ~200 ms, stable ~1 s),
     * whatever the packet size. */
    cap = bta_media_queue_cap(pkt_ms, p->queue_ms);
    if (cap != btlink_media_cap(p->link)) {
        btlink_set_media_cap(p->link, cap);
        bta_log("tune: media queue %d packets (~%d ms at %d ms/packet)", btlink_media_cap(p->link),
                 btlink_media_cap(p->link) * pkt_ms, pkt_ms);
    }

    /* Frames per packet from the credits this link returns (linktune.h). */
    memset(&in, 0, sizeof in);
    in.now = now;
    in.per_pkt = p->per_pkt;
    in.fit_pp = packer_fit(p);
    in.cred_pps = cred_pps;
    in.need_pps = need_pps;
    in.new_drops = drops > l_drop ? (int)(drops - l_drop) : 0;
    in.backlog = btlink_tx_backlog(p->link);
    in.cap = btlink_media_cap(p->link);
    act = bta_tune_step(&p->tune, &in);
    if (act == BTA_TUNE_DIP) {
        int old = sbc_encoder_bitpool(p->enc);
        bta_rate_hold_floor(&p->rate, now, p->tune.freeze_until);
        if (p->rate.cur != old) {
            sbc_encoder_set_bitpool(p->enc, p->rate.cur);
            packer_size(p);
        }
        bta_log("tune: %s for %d s (%ld dropped, backlog %d/%d, %.0f credits/s for %.0f packets/s, bitpool %d -> %d)",
                 bta_tune_name(act), BTA_TUNE_FREEZE_MS / 1000, drops - l_drop, in.backlog, in.cap,
                 cred_pps, need_pps, old, p->rate.cur);
    } else if (act != BTA_TUNE_KEEP) {
        int old_pp = p->per_pkt;
        packer_size(p);
        bta_log("tune: %s, %.0f credits/s for %.0f packets/s, %ld dropped, backlog %d: %d -> %d frames/packet (fit %d)",
                 bta_tune_name(act), cred_pps, need_pps, drops - l_drop, in.backlog, old_pp, p->per_pkt, in.fit_pp);
    }
    /* Bitpool: only step up while the link returns credits with headroom. */
    /* (Paced packets waiting for their due time are not a backlog.) */
    if (cred_pps < need_pps * 1.15 && btlink_tx_backlog(p->link) > BTA_RATE_SLACK)
        bta_rate_not_calm(&p->rate, now);
    l_sent = sent; l_cred = cred; l_drop = drops; l_t = now;
}

/* Encode pcm[frames] and send full packets. Returns 0 on encode error. */
static int packer_feed(packer *p, const int16_t *pcm, int frames)
{
    int off = 0;
    while (off < frames) {
        int chunk = frames - off, got;
        if (chunk > p->samples_per) chunk = p->samples_per;
        got = sbc_encoder_encode(p->enc, pcm + off * 2, chunk, p->buf + p->nbytes,
                                 sizeof p->buf - (size_t)p->nbytes);
        off += chunk;
        if (got < 0) {
            bta_log("media: SBC encode error");
            return 0;
        }
        if (got == 0) continue;
        if (p->nframes && BTA_MEDIA_HDR + p->nbytes + got > p->mtu) {
            /* Never exceed the MTU, whatever the frame count says: the new
             * frame starts the next packet. */
            unsigned char keep[HCI_PKT_MAX];
            memcpy(keep, p->buf + p->nbytes, (size_t)got);
            packer_flush(p);
            memcpy(p->buf, keep, (size_t)got);
        }
        p->nbytes += got;
        p->nframes += got / p->fsz > 0 ? got / p->fsz : 1;
        if (p->nframes >= p->per_pkt ||
            p->nbytes + p->fsz > (int)sizeof p->buf)
            packer_flush(p);
    }
    return 1;
}

enum { RUN_DROPPED = 0, RUN_STOP = 1, RUN_FAIL = 2, RUN_PAUSED = 3, RUN_SWITCH = 4, RUN_AWAY = 5,
       RUN_FORGOT = 6, RUN_SWITCH_IN = 7 };

/* One connection: select/connect → AVDTP → SBC → capture → stream until
 * the stop file or a link drop. */
static int run_session(a2dp_session *asess, hci_t hci, headset_ini *ini)
{
    btlink *link = NULL;
    avdtp_session av;
    sbc_encoder *enc = NULL;
    avcap2_session *cap = NULL;
    sbc_config scfg;
    packer pk;
    unsigned av_psm = 0, mtu;
    int16_t pcm[PCM_CAP_FRAMES * 2];
    int rc = RUN_FAIL, r = 0;
    long t_start, t_stat, samples = 0, reads_ok = 0, reads_empty = 0;
    double tone_phase = 0.0, sine_phase = 0.0;
    float peak_seen = 0.f;
    int tone = 0, tone_file = 0, gain_milli = 1000, out_peak = 0, gain_pct, muted;
    bta_night night;
    bta_batt_alert balert;
    int rest_now = 0;
    int hs_vol = -1, avst = 0, want_codec = BTA_CODEC_AUTO, xq_bad_s = 0, xq_low_s = 0, settle_s = 0;
    static bta_eq eq;
    unsigned eq_seq = 0;
    long xq_drops = 0;
    int lat_changed = 0;
    bta_latency lat;
    int cs_want = -1, cs_no_xq = 0, switched = 0;
    int vol_applied = 0, vol_auto = 0;   /* headset volume sent once on connect */
    unsigned char forget_addr[6];        /* RUN_FORGOT: delete after the clean disconnect */
    unsigned char switch_from[6];        /* RUN_SWITCH_IN: the headset we leave */
    bta_linkq lq;                         /* drops per minute for the link meter */
    bta_lat_backoff bo;                   /* low buffer target: step back on drops */
    bta_lat_auto la;                      /* adaptive latency (Auto): lowest drop-free buffer */
    int la_on = 0;
    long la_drops = 0;
    int la_full_s = 0;                   /* seconds the queue sat full while dropping */
    int fl_s = 0, fl_stage = 0, fl_restarts = 0;   /* flood self-recovery (any latency mode) */
    int hs_dirty = 0, lat_n = 0;
    long lat_sum = 0;

    memset(&av, 0, sizeof av);
    {
        /* Manual only: act on what the user pressed, one attempt, no
         * background paging. Nothing pressed (start-up, after a drop):
         * stay idle, or show the scan list when nothing is saved yet. */
        bta_cmd pend = s_pending;
        int user = s_user_connect;
        memset(&s_pending, 0, sizeof s_pending);
        if (s_ready) {
            link = s_ready;
            av_psm = s_ready_psm;
            s_ready = NULL;
            r = 1;
        } else if (pend.kind == CMD_ADDR || pend.kind == CMD_INDEX) {
            r = try_pick(asess, hci, &pend, NULL, NULL, 0, ini, &link, &av_psm);
        } else if (pend.kind == CMD_RECONNECT || (user && pend.kind == CMD_NONE)) {
            int cs = pend.kind == CMD_RECONNECT && s_cs.step == BTA_CS_RECONNECT;
            if (ini->ok) {
                hold_clear(ini->addr);
                /* Listen first. A page right after we dropped the link is
                 * ignored for minutes (Xbox); the headset connects in when
                 * it is ready. */
                if (cs) {
                    int left = s_cs.delay_ms > 0 ? (int)s_cs.delay_ms : 8000;
                    while (left > 0 && r != 1 && !bta_stop_requested() && !cmd_waiting()) {
                        int slice = left > 5000 ? 5000 : left;
                        r = listen_saved(hci, ini, &link, &av_psm, slice);
                        left -= slice;
                    }
                }
                if (r != 1)
                    r = try_saved(hci, ini, &link, &av_psm, BTA_PAGE_MS);
                while (cs && r != 1 && !bta_stop_requested() && !cmd_waiting() &&
                       bta_cs_next(&s_cs, 0, 0) == BTA_CS_RECONNECT) {
                    int left = s_cs.delay_ms > 0 ? (int)s_cs.delay_ms : 8000;
                    bta_log("switch: listen, then gentle page %d of %d", s_cs.attempt, BTA_CS_TRIES);
                    write_status("disconnected waiting for %s", ini->name[0] ? ini->name : "-");
                    while (left > 0 && !bta_stop_requested() && !cmd_waiting()) {
                        int slice = left > 5000 ? 5000 : left;
                        if (listen_saved(hci, ini, &link, &av_psm, slice)) { r = 1; break; }
                        left -= slice;
                    }
                    if (r == 1) break;
                    hold_clear(ini->addr);
                    r = try_saved(hci, ini, &link, &av_psm, BTA_PAGE_MS);
                }
                if (cs) note_event("%s", r == 1 ? "Headset reconnected" : "Could not reconnect. Press Connect");
                if (r != 1)
                    write_status("error %s %s", conn_fail_label(0), ini->name[0] ? ini->name : "-");
            } else if (s_npaired) {
                headset_ini first = s_paired[0];        /* most recent saved device */
                first.ok = first.have_addr = 1;
                hold_clear(first.addr);
                r = try_saved(hci, &first, &link, &av_psm, BTA_PAGE_MS);
                if (r == 1) {
                    *ini = first;
                    keep_identity(ini);
            if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
                    publish_saved(ini);
                } else {
                    write_status("error %s %s", conn_fail_label(0), first.name[0] ? first.name : "-");
                }
            }
        }
        s_user_connect = 0;
        s_cs.step = BTA_CS_IDLE;
        if (bta_stop_requested()) { rc = RUN_STOP; goto done; }
        if (r != 1) {
            /* Not connected: keep the device list fresh (inquiry only, no
             * paging) and wait for the user's choice. A failed attempt
             * keeps its error label. */
            {
                int sel = discover_and_select(asess, hci, ini, &link, &av_psm, pend.kind == CMD_SCAN);
                if (!sel) {
                    bta_log("select: no A2DP sink found / paired");
                    goto done;
                }
            }
        }
    }
    bta_log("stream: encrypted ACL ready, AVDTP PSM %#x", av_psm);
    set_target(ini->addr);                 /* others calling now: busy */

    prefs_attach(ini->addr);
    CTL_LOCK(&bta_shared);
    want_codec = bta_shared.codec_pref;
    CTL_UNLOCK(&bta_shared);
    {
        int av_ok;
        av.held_codec = s_prefs.held_codec;
        av.held_bp = s_prefs.held_bp;
        av_ok = avdtp_setup(&av, link, av_psm, want_codec, s_prefs.auto_no_xq);
        if (!av_ok && av.unsupported_format) {
            /* Retrying cannot help: the sink cannot take 48 kHz stereo. */
            s_kept_link = 0;
            bta_log("stream: %s takes no 48 kHz stereo SBC; Bluetooth audio has no resampler or "
                     "downmix, so it does not stream to it", ini->name[0] ? ini->name : "the headset");
            write_status("error unsupported-format %s", ini->name[0] ? ini->name : "-");
            bta_notify("notify.bt_audio.unsupported", ini->name[0] ? ini->name : "?");
            goto done;
        }
        if (!av_ok && s_kept_link && !bta_stop_requested()) {
            /* Kept pairing link: AVDTP failed there — close, page, retry once. */
            bta_log("stream: AVDTP on the pairing link failed — closing it and paging");
            btlink_disconnect(link);
            btlink_destroy(link);
            link = NULL;
            memset(&av, 0, sizeof av);
            av.held_codec = s_prefs.held_codec;
            av.held_bp = s_prefs.held_bp;
            {
                long w = now_ms() + 1000;
                while (now_ms() < w) idle_pump(hci, 50);
            }
            s_user_connect = 1;
            s_av_fail_ms = now_ms();
            av_ok = connect_and_probe(hci, ini, &link, &av_psm, BTA_PAGE_MS) == 1 &&
                    avdtp_setup(&av, link, av_psm, want_codec, s_prefs.auto_no_xq);
            s_user_connect = 0;
        }
        s_kept_link = 0;
        if (!av_ok) {
            s_av_fail_ms = now_ms();
            bta_log("stream: AVDTP setup failed");
            write_status("error avdtp");
            goto done;
        }
    }

stream_setup:
    if (want_codec != BTA_CODEC_AUTO && av.codec.codec != want_codec) {
        /* The headset cannot take what was picked: plain SBC, and the page
         * and this headset's settings say so. */
        bta_log("codec: %s does not fit this headset — using %s", bta_codec_key(want_codec),
                 bta_codec_key(av.codec.codec));
        want_codec = av.codec.codec;
        CTL_LOCK(&bta_shared);
        bta_shared.codec_pref = want_codec;
        bta_shared.prefs_dirty = 1;
        CTL_UNLOCK(&bta_shared);
    }
    memset(&scfg, 0, sizeof scfg);
    scfg.sample_rate = av.sink.sample_rate ? av.sink.sample_rate : 48000;
    scfg.channels = av.sink.channels ? av.sink.channels : 2;
    if (scfg.sample_rate != 48000 || scfg.channels != 2) {
        /* avdtp only configures 48 kHz stereo; never stream anything else. */
        bta_log("stream: sink format %d Hz / %d ch is not 48 kHz stereo — not streaming",
                 scfg.sample_rate, scfg.channels);
        write_status("error unsupported-format %s", ini->name[0] ? ini->name : "-");
        goto done;
    }
    scfg.bitpool = av.bitpool;
    scfg.blocks = 16;
    scfg.subbands = 8;
    scfg.allocation = 0;
    scfg.joint_stereo = av.sink.joint_stereo;
    memcpy(scfg.a2dp_ie, av.sbc_cfg, 4);
    scfg.have_a2dp_ie = 1;
    enc = sbc_encoder_open(&scfg);
    if (!enc) {
        bta_log("stream: SBC encoder open failed");
        goto done;
    }

    if (!cap) cap = avcap2_session_open();
    if (!cap) {
        bta_log("stream: Avcap2 open failed");
        goto done;
    }

    memset(&pk, 0, sizeof pk);
    bta_tune_init(&pk.tune);
    pk.av = &av;
    pk.enc = enc;
    pk.link = link;
    pk.samples_per = sbc_encoder_frame_samples(enc);
    if (pk.samples_per <= 0) pk.samples_per = 128;
    mtu = btlink_chan_peer_mtu(link, av.media_scid);
    if (!mtu) mtu = 672;
    pk.mtu = (int)mtu;
    pk.rate_hz = scfg.sample_rate;
    bta_linkq_init(&lq);
    bta_lat_backoff_init(&bo);
    bta_lat_auto_init(&la, s_prefs_have ? s_prefs.lat_learned : 0);
    la_drops = btlink_tx_dropped(link);
    CTL_LOCK(&bta_shared);
    la_on = bta_shared.latency_auto;
    pk.queue_ms = la_on ? la.cur_ms : bta_latency_clamp(bta_shared.latency_ms);
    bta_shared.lat_auto_ms = la_on ? la.cur_ms : 0;
    bta_shared.lat_backoff_ms = 0;
    CTL_UNLOCK(&bta_shared);
    if (la_on)
        bta_log("latency: auto, starting at %d ms (%s)", la.cur_ms,
                 s_prefs_have && s_prefs.lat_learned ? "learned for this headset" : "default");
    packer_size(&pk);
    {
        /* Media queue from the first packet (tune_link() keeps it in step). */
        int pkt_ms = pk.per_pkt * pk.samples_per * 1000 / pk.rate_hz;
        btlink_set_media_cap(link, bta_media_queue_cap(pkt_ms, pk.queue_ms));
        bta_log("stream: latency target %d ms, media queue %d packets (~%d ms)",
                 pk.queue_ms, btlink_media_cap(link), btlink_media_cap(link) * pkt_ms);
    }
    bta_rate_init(&pk.rate, av.bitpool_lo ? av.bitpool_lo : av.bitpool,
                 av.bitpool_hi ? av.bitpool_hi : av.bitpool, sbc_encoder_bitpool(enc), now_ms());
    /* SBC HQ may climb above 53 (to the sink's maximum); SBC-XQ (dual
     * channel) stops at its own ceiling. */
    bta_rate_set_ceiling(&pk.rate, av.bitpool_hi ? av.bitpool_hi : av.bitpool, av.codec.ceil);
    bta_log("stream: media MTU %u, SBC frame %d bytes, %d frames/packet, bitpool %d "
             "(adapts %d-%d)", mtu, pk.fsz, pk.per_pkt, sbc_encoder_bitpool(enc),
             pk.rate.lo, pk.rate.hi);

    tone_file = 0;

    /* AVRCP: most headsets open the control channel themselves right after
     * the stream starts; if not within ~1.5 s, open it ourselves. */
    {
        long w = now_ms() + 1500;
        while (now_ms() < w && !(btlink_avrcp_state(link) & 1))
            if (btlink_pump(link, 20) < 0) break;
        if (!(btlink_avrcp_state(link) & 1)) {
            bta_log("avrcp: headset did not open AVRCP — opening it");
            if (!btlink_avrcp_connect(link))
                bta_log("avrcp: control channel open failed (software gain only)");
        }
    }

    bta_eq_init(&eq);
    bta_night_init(&night, scfg.sample_rate);
    bta_batt_alert_reset(&balert);
    CTL_LOCK(&bta_shared);
    bta_night_set(&night, bta_shared.night);
    eq_seq = bta_shared.eq_seq;
    bta_eq_set(&eq, bta_shared.eq_on, bta_shared.eq_db, scfg.sample_rate);
    gain_pct = bta_shared.gain_pct;
    muted = bta_shared.muted;
    tone = bta_shared.tone || tone_file;
    bta_shared.sample_rate = scfg.sample_rate;
    bta_shared.bitpool = av.bitpool;
    snprintf(bta_shared.codec, sizeof bta_shared.codec, "%s", av.codec.name ? av.codec.name : "SBC");
    bta_shared.codec_avail = av.codec.avail;
    CTL_UNLOCK(&bta_shared);
    bta_log("stream: base gain %d%%%s%s", gain_pct, muted ? ", muted" : "",
             tone ? ", TEST TONE 1 kHz -6 dB" : "");

    write_status("connected %s", ini->name[0] ? ini->name : "-");
    ctl_set_state("streaming", ini->name);
    if (!switched) bta_notify("notify.bt_audio.connected", ini->name[0] ? ini->name : "?");

    gain_limiter_reset();
    bta_log("stream: streaming until stop file or link drop");
    bta_log("stream: playing on %s, %s %d kHz", ini->name[0] ? ini->name : "headset",
             av.codec.name ? av.codec.name : "SBC", pk.rate_hz / 1000);
    note_event("Playing on %s", ini->name[0] ? ini->name : "the headset");

    samples = 0;
    xq_bad_s = xq_low_s = 0;
    xq_drops = btlink_tx_dropped(link);
    t_start = t_stat = now_ms();
    memcpy(s_stream_addr, ini->addr, 6);
    s_switch_req = 0;
    s_stream_up = 1;
    s_bg_pages = 0;               /* a new drop gets a fresh, bounded set of pages */
    s_rest_resume = s_rest_wake = s_rest_stop = 0;
    for (;;) {
        int nframes, req_vol = -1, req_disc = 0, changed = 0, req_codec = -1;
        float peak = 0.f;
        long now, ahead_ms;

        if (bta_stop_requested()) { rc = RUN_STOP; break; }
        if (btlink_pump(link, 1) < 0 || !btlink_is_up(link)) {
            /* 0x13/0x15 remote user / power off: buds went in the case or
             * were switched off, a disconnect, not a reason to page. 0x08
             * supervision timeout is the radio link lost (out of range,
             * interference): the normal rejoin runs, like any other drop. */
            int dr = btlink_last_disc_reason();
            if (bta_drop_is_away(dr)) {
                note_event("Headset turned off");
                set_why("away");
                rc = RUN_AWAY;
            } else if (dr == 0x08) {
                bta_log("stream: link lost (supervision timeout), rejoining");
                note_event("Connection lost");
                set_why("dropped");
                rc = RUN_DROPPED;
            } else {
                note_event("Connection lost");
                set_why("dropped");
                rc = RUN_DROPPED;
            }
            break;
        }
        if (av.remote_closed) {
            note_event("Headset stopped the audio");
            set_why("closed");
            rc = RUN_DROPPED;
            break;
        }
        if (!btlink_chan_is_open(link, av.media_scid)) {
            note_event("Headset stopped the audio");
            set_why("closed");
            rc = RUN_DROPPED;
            break;
        }
        if (btlink_media_rebind_due(link, av.media_scid))
            (void)avdtp_rebind(&av);
        if (btlink_ms_since_credit(link) > 4000) {
            bta_log("stream: no packet acknowledged for 4 s, link lost");
            note_event("Connection lost");
            set_why("quiet");
            rc = RUN_DROPPED;
            break;
        }

        /* Web requests + headset volume (cheap; under the lock). */
        {
            int v;
            btlink_avrcp_key_flush(link);         /* earbud / volume keys reach the headset */
            v = btlink_avrcp_volume(link, &changed);
            avst = btlink_avrcp_state(link);
            CTL_LOCK(&bta_shared);
            if (bta_shared.req_reset || bta_shared.req_adapter) {
                int ad = bta_shared.req_adapter;
                bta_shared.req_reset = 0;
                /* leave req_adapter set so the outer loop reopens the controller */
                CTL_UNLOCK(&bta_shared);
                note_event(ad ? "Switching Bluetooth adapter" : "Connection reset");
                btlink_disconnect(link);   /* our handle only */
                set_why("off");
                rc = RUN_AWAY;
                break;
            }
            if (!vol_applied && (avst & 1) && (avst & 6)) {
                /* Volume control is up: the volume this headset was left at
                 * by the user, else 50 %. A page move meanwhile wins. */
                vol_applied = 1;
                if (bta_shared.req_hs_volume < 0) {
                    bta_shared.req_hs_volume = bta_prefs_hs_volume(&s_prefs);
                    vol_auto = 1;
                }
            }
            req_vol = bta_shared.req_hs_volume;
            bta_shared.req_hs_volume = -1;
            req_disc = bta_shared.req_disconnect;
            bta_shared.req_disconnect = 0;
            /* Bit 0: channel open, or the headset has registered / reported
             * volume (avrcp_reported). Same test as the status chip, so a
             * live percentage cannot sit next to "not connected". */
            if (avst & 1) bta_shared.hs_volume = v;
            else bta_shared.hs_volume = -1;
            if (req_vol >= 0) bta_shared.hs_volume = req_vol;
            /* The headset applies its own volume (it took SetAbsoluteVolume or
             * answered our registration): software gain stays at the base,
             * else the level would be lowered twice. Otherwise the headset
             * volume scales the software gain. */
            hs_vol = (avst & 8) ? -1 : (avst & 2) || req_vol >= 0 ? bta_shared.hs_volume : -1;
            gain_pct = bta_shared.gain_pct;
            muted = bta_shared.muted;
            tone = bta_shared.tone || tone_file;
            {
                /* Buffer target in effect: the slider, stepped back while a
                 * low target makes the link drop (bta_lat_backoff). */
                int want_q;
                if (bta_shared.latency_auto != la_on) {
                    la_on = bta_shared.latency_auto;
                    bta_lat_auto_init(&la, s_prefs_have ? s_prefs.lat_learned : 0);
                    la_drops = btlink_tx_dropped(link);
                }
                want_q = la_on ? la.cur_ms : bta_lat_effective(&bo, bta_shared.latency_ms);
                bta_shared.lat_auto_ms = la_on ? la.cur_ms : 0;
                if (want_q != pk.queue_ms) {
                    pk.queue_ms = want_q;
                    lat_changed = 1;
                }
            }
            if (bta_shared.codec_pref != want_codec) req_codec = bta_shared.codec_pref;
            if (bta_shared.eq_seq != eq_seq) {
                int on = bta_shared.eq_on, db[BTA_EQ_NB];
                memcpy(db, bta_shared.eq_db, sizeof db);
                eq_seq = bta_shared.eq_seq;
                bta_eq_set(&eq, on, db, scfg.sample_rate);
            }
            if (bta_shared.night != night.on) {
                bta_night_set(&night, bta_shared.night);
                ctl_event_locked(&bta_shared, night.on ? "Night mode on" : "Night mode off");
            }
            bta_shared.night_db10 = bta_night_gain_db10(&night);
            if (s_rest_stop) {
                s_rest_stop = 0;
                rest_now = 1;
            }
            bta_shared.avrcp = avst;
            bta_shared.hs_moves = btlink_avrcp_headset_moves(link);
            btlink_avrcp_seek_volume(link, bta_shared.key_vol);
            CTL_UNLOCK(&bta_shared);
            if (changed) {
                bta_log("stream: headset volume %d/127 -> gain", v);
                /* Moved on the headset itself: next time it starts there too
                 * (saved with the next status tick, not on every step). */
                if (s_prefs_have && req_vol < 0 && s_prefs.hs_vol != v) {
                    s_prefs.hs_vol = v;
                    hs_dirty = 1;
                }
            }
            if (req_vol >= 0) {
                btlink_avrcp_set_volume(link, req_vol);
                if (vol_auto) {
                    bta_log("stream: headset volume %d/127 (%s)", req_vol,
                             s_prefs.hs_vol >= 0 ? "set by you before" : "default 50%");
                    vol_auto = 0;
                } else if (s_prefs_have && s_prefs.hs_vol != req_vol) {
                    s_prefs.hs_vol = req_vol;      /* moved on the page: kept for it */
                    prefs_save();
                }
            }
            gain_milli = ctl_effective_gain_milli(gain_pct, muted, hs_vol);
            if (lat_changed) {
                /* New latency target: packet size and queue follow now. */
                int pkt_ms;
                lat_changed = 0;
                packer_size(&pk);
                pkt_ms = pk.per_pkt * pk.samples_per * 1000 / pk.rate_hz;
                btlink_set_media_cap(link, bta_media_queue_cap(pkt_ms, pk.queue_ms));
                bta_log("stream: latency target %d ms — %d frames/packet, media queue %d packets (~%d ms)",
                         pk.queue_ms, pk.per_pkt, btlink_media_cap(link), btlink_media_cap(link) * pkt_ms);
            }
        }
        if (req_codec >= 0) {
            bta_log("stream: codec %s picked on the page", bta_codec_key(req_codec));
            cs_want = req_codec;
            cs_no_xq = s_prefs.auto_no_xq;
        }
        if (cs_want >= 0) {
            /* New codec = new AVDTP configuration. Done on the open link
             * (no disconnect: some headsets, the Xbox one included, do not
             * answer pages for minutes after we drop them). */
            int ok;
            persist_gain_if_dirty();
            ok = codec_switch_in_place(&av, link, cs_want, cs_no_xq);
            want_codec = cs_want;
            cs_want = -1;
            if (ok) {
                sbc_encoder_close(enc);
                enc = NULL;
                switched = 1;
                goto stream_setup;
            }
            note_event("Lost the headset while changing quality, reconnecting");
            memset(&s_pending, 0, sizeof s_pending);
            s_pending.kind = CMD_RECONNECT;
            rc = RUN_SWITCH;
            break;
        }
        if (s_switch_req) {
            int bi = paired_find(s_paired, s_npaired, s_switch_addr);
            long age = acl_track_request_age(s_switch_addr, now_ms());
            if (bi >= 0 && age >= 0 && age < ACL_REQ_PENDING_MS) {
                memcpy(switch_from, ini->addr, 6);
                note_event("Switching to %s, %s disconnected",
                           s_paired[bi].name[0] ? s_paired[bi].name : "the other headset",
                           ini->name[0] ? ini->name : "the headset");
                rc = RUN_SWITCH_IN;
                break;
            }
            s_switch_req = 0;                  /* gone meanwhile */
        }
        if (rest_now) {
            /* Rest mode on the way: stop the headset cleanly now (same
             * teardown as Disconnect), main brings it back after the wake. */
            note_event("Rest mode, headset paused until the console wakes");
            set_why("rest");
            s_rest_resume = 1;
            rc = RUN_PAUSED;
            break;
        }
        if (req_disc) {
            note_event("Disconnected");
            set_why("off");
            rc = RUN_PAUSED;
            break;
        }

        /* Real-time pacing: never run more than ~40 ms ahead of the audio
         * clock (1024 frames at 48 kHz = 21.3 ms). */
        now = now_ms();
        ahead_ms = samples * 1000L / scfg.sample_rate - (now - t_start);
        if (ahead_ms > 40) {
            (void)btlink_pump(link, (int)(ahead_ms - 40 > 10 ? 10 : ahead_ms - 40));
            continue;
        }
        if (ahead_ms < -300) {           /* fell behind (stall): resync */
            t_start = now - samples * 1000L / scfg.sample_rate;
        }

        nframes = avcap2_session_read_s16(cap, pcm, PCM_CAP_FRAMES, &peak);
        if (nframes > 0) {
            reads_ok++;
            if (peak > peak_seen) peak_seen = peak;
        } else {
            /* No capture data: keep the clock running with silence, only
             * once we are behind the audio clock. */
            if (nframes == 0) reads_empty++;
            if (ahead_ms > 0) { usleep(1000); continue; }
            nframes = PCM_CAP_FRAMES / 4;      /* silence keeps the sink fed */
            fill_tone_s16(pcm, nframes, scfg.sample_rate, &tone_phase, 0.f);
        }
        if (tone) {
            /* Tone is fixed -6 dB; only mute applies. */
            fill_sine_1k(pcm, nframes, scfg.sample_rate, &sine_phase);
            if (muted) memset(pcm, 0, (size_t)nframes * 4);
            out_peak = muted ? 0 : 500;
        } else {
            int op;
            bta_night_process(&night, pcm, nframes);      /* before EQ / gain / limiter */
            op = gain_apply_soft_eq(pcm, nframes * 2, gain_milli, &eq);
            if (op > out_peak) out_peak = op;
        }
        if (!packer_feed(&pk, pcm, nframes)) break;
        samples += nframes;

        if (now - t_stat >= 1000) {
            {
                int pkt_ms = pk.per_pkt * pk.samples_per * 1000 / pk.rate_hz;
                int q10 = pk.bl_n > 0 ? (int)(pk.bl_sum * 10 / pk.bl_n) : 0;
                /* The sink's delay report survives a re-setup of the same
                 * headset (SET_CONFIGURATION clears it and many sinks only
                 * report once): a OnePlus Buds Pro 3 showed 308 ms, then
                 * the 150 ms default. Only another headset forgets it. */
                static unsigned char sink_addr[6];
                static int sink_last_x10;
                int sx = av.delay_on ? av.sink_delay_x10 : 0;
                if (memcmp(sink_addr, ini->addr, 6)) {
                    memcpy(sink_addr, ini->addr, 6);
                    sink_last_x10 = 0;
                }
                if (sx > 0) sink_last_x10 = sx;
                else sx = sink_last_x10;
                bta_latency_estimate(&lat, pkt_ms, q10, (int)btlink_acl_gap_avg(link), sx);
                pk.bl_sum = pk.bl_n = 0;
            }
            /* every second in the original; here the first seconds and then
             * once a minute, so the daemon's log keeps its other lines */
            if (now - t_start < 6000 || (now - t_start) / 1000 % 60 == 0)
                bta_log("stream: pkts=%ld sbc=%ld reads ok=%ld empty=%ld peak=%.4f "
                         "out=%.3f gain=%.2f hs=%d backlog=%d bitpool=%d frames/pkt=%d (mtu %d, frame %d B) dropped=%ld",
                         pk.pkts, pk.frames,
                         reads_ok, reads_empty, (double)peak_seen, out_peak / 1000.0,
                         gain_milli / 1000.0, hs_vol, btlink_tx_backlog(link),
                         sbc_encoder_bitpool(enc), pk.per_pkt, pk.mtu, pk.fsz, btlink_tx_dropped(link));
            CTL_LOCK(&bta_shared);
            bta_shared.pkts = pk.pkts;
            bta_shared.frames = pk.frames;
            bta_shared.empty_reads = reads_empty;
            bta_shared.peak_milli = (int)(peak_seen * 1000.f);
            bta_shared.out_peak_milli = out_peak;
            bta_shared.backlog = btlink_tx_backlog(link);
            bta_shared.bitpool = sbc_encoder_bitpool(enc);
            bta_shared.per_packet = pk.per_pkt;
            bta_shared.dropped = btlink_tx_dropped(link);
            bta_shared.bitpool_lo = pk.rate.lo;
            bta_shared.bitpool_hi = pk.rate.hi;
            bta_shared.uptime_s = (now - t_start) / 1000;
            bta_shared.lat_total = lat.total_ms;
            bta_shared.lat_capture = lat.capture_ms;
            bta_shared.lat_packet = lat.packet_ms;
            bta_shared.lat_queue = lat.queue_ms;
            bta_shared.lat_radio = lat.radio_ms;
            bta_shared.lat_sink = lat.sink_ms;
            bta_shared.lat_sink_reported = lat.sink_reported;
            {
                /* Headset extras for the page: battery, link meter. */
                int rssi, lqv, dpm = bta_linkq_drops_per_min(&lq, btlink_tx_dropped(link), now);
                btlink_link_quality(link, &rssi, &lqv);
                bta_shared.battery = btlink_avrcp_battery(link);
                bta_shared.batt_pct = btlink_hfp_battery(link);
                bta_shared.batt_src = btlink_hfp_battery_src(link);
                {
                    /* Volume fallback: while the Toolbox page is open (it asks
                     * for the status) and the headset has sent no volume report
                     * for 3 s, ask it again, at most every 3 s. Page closed:
                     * no extra traffic (DualSense-friendly). */
                    static const btlink *vq_link;
                    static unsigned long vq_polls, vq_reports;
                    static long vq_page_t, vq_rep_t, vq_last;
                    unsigned long cmds, rsps, rep;
                    int refused;
                    if (vq_link != link) {
                        vq_link = link; vq_polls = bta_shared.status_polls; vq_reports = 0;
                        vq_page_t = 0; vq_rep_t = now; vq_last = now;
                    }
                    if (bta_shared.status_polls != vq_polls) { vq_polls = bta_shared.status_polls; vq_page_t = now; }
                    btlink_avrcp_stats(link, &cmds, &rsps, &rep, &refused);
                    if (rep != vq_reports) { vq_reports = rep; vq_rep_t = now; }
                    if (vq_page_t && now - vq_page_t < BTA_VOLQ_PAGE_MS && now - vq_rep_t >= BTA_VOLQ_MS &&
                        now - vq_last >= BTA_VOLQ_MS && btlink_avrcp_requery(link))
                        vq_last = now;
                    diag_set("avrcp", "rx commands %lu, responses %lu, volume reports %lu%s", cmds, rsps, rep,
                             refused ? ", headset refused volume registration" : "");
                }
                {
                    /* Nothing from HFP or AVRCP a few seconds into the stream:
                     * the page says the headset does not show it. */
                    static const btlink *batt_link;
                    static long batt_since;
                    if (batt_link != link) { batt_link = link; batt_since = now; }
                    bta_shared.batt_none = bta_shared.batt_pct < 0 && bta_shared.battery < 0 &&
                                      now - batt_since > BTA_BATT_WAIT_MS;
                }
                {
                    int b = bta_shared.battery,
                        warn = bta_batt_alert_step(&balert, bta_shared.batt_pct >= 0 ? bta_shared.batt_pct : avrcp_battery_level(b),
                                                  b == AVRCP_BATT_EXTERNAL || b == AVRCP_BATT_FULL);
                    if (warn) {
                        char evl[BTA_EVENT_LEN];
                        bta_shared.batt_alert = warn;
                        bta_shared.batt_alert_seq++;
                        snprintf(evl, sizeof evl, "Headset battery at %d%%", warn);
                        ctl_event_locked(&bta_shared, evl);
                    }
                }
                bta_shared.link_rssi = rssi;
                bta_shared.link_lq = lqv;
                bta_shared.drops_min = dpm;
                bta_shared.link_score = bta_linkq_score(rssi, lqv, dpm,
                                                  btlink_tx_backlog(link) > BTA_RATE_SLACK ? btlink_tx_backlog(link) - BTA_RATE_SLACK : 0,
                                                  btlink_media_cap(link));
                if (la_on) {
                    /* Auto: one step per status second, from the packets
                     * dropped since the last one. */
                    long dr = btlink_tx_dropped(link);
                    int ch, was = la.cur_ms, was_bad = la.link_bad, reverted = 0;
                    /* Full queue and still dropping for 5 s: every packet
                     * waits the whole buffer and the stall never clears. Start
                     * the queue fresh (half full) so it recovers quickly. */
                    if (dr > la_drops && btlink_tx_backlog(link) >= btlink_media_cap(link) - 1) {
                        if (++la_full_s >= 5) {
                            int gone = btlink_media_trim(link, btlink_media_cap(link) / 2);
                            bta_log("latency: queue full and dropping for 5 s - %d old packets dropped to recover", gone);
                            la_full_s = 0;
                        }
                    } else {
                        la_full_s = 0;
                    }
                    (void)bta_lat_auto_tick(&la, dr >= la_drops ? (int)(dr - la_drops) : 0, &ch);
                    la_drops = dr;
                    bta_shared.lat_auto_ms = la.cur_ms;
                    if (la.link_bad && !was_bad) {
                        unsigned long lsent, lcred;
                        int llim;
                        btlink_tx_counters(link, &lsent, &lcred, &llim);
                        bta_log("latency: auto: %d drops/min with RSSI %d, LQ %d: the link cannot carry "
                                 "the stream (credits %lu of %lu sent, limit %d), buffer kept at %d ms",
                                 dpm, rssi, lqv, lcred, lsent, llim, la.cur_ms);
                        ctl_event_locked(&bta_shared, "Dropouts come from the link, not the buffer");
                    }
                    if (la.recover) {
                        /* A step down flooded: back up at once and start the
                         * queue fresh so it is clean in seconds, not minutes. */
                        int gone = btlink_media_trim(link, btlink_media_cap(link) / 2);
                        char evl[BTA_EVENT_LEN];
                        la.recover = 0;
                        la_full_s = 0;
                        reverted = 1;
                        bta_log("latency: auto: drops right after stepping down to %d ms - back to %d ms, "
                                 "not below it again this stream (%d queued packets dropped to recover)",
                                 was, la.cur_ms, gone);
                        snprintf(evl, sizeof evl, "Audio dropped at %d ms, back to %d ms (Auto)", was, la.cur_ms);
                        ctl_event_locked(&bta_shared, evl);
                    }
                    if (ch) {
                        bta_log("latency: auto %d -> %d ms (%s)", was, la.cur_ms,
                                 ch > 0 ? "drops" : la.link_bad ? "link problem, a bigger buffer does not help"
                                                    : "clean link, trying lower");
                        if (ch > 0 && !reverted) {
                            char evl[BTA_EVENT_LEN];
                            snprintf(evl, sizeof evl, "Audio dropped, latency raised to %d ms (Auto)", la.cur_ms);
                            ctl_event_locked(&bta_shared, evl);
                        }
                        {
                            /* Next time it starts here; not a level a bad
                             * link pushed it to (link problem or above 250). */
                            int keep = la.link_bad || la.cur_ms > BTA_LAT_AUTO_TRUST_MS ? 0 : la.cur_ms;
                            if (s_prefs_have && s_prefs.lat_learned != keep) {
                                s_prefs.lat_learned = keep;
                                hs_dirty = 1;
                            }
                        }
                    }
                }
                {
                    /* Self-recovery from a flood the buffer cannot fix (the
                     * Coral CM835 on 9317a4b: clean for a minute, then 350 to
                     * 650 drops/min at RSSI -28 whatever the buffer, Auto off
                     * at 253 ms too). The sender, not the radio range:
                     * 1) after 10 s: fresh queue and packet tuner;
                     * 2) 20 s later still flooding: the stream is set up
                     *    again on the open link (as for a codec change),
                     *    at most twice per connection. */
                    int flood = dpm >= 180 && (rssi == 0 || rssi > -70);
                    if (!flood) {
                        fl_s = 0;
                        fl_stage = 0;
                    } else if (++fl_s == 10 && fl_stage == 0) {
                        int gone = btlink_media_trim(link, btlink_media_cap(link) / 2);
                        bta_tune_init(&pk.tune);
                        packer_size(&pk);
                        fl_stage = 1;
                        bta_log("stream: %d drops/min for 10 s at RSSI %d - fresh queue (%d dropped) and packet tuner, "
                                 "%d frames/packet, bitpool %d", dpm, rssi, gone, pk.per_pkt, sbc_encoder_bitpool(enc));
                        ctl_event_locked(&bta_shared, "Audio keeps dropping, resetting the audio queue");
                    } else if (fl_s >= 30 && fl_stage == 1) {
                        fl_stage = 2;
                        if (fl_restarts < 2 && cs_want < 0) {
                            fl_restarts++;
                            cs_want = av.codec.codec;     /* set up again in place on the next pass */
                            cs_no_xq = s_prefs.auto_no_xq;
                            bta_log("stream: still %d drops/min 20 s later - setting the stream up again (%d of 2)",
                                     dpm, fl_restarts);
                            ctl_event_locked(&bta_shared, "Audio keeps dropping, restarting the stream");
                        } else {
                            bta_log("stream: still %d drops/min - no more restarts this connection", dpm);
                        }
                    }
                }
                if (la_on) {
                    /* Auto owns the buffer: the slider step-back is off. */
                    bta_lat_backoff_init(&bo);
                    bta_shared.lat_backoff_ms = 0;
                } else {
                    int was = bo.extra_ms;
                    (void)bta_lat_backoff_tick(&bo, bta_shared.latency_ms, dpm);
                    if (bo.extra_ms != was) {
                        char evl[BTA_EVENT_LEN];
                        bta_shared.lat_backoff_ms = bo.extra_ms;
                        if (bo.extra_ms > was)
                            snprintf(evl, sizeof evl, "Weak signal, latency raised by %d ms for now", bo.extra_ms);
                        else if (bo.extra_ms)
                            snprintf(evl, sizeof evl, "Signal better, latency %d ms above your setting", bo.extra_ms);
                        else
                            snprintf(evl, sizeof evl, "Signal good, latency back to your setting");
                        ctl_event_locked(&bta_shared, evl);
                    }
                }
                if (pk.queue_ms != BTA_QUEUE_LOW_MS) {   /* only the delay AT the 200 ms default */
                    lat_sum = 0;
                    lat_n = 0;
                } else if (now - t_start > 8000) {
                    /* the delay at the default 200 ms buffer, to show what a
                     * lower target saves */
                    lat_sum += lat.total_ms;
                    if (++lat_n >= 5) {
                        bta_shared.lat_normal_ms = (int)(lat_sum / lat_n);
                        lat_sum = 0;
                        lat_n = 0;
                    }
                }
            }
            CTL_UNLOCK(&bta_shared);
            if (hs_dirty) {
                hs_dirty = 0;
                prefs_save();
            }
            tune_link(&pk, now);
            if (bta_rate_settled(&pk.rate, now)) {
                int bp = sbc_encoder_bitpool(enc);
                if (bp > 0 && (bp != s_prefs.held_bp || av.codec.codec != s_prefs.held_codec)) {
                    if (++settle_s >= 15) {
                        s_prefs.held_codec = av.codec.codec;
                        s_prefs.held_bp = bp;
                        prefs_save();
                        bta_log("prefs: this link holds %s at bitpool %d",
                                 bta_codec_key(av.codec.codec), bp);
                    }
                }
            } else {
                settle_s = 0;
            }
            if (want_codec == BTA_CODEC_AUTO && av.codec.codec == BTA_CODEC_SBC_XQ) {
                /* Auto picked SBC-XQ but the link cannot carry it: still
                 * dropping at the bottom of the range for 10 s. Remember that
                 * for this headset and reconnect with plain SBC. */
                long d = btlink_tx_dropped(link);
                xq_bad_s = (d > xq_drops && pk.rate.cur <= pk.rate.lo + 2) ? xq_bad_s + 1 : 0;
                xq_drops = d;
                /* Holding but far below its 38: dual channel at under 30 per
                 * channel sounds worse than joint stereo SBC at 51-53. */
                xq_low_s = pk.rate.cur < BTA_XQ_LOW_BP ? xq_low_s + 1 : 0;
                if (xq_low_s >= 30) {
                    bta_log("stream: SBC-XQ stuck at bitpool %d (under %d)", pk.rate.cur, BTA_XQ_LOW_BP);
                    CTL_LOCK(&bta_shared);
                    bta_shared.xq_low = 1;
                    CTL_UNLOCK(&bta_shared);
                    xq_bad_s = 10;
                }
                if (xq_bad_s >= 10) {
                    note_event("Best quality was unstable, using standard quality for this headset");
                    s_prefs.auto_no_xq = 1;
                    prefs_save();
                    cs_want = BTA_CODEC_AUTO;      /* switched in place on the next pass */
                    cs_no_xq = 1;
                    xq_bad_s = 0;
                }
            }
            peak_seen = 0.f;
            out_peak = 0;
            t_stat = now;
            persist_gain_if_dirty();
            {
                bta_cmd c;
                if (poll_cmd(&c, ini)) {
                    int same = c.kind == CMD_ADDR && !memcmp(c.addr, ini->addr, 6);
                    if (c.kind == CMD_FORGET_CUR) {
                        note_event("Disconnecting %s to forget it", ini->name[0] ? ini->name : "the headset");
                        memcpy(forget_addr, c.addr, 6);
                        rc = RUN_FORGOT;
                        break;
                    } else if (c.kind == CMD_SCAN && c.user) {
                        /* Scan / Add headset while streaming: no inquiry next to
                         * a live stream (the radio is shared with the DualSense,
                         * it could drop the pad). The page says the same. */
                        note_event("Disconnect %s first to add a new headset",
                                   ini->name[0] ? ini->name : "the headset");
                    } else if (c.kind == CMD_SCAN) {
                        /* A page load asks for a refresh scan. Don't drop a live headset for it. */
                        bta_log("scan: refresh scan while the headset is up, not dropping it");
                    } else if (!same && c.kind != CMD_NONE) {
                        bta_log("stream: switching on request from the page — closing the current headset first");
                        if (c.kind == CMD_ADDR) want_device(c.addr);
                        s_pending = c;
                        rc = RUN_SWITCH;
                        break;
                    }
                }
            }
        }
    }
    bta_log("stream: ended — pkts=%ld sbc=%ld reads ok=%ld empty=%ld",
             pk.pkts, pk.frames, reads_ok, reads_empty);
    if (rc == RUN_DROPPED || rc == RUN_AWAY) {
        write_status("disconnected");
        ctl_set_state("disconnected", ini->name);
    }

done:
    if (cap) avcap2_session_close(cap);
    if (enc) sbc_encoder_close(enc);
    if (av.link) avdtp_teardown(&av);
    if (link) {
        btlink_disconnect(link);
        if ((rc == RUN_SWITCH || rc == RUN_SWITCH_IN || rc == RUN_PAUSED) && ini->ok)
            bta_dropped_note(&s_dropped, ini->addr, now_ms());   /* its callback: accepted + closed cleanly */
        if (rc == RUN_SWITCH || rc == RUN_SWITCH_IN) {
            /* Only one headset at a time: wait for the old link to be gone. */
            bta_log("switch: old headset %s", btlink_last_close_confirmed()
                     ? "disconnected (confirmed)" : "close not confirmed — waiting 1 s");
            if (!btlink_last_close_confirmed()) usleep(1000 * 1000);
        }
        btlink_destroy(link);
    }
    s_stream_up = 0;
    set_target(NULL);
    if (rc == RUN_DROPPED || rc == RUN_AWAY || rc == RUN_PAUSED || rc == RUN_SWITCH_IN) {
        /* Turned off / out of range / case, or Disconnect pressed: AVDTP,
         * AVRCP, L2CAP and our ACL handle went with the link above. Clear what outlives it, so the
         * next connection starts clean; the key and settings stay saved. */
        if (ini->ok) acl_track_request_clear(ini->addr);   /* a call from before the drop */
        s_av_fail_ms = 0;
        s_kept_link = 0;
        if (s_cs.step != BTA_CS_IDLE) {
            bta_log("stream: codec switch state cleared by the drop");
            s_cs.step = BTA_CS_IDLE;
        }
        bta_log("stream: link state cleared (headset stays saved)");
    }
    if (rc == RUN_FORGOT) {
        /* AVDTP closed, L2CAP closed, our ACL disconnected (0x13) and its
         * Disconnection Complete waited for above: now delete it. */
        bta_log("saved: forgot a device (the current one) — after %s disconnect",
                 btlink_last_close_confirmed() == 1 ? "a confirmed" : "an unconfirmed");
        forget_device(forget_addr, ini, 1);
        note_event("Forgot the headset");
        memset(&s_pending, 0, sizeof s_pending);
        s_pending.kind = CMD_SCAN;         /* show the chooser, as before */
        write_status("scanning");
        ctl_set_state("scanning", NULL);
        CTL_LOCK(&bta_shared);
        bta_shared.device[0] = 0;
        CTL_UNLOCK(&bta_shared);
    }
    if (rc == RUN_SWITCH_IN) {
        /* A is fully down (same teardown as Disconnect) and held so it does
         * not call back over B. Now take B's waiting call. */
        int bi = paired_find(s_paired, s_npaired, s_switch_addr);
        hold_add(switch_from, 0);
        s_switch_req = 0;
        rc = RUN_SWITCH;
        if (bi >= 0) {
            headset_ini b = s_paired[bi];
            btlink *bl = NULL;
            unsigned bpsm = 0;
            b.ok = b.have_addr = 1;
            set_target(b.addr);
            if (listen_saved(hci, &b, &bl, &bpsm, 3000)) {
                *ini = b;
                keep_identity(ini);
                if (!headset_ini_save(ini)) bta_log("saved: cannot write headset.ini");
                remember_device(ini);
                publish_saved(ini);
                s_ready = bl;
                s_ready_psm = bpsm;
                bta_log("switch: %s is up", ini->name[0] ? ini->name : "the new headset");
            } else {
                bta_log("switch: its call is gone — paging it");
                memset(&s_pending, 0, sizeof s_pending);
                s_pending.kind = CMD_ADDR;
                memcpy(s_pending.addr, b.addr, 6);
            }
            set_target(NULL);
        }
        if (!s_ready) {
            write_status("disconnected %s", ini->name[0] ? ini->name : "-");
            publish_saved(NULL);
            ctl_set_state("connecting", NULL);
        }
    } else if (rc == RUN_SWITCH) {
        write_status("disconnected %s", ini->name[0] ? ini->name : "-");
        publish_saved(NULL);
        ctl_set_state("connecting", NULL);
    }
    if (rc != RUN_STOP && bta_stop_requested()) rc = RUN_STOP;
    return rc;
}

/* Bluetooth cannot start: the state stays readable in the Toolbox for a
 * while, then the run ends and the service tries again (an adapter plugged
 * in later is found then). */
static void bt_failed_wait(const char *status)
{
    long until = now_ms() + 30000;
    write_status("%s", status);
    bta_log("engine: %s - trying again in 30 s", status);
    while (!bta_stop_requested() && now_ms() < until) usleep(500 * 1000);
}


/* 1 = s_ready is up. 2 = the page asked for something. 0 = stop. */
static int gentle_rejoin_(hci_t hci, headset_ini *ini);
static int gentle_rejoin_loop(hci_t hci, headset_ini *ini);
static int gentle_rejoin(hci_t hci, headset_ini *ini)
{
    int r;
    memcpy(s_rejoin_addr, ini->addr, 6);
    s_rejoining = 1;
    r = gentle_rejoin_(hci, ini);
    s_rejoining = 0;
    return r;
}
static int gentle_rejoin_(hci_t hci, headset_ini *ini)
{
    int r;
    /* Hold page scan once for the whole wait (no Read Scan Enable per
     * listen slice); a page lifts it. HCI events are read all the time, so
     * a saved headset calling in is always ours, never the console's. */
    btlink_page_scan_hold(hci, 1);
    r = gentle_rejoin_loop(hci, ini);
    if (!transport_dead(hci)) btlink_page_scan_hold(hci, 0);
    return r;
}
static int gentle_rejoin_loop(hci_t hci, headset_ini *ini)
{
    bta_log("rejoin: waiting for the headset to connect in (%d of %d pages used)", s_bg_pages, BTA_RE_PAGES);
    note_event("Waiting for the headset to come back");
    write_status("disconnected waiting for %s", ini->name[0] ? ini->name : "-");
    ctl_set_state("disconnected", ini->name);
    (void)woke_up();
    for (;;) {
        int listen, left, sit, j;
        if (bta_stop_requested()) return 0;
        if (transport_dead(hci)) return 0;    /* main reopens Bluetooth */
        if (woke_up()) {
            note_event("Console woke up, looking for the headset");
            s_bg_pages = 0;
        }
        {
            int go = 0, reset = 0;
            CTL_LOCK(&bta_shared);
            reset = bta_shared.req_reset;
            if (bta_shared.req_adapter) { CTL_UNLOCK(&bta_shared); return 0; }  /* reopen at the top */
            CTL_UNLOCK(&bta_shared);
            if (reset) return 0;          /* idle path clears our page / ACL */
            {
                int off;
                CTL_LOCK(&bta_shared);
                off = bta_shared.paused || bta_shared.req_disconnect;
                bta_shared.req_disconnect = 0;
                if (off) bta_shared.paused = 1;
                CTL_UNLOCK(&bta_shared);
                if (off) {                /* Disconnect while it was coming back */
                    bta_log("rejoin: stopped by Disconnect");
                    note_event("Disconnected");
                    set_why("off");
                    if (ini->ok) hold_add(ini->addr, 1);
                    return 0;
                }
            }
            CTL_LOCK(&bta_shared);
            go = bta_shared.req_connect;
            bta_shared.req_connect = 0;
            if (go) bta_shared.paused = 0;
            CTL_UNLOCK(&bta_shared);
            if (go && !s_pending.kind) {
                (void)poll_cmd(&s_pending, ini);
                if (!s_pending.kind) s_nhold = 0;
            }
            if (!go && poll_cmd(&s_pending, ini)) go = 1;
            if (go) {
                s_user_connect = 1;
                if (s_pending.kind != CMD_SCAN) s_bg_pages = 0;
                return 2;
            }
        }
        sit = !bta_re_paging(s_bg_pages);
        listen = sit ? 8000 : bta_re_listen_ms(s_bg_pages);
        for (left = listen; left > 0; ) {
            int slice = left > 5000 ? 5000 : left;
            /* Any saved headset, not only the one that dropped: one taken
             * out of its case meanwhile connects and plays right away,
             * without the page (build 20 log: it was turned down busy or
             * left unanswered until the page sent a command). */
            if (listen_any_saved(hci, ini, &s_ready, &s_ready_psm, slice)) {
                note_event("Headset reconnected");
                return 1;
            }
            (void)woke_up();                  /* our own wait is not a wake */
            if (bta_stop_requested() || cmd_waiting()) break;
            left -= slice;
            if (sit) break;
        }
        if (bta_stop_requested()) return 0;
        if (cmd_waiting()) continue;          /* a pick: checked at the top */
        if (sit) continue;
        s_bg_pages++;
        bta_log("rejoin: gentle page %d of %d", s_bg_pages, BTA_RE_PAGES);
        if (!bta_re_paging(s_bg_pages))
            bta_log("rejoin: last page, after it only listening (radio left to the console)");
        s_user_connect = 0;
        s_bg_page = 1;
        btlink_page_scan_hold(hci, 0);
        j = try_saved(hci, ini, &s_ready, &s_ready_psm, BTA_PAGE_MS);
        s_bg_page = 0;
        (void)woke_up();                      /* the page blocked up to 5 s */
        if (!j && !bta_stop_requested() && !transport_dead(hci)) {
            btlink_page_scan_hold(hci, 1);
        }
        if (j) {
            note_event("Headset reconnected");
            return 1;
        }
    }
}

/* Listen window: a saved headset that was turned off or put in its case calls
 * the console when it comes out. The normal idle keeps 4 reads armed, so the
 * console's own stack often answers first. While the Toolbox page is open
 * we arm all event reads for a short while (listening only, no page, no scan,
 * no adapter open or close), once per idle period, never while held, paused,
 * killed by the file, or a command waits. Then back to the 4 standing reads. */
static void lw_end(const char *why)
{
    if (s_lw_until > 0) {
        bta_log("listen window: closed (%s)", why);
        s_lw_last_end = now_ms();
    }
    s_lw_until = 0;
    hci_usb_hint(s_stream_up, s_have_target, s_rejoining);
}

static void lw_tick(const headset_ini *ini)
{
    long now = now_ms();
    long seen;
    int open, blocked, paused;
    CTL_LOCK(&bta_shared);
    seen = bta_shared.page_seen_ms;
    paused = bta_shared.paused;
    CTL_UNLOCK(&bta_shared);
    open = seen && now - seen < BTA_LW_SEEN_MS;
    blocked = !ini->ok || !ini->have_addr || paused || held(ini->addr) || cmd_waiting() ||
              access(AUTO_OFF_FILE, F_OK) == 0;
    if (s_lw_until > 0) {
        if (!open) lw_end("page closed");
        else if (blocked) lw_end("blocked");
        else if (now >= s_lw_until) { lw_end("time is up"); s_lw_used = 1; }
        return;
    }
    if (!open) { s_lw_used = 0; return; }        /* a reopened page may start a new one */
    if (s_lw_used || blocked) return;
    if (s_lw_last_end && now - s_lw_last_end < BTA_LW_REARM_MS) return;
    s_lw_until = now + BTA_LW_MS;
    bta_log("listen window: all reads armed for %d s, no paging (page is open)", BTA_LW_MS / 1000);
    hci_usb_hint(s_stream_up, s_have_target, 1);
}

/* Fill Settings with one chip-labeled button per real BT adapter. */
static void refresh_adapter_picks(void)
{
    struct hci_usb_adapter list[BTA_BT_NODES_MAX];
    int n, i, outn = 0;

    n = hci_usb_list_adapters(list, BTA_BT_NODES_MAX);
    CTL_LOCK(&bta_shared);
    outn = 0;
    for (i = 0; i < n && outn < BTA_BT_NODES_MAX; i++) {
        const char *p = list[i].path;
        if (!strncmp(p, "/dev/", 5)) p += 5;
        snprintf(bta_shared.bt_nodes[outn], sizeof bta_shared.bt_nodes[0], "%s", p);
        snprintf(bta_shared.bt_adapters[outn].node, sizeof bta_shared.bt_adapters[0].node, "%s", p);
        snprintf(bta_shared.bt_adapters[outn].label, sizeof bta_shared.bt_adapters[0].label, "%s", list[i].label);
        bta_shared.bt_adapters[outn].vid = list[i].vid;
        bta_shared.bt_adapters[outn].pid = list[i].pid;
        bta_shared.bt_adapters[outn].internal = list[i].internal;
        outn++;
    }
    bta_shared.bt_nodes_n = outn;
    bta_shared.bt_adapters_n = outn;
    CTL_UNLOCK(&bta_shared);
}

static void note_adapter(void)
{
    int i, vid = -1, pid = -1;
    refresh_adapter_picks();
    CTL_LOCK(&bta_shared);
    bta_shared.bt_external = hci_usb_is_external();
    snprintf(bta_shared.bt_node, sizeof bta_shared.bt_node, "%s", hci_usb_node());
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
    if (hci_usb_chip(&vid, &pid)) {
        bta_shared.chip_vid = vid;
        bta_shared.chip_pid = pid;
    } else {
        bta_shared.chip_vid = -1;
        bta_shared.chip_pid = -1;
    }
    CTL_UNLOCK(&bta_shared);
    bta_log("adapter: using %s (%s), pref=%s, %d Bluetooth adapter(s) listed", hci_usb_node(),
             hci_usb_is_external() ? "USB adapter, the console chip is untouched" : "the console's own chip",
             bta_shared.bt_pref, bta_shared.bt_adapters_n);
    for (i = 0; i < bta_shared.bt_adapters_n; i++)
        bta_log("adapter: pick %s = %s (%04x:%04x)%s",
                 bta_shared.bt_adapters[i].node, bta_shared.bt_adapters[i].label,
                 bta_shared.bt_adapters[i].vid & 0xffff, bta_shared.bt_adapters[i].pid & 0xffff,
                 bta_shared.bt_adapters[i].internal ? " [console]" : "");
}

/* Rest mode resets the Bluetooth USB device: close everything and open it
 * again (quick tries first, then every 5 s) until it is back or Stop. */
static int reopen_bt(hci_t *hci, a2dp_session **asess, a2dp_open_opts *opts, headset_ini *ini)
{
    int attempt = 0;
    char why[160];
    note_event("Bluetooth adapter reset, starting it again");
    write_status("reconnecting");
    ctl_set_state("reconnecting", NULL);
    if (*asess) a2dp_close(*asess);
    *asess = NULL;
    if (hci->ops && hci->ops->close) hci->ops->close(hci->ctx);
    memset(hci, 0, sizeof *hci);
    /* Status must not keep showing the previous chip (often the console)
     * while we hunt for the USB stick after Settings → Console → USB. */
    CTL_LOCK(&bta_shared);
    bta_shared.chip_vid = -1;
    bta_shared.chip_pid = -1;
    bta_shared.bt_node[0] = 0;
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
    CTL_UNLOCK(&bta_shared);
    while (!bta_stop_requested()) {
        int left, ad = 0;
        CTL_LOCK(&bta_shared);
        ad = bta_shared.req_adapter;
        if (ad) {
            /* A later Settings pick (USB → Auto, etc.): drop the old reopen
             * request's leftover and start again with the new preference. */
            bta_shared.req_adapter = 0;
            bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
        }
        CTL_UNLOCK(&bta_shared);
        if (ad) {
            bta_log("reopen: adapter preference changed to %s, trying that", bta_shared.bt_pref);
            attempt = 0;
        }
        left = bta_reopen_delay_ms(attempt++);
        while (left > 0 && !bta_stop_requested()) {
            CTL_LOCK(&bta_shared);
            ad = bta_shared.req_adapter;
            CTL_UNLOCK(&bta_shared);
            if (ad) break;               /* pick up the new choice without waiting out the delay */
            usleep(250 * 1000);
            left -= 250;
        }
        if (bta_stop_requested()) break;
        if (ad) continue;
        if (!hci_usb_open(hci)) {
            char want[32], node[32];
            int sel;
            if (attempt == 1 || attempt % 12 == 0) {
                bta_log("reopen: controller not back yet (try %d, pref=%s)",
                         attempt, bta_shared.bt_pref);
                refresh_adapter_picks();
            }
            /* Explicit ugen that is not a Bluetooth adapter (e.g. a hub): say so. */
            sel = bta_adapter_selection(node, (int)sizeof node);
            if (sel == BTA_SEL_NODE && attempt == 1) {
                const char *p = node;
                if (!strncmp(p, "/dev/", 5)) p += 5;
                snprintf(want, sizeof want, "%s", p);
                note_event("That USB node is not a Bluetooth adapter");
                bta_log("reopen: %s did not open as a Bluetooth controller", want);
            }
            continue;
        }
        note_adapter();
        if (!bt_adapter_bringup(*hci, hci_usb_is_external(), why, (int)sizeof why)) {
            bta_log("reopen: adapter setup failed: %s", why[0] ? why : "unknown");
            if (hci->ops && hci->ops->close) hci->ops->close(hci->ctx);
            memset(hci, 0, sizeof *hci);
            continue;
        }
        if (ini->have_addr) memcpy(opts->prefer_addr, ini->addr, 6);
        *asess = a2dp_open(*hci, opts);
        if (*asess) {
            if (!hci_usb_is_external())
                bta_host_bdaddr_learn_console(*hci);
            bta_log("bt: back after %d tries", attempt);
        note_event("Bluetooth is back");
            (void)diag_save();
            return 1;
        }
        bta_log("reopen: controller setup failed (try %d)", attempt);
        if (hci->ops && hci->ops->close) hci->ops->close(hci->ctx);
        memset(hci, 0, sizeof *hci);
    }
    return 0;
}

/* ---- commands from the Toolbox (any thread) --------------------------- */

/* One line for the stream loop (poll_cmd), as the original's web page left
 * it: scanu, reconnect, forget XX:.., or the address to pair or use. */
static int post_cmd(const char *line, int leaves_pause)
{
    FILE *f = fopen(SELECT_TXT ".tmp", "w");
    if (!f) return 0;
    fprintf(f, "%s\n", line);
    fclose(f);
    if (rename(SELECT_TXT ".tmp", SELECT_TXT) != 0) return 0;
    CTL_LOCK(&bta_shared);
    bta_shared.cmd_seq++;                  /* the stream loop sees a new command */
    if (leaves_pause) {
        bta_shared.paused = 0;
        bta_shared.req_disconnect = 0;
    }
    CTL_UNLOCK(&bta_shared);
    bta_log("select: command \"%s\" from the Toolbox", line);
    return 1;
}

/* "XX:XX:XX:XX:XX:XX" and nothing else. */
static int address_ok(const char *a)
{
    int k;
    if (!a) return 0;
    for (k = 0; k < 17; k++) {
        char ch = a[k];
        int hex = (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f');
        if ((k % 3 == 2) ? ch != ':' : !hex) return 0;
    }
    return a[17] == 0;
}

int bta_engine_scan(void) { return post_cmd("scanu", 1); }

int bta_engine_reconnect(void) { return post_cmd("reconnect", 1); }

int bta_engine_connect(const char *address)
{
    return address_ok(address) && post_cmd(address, 1);
}

int bta_engine_forget(const char *address)
{
    char line[32];
    if (!address_ok(address)) return 0;
    snprintf(line, sizeof line, "forget %s", address);
    return post_cmd(line, 0);
}

int bta_engine_disconnect(void)
{
    CTL_LOCK(&bta_shared);
    bta_shared.req_disconnect = 1;
    bta_shared.paused = 1;
    CTL_UNLOCK(&bta_shared);
    return 1;
}

/* The Toolbox's volume, through the two ways the original's page had
 * (volume.h): the headset's absolute volume when it takes one, else the
 * software gain. Both are kept for the headset that plays now. 0 = nothing
 * is playing, or which of the two it is is not known yet. */
int bta_engine_set_volume(int percent)
{
    int done = 0;
    CTL_LOCK(&bta_shared);
    if (!strcmp(bta_shared.state, "streaming")) {
        switch (bta_volume_mode(bta_shared.avrcp, bta_shared.frames)) {
        case BTA_VOLUME_ABSOLUTE:
            bta_shared.req_hs_volume = bta_shared.hs_volume = bta_volume_from_percent(percent);
            done = 1;
            break;
        case BTA_VOLUME_SOFTWARE:
            bta_shared.gain_pct = bta_gain_from_percent(percent);
            bta_shared.gain_dirty = 1;     /* saved for this headset (persist_gain_if_dirty) */
            done = 1;
            break;
        default:
            break;
        }
    }
    CTL_UNLOCK(&bta_shared);
    if (done) bta_log("volume: %d%% from the Toolbox", percent);
    return done;
}

static const char *adapter_word(int choice)
{
    return choice == 1 ? "internal" : choice == 2 ? "usb" : "auto";
}

int bta_engine_set_adapter(int choice)
{
    char now[20];
    bta_adapter_pref_word(now, (int)sizeof now);
    if (!strcmp(now, adapter_word(choice))) return 1;
    if (!bta_adapter_pref_set(adapter_word(choice))) return 0;
    CTL_LOCK(&bta_shared);
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
    bta_shared.req_adapter = 1;            /* the stream loop reopens Bluetooth */
    CTL_UNLOCK(&bta_shared);
    return 1;
}

/* ---- the run ---------------------------------------------------------- */

void bta_engine_prepare(int adapter_choice)
{
    if (mkdir(STATE_DIR, 0755) != 0 && errno != EEXIST)
        bta_log("engine: cannot create %s (errno %d)", STATE_DIR, errno);
    if (!bta_adapter_pref_set(adapter_word(adapter_choice)))
        bta_log("engine: cannot write %s", BTA_ADAPTER_PATH);
    unlink(DEVICES_JSON);      /* a list from an older run is stale */
    unlink(SELECT_TXT);        /* and so is a command nobody read */
    ctl_init(&bta_shared);
    snprintf(bta_shared.devices_path, sizeof bta_shared.devices_path, "%s", DEVICES_JSON);
    snprintf(bta_shared.select_path, sizeof bta_shared.select_path, "%s", SELECT_TXT);
    snprintf(bta_shared.saved_path, sizeof bta_shared.saved_path, "%s", SAVED_JSON);
    bta_shared.gain_pct = read_gain_pct();
    bta_shared.key_vol = read_key_vol();
    bta_shared.latency_ms = BTA_LAT_DEFAULT_MS;
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
}

void bta_engine_run(void)
{
    hci_t hci;
    a2dp_session *asess = NULL;
    a2dp_open_opts opts;
    headset_ini ini;
    char why[160] = "";
    const char *failed = NULL;   /* Bluetooth could not start: why */

    bta_rtl_ensure_firmware();   /* the folder a Realtek stick's files go in */
    diag_init(DIAG_PATH);
    bta_log("engine: starting; controller is attached to as it runs (no reset)");
    {
        char ct[32] = "";
        FILE *cf = fopen(CHIP_PATH, "r");
        if (cf) {
            if (!fgets(ct, (int)sizeof ct, cf)) ct[0] = 0;
            fclose(cf);
            btchip_set_override(btchip_parse_override(ct));
            bta_log("chip: %s says \"%.20s\" -> %s", CHIP_PATH, ct,
                     btchip_get_override() >= 0 ? btchip_profile_name(btchip_get_override()) : "ignored (use mediatek or marvell)");
        }
    }
    bta_log("volume: base gain %d%% (%s)", bta_shared.gain_pct, GAIN_PATH);
    a2dp_inquiry_abort = cmd_waiting;
    a2dp_inquiry_progress = inquiry_progress;
    btlink_abort_connect = btlink_forget_abort;
    btlink_press_is_for = press_is_for;
    btlink_saved_peer = saved_peer;
    hci_usb_conn_req_hook = conn_req_hook;
    btlink_on_acl_up = on_acl_up;

    /* Firmware, audio libraries and every USB device (read-only), then the
     * rest mode watch: the kernel_dynlib_* helpers are not safe to run from
     * several threads at once, so the look-ups run here one after the other
     * and the thread starts after them. */
    sysinfo_collect();
    (void)avcap2_probe();
    (void)hci_usb_survey();
    refresh_adapter_picks();
    (void)bta_rest_sys_avail();
    s_rest_thr_up = pthread_create(&s_rest_thr, NULL, rest_thread, NULL) == 0;
    (void)diag_save();

    if (!headset_ini_load(&ini) && !ini.have_addr)
        bta_log("select: no headset.ini — will discover a new device");
    s_npaired = paired_load(PAIRED_INI, s_paired, PAIRED_MAX);
    if (ini.ok && paired_find(s_paired, s_npaired, ini.addr) < 0) {
        s_paired[s_npaired < PAIRED_MAX ? s_npaired++ : PAIRED_MAX - 1] = ini;
        paired_save(PAIRED_INI, s_paired, s_npaired);
    }
    if (!ini.ok && s_npaired) use_saved(0, &ini);
    bta_log("saved: %d paired device(s)%s", s_npaired, ini.ok ? ", reconnecting the current one first" : "");
    publish_saved(&ini);

    memset(&hci, 0, sizeof hci);
    if (!hci_usb_open(&hci)) {
        bta_log("engine: no Bluetooth controller could be opened");
        (void)diag_save();
        bta_notify("notify.bt_audio.no_adapter", NULL);
        failed = "error hci-open-failed";
        goto out;
    }
    note_adapter();
    if (!bt_adapter_bringup(hci, hci_usb_is_external(), why, (int)sizeof why)) {
        bta_log("engine: Bluetooth adapter setup failed: %s", why[0] ? why : "unknown");
        diag_set("bt adapter", "%s", why[0] ? why : "setup failed");
        (void)diag_save();
        bta_notify("notify.bt_audio.adapter_failed", NULL);
        failed = "error adapter-setup-failed";
        goto close_hci;
    }
    {
        int vid, pid;
        if (hci_usb_chip(&vid, &pid)) {
            CTL_LOCK(&bta_shared);
            bta_shared.chip_vid = vid;
            bta_shared.chip_pid = pid;
            CTL_UNLOCK(&bta_shared);
        }
        (void)diag_save();
    }

    memset(&opts, 0, sizeof opts);
    opts.inquiry_seconds = 3;
    if (ini.have_addr) memcpy(opts.prefer_addr, ini.addr, 6);
    asess = a2dp_open(hci, &opts);
    if (!asess) {
        bta_log("engine: controller setup failed");
        diag_set("bt setup", "FAILED (a2dp_open)");
        (void)diag_save();
        bta_notify("notify.bt_audio.adapter_failed", NULL);
        failed = "error controller-setup-failed";
        goto close_hci;
    }
    if (!hci_usb_is_external())
        bta_host_bdaddr_learn_console(hci);
    hci_scan_check(hci);   /* page scan left off by a copy that died mid-pause */

    /* Stream until stopped; reconnect after a drop or failure. The web
     * page can pause (Disconnect) and resume (Connect). */
    for (;;) {
        int r, paused, want_ad = 0;
        CTL_LOCK(&bta_shared);
        want_ad = bta_shared.req_adapter;
        if (want_ad) bta_shared.req_adapter = 0;
        CTL_UNLOCK(&bta_shared);
        if (want_ad || transport_dead(hci)) {
            CTL_LOCK(&bta_shared);
            paused = bta_shared.paused;
            CTL_UNLOCK(&bta_shared);
            if (want_ad) note_event("Switching Bluetooth adapter");
            if (!reopen_bt(&hci, &asess, &opts, &ini)) break;
            (void)headset_ini_load(&ini);
            s_rest_resume = s_rest_wake = 0;   /* the reconnect below covers it */
            if (ini.ok && !paused && !held(ini.addr)) {
                /* Rest mode or a Settings adapter change: the headset we were
                 * using, right away. (Adapter switch used to skip this, so the
                 * page left the headset disconnected after reopen.) */
                memset(&s_pending, 0, sizeof s_pending);
                s_pending.kind = CMD_RECONNECT;
                if (want_ad) s_user_connect = 1;
            }
        }
        r = run_session(asess, hci, &ini);
        persist_gain_if_dirty();
        if (r == RUN_STOP) break;
        if (r == RUN_SWITCH || r == RUN_FORGOT) continue;   /* s_pending: the next step */
        {
            /* Adapter change mid-stream returns RUN_AWAY with req_adapter set:
             * reopen + reconnect at the top, do not sit in idle first. */
            int ad = 0;
            CTL_LOCK(&bta_shared);
            ad = bta_shared.req_adapter;
            CTL_UNLOCK(&bta_shared);
            if (ad) continue;
        }
        CTL_LOCK(&bta_shared);
        paused = bta_shared.paused;
        bta_shared.req_connect = 0;
        CTL_UNLOCK(&bta_shared);
        /* A Disconnect on the page stays idle. A drop does not page hard:
         * listen, a few short pages, then sit until the headset connects in. */
        if ((r == RUN_PAUSED || paused) && ini.ok && !s_rest_resume) hold_add(ini.addr, 1);
        if (r == RUN_DROPPED) {
            s_want_until = 0;
            bta_notify("notify.bt_audio.lost", NULL);
        }
        /* Case / power-off (RUN_AWAY): stay disconnected and listen.
         * Don't page a headset that just went away. */
        if (r == RUN_DROPPED && !paused && ini.ok && !held(ini.addr)) {
            int j = gentle_rejoin(hci, &ini);
            if (j == 1) continue;
            if (bta_stop_requested()) break;
            if (j == 2) {
                (void)headset_ini_load(&ini);
                continue;
            }
        }
        publish_saved(NULL);
        if (r == RUN_PAUSED || paused || r == RUN_DROPPED || r == RUN_AWAY || !bta_shared.detail[0] ||
            strncmp(bta_shared.detail, "error", 5)) {
            write_status("disconnected");
            ctl_set_state("disconnected", NULL);
        } else {
            ctl_set_state("error", NULL);     /* keep the error label (e.g. page-timeout) */
        }
        CTL_LOCK(&bta_shared);
        bta_shared.device[0] = 0;
        CTL_UNLOCK(&bta_shared);
        bta_log("engine: idle — waiting for Connect");
        if (s_npaired || ini.ok) btlink_page_scan_hold(hci, 1);   /* once for the idle period */
        {
            /* Auto-connect: headsets that page us on power-on are accepted
             * (listen below). For ones that only wait to be paged: one short
             * page of the most recent saved headset every 12 s, for 10 min,
             * never after a manual Disconnect or a case close (it pages us
             * itself when it comes out), never while a page command waits. */
            long idle_t0 = now_ms(), next_auto = now_ms() + bta_auto_gap_ms(s_bg_pages), window = 600000;
            int auto_ok = r != RUN_AWAY;
            if (s_bg_pages && !bta_auto_page_ok(s_bg_pages))
                bta_log("auto: background pages used up (%d), only listening until Connect or a wake", s_bg_pages);
            (void)woke_up();
            s_lw_used = 0;
            for (;;) {
                int go;
                if (bta_stop_requested()) break;
                if (transport_dead(hci)) break;          /* reopened at the top */
                {
                    int ad = 0;
                    CTL_LOCK(&bta_shared);
                    ad = bta_shared.req_adapter;
                    CTL_UNLOCK(&bta_shared);
                    if (ad) break;                       /* reopen at the top */
                }
                if (s_rest_resume && (s_rest_wake || woke_up())) {
                    /* We stopped it for rest mode: the same headset, now. */
                    s_rest_resume = s_rest_wake = 0;
                    note_event("Console woke up, reconnecting the headset");
                    if (ini.ok) {
                        memset(&s_pending, 0, sizeof s_pending);
                        s_pending.kind = CMD_RECONNECT;
                        s_user_connect = 1;
                        break;
                    }
                }
                if (woke_up()) {
                    /* Rest mode ended: a fresh window of background pages,
                     * even after a case close (the headset may be on now). */
                    note_event("Console woke up, looking for the headset");
                    idle_t0 = now_ms();
                    window = BTA_RESUME_PAGE_WINDOW_MS;
                    next_auto = now_ms() + 1500;
                    auto_ok = 1;
                    s_bg_pages = 0;
                }
                lw_tick(&ini);
                CTL_LOCK(&bta_shared);
                go = bta_shared.req_connect;
                bta_shared.req_connect = 0;
                bta_shared.req_disconnect = 0;     /* nothing up to disconnect: never carried into the next stream */
                if (go) bta_shared.paused = 0;
                CTL_UNLOCK(&bta_shared);
                if (go && !s_pending.kind) {
                    (void)poll_cmd(&s_pending, &ini);   /* a pick from the page wins */
                    if (!s_pending.kind) s_nhold = 0;   /* plain Connect: the current one again */
                }
                if (!go && poll_cmd(&s_pending, &ini)) go = 1;
                if (go) {
                    CTL_LOCK(&bta_shared);
                    bta_shared.paused = 0;
                    CTL_UNLOCK(&bta_shared);
                    s_user_connect = 1;
                    if (s_pending.kind != CMD_SCAN) s_bg_pages = 0;
                    break;
                }
                {
                    int reset = 0;
                    CTL_LOCK(&bta_shared);
                    reset = bta_shared.req_reset;
                    if (reset) bta_shared.req_reset = 0;
                    CTL_UNLOCK(&bta_shared);
                    if (reset && ini.ok) {
                        unsigned h = acl_track_handle(ini.addr);
                        btlink *rl = btlink_create(hci, 1021, 7);
                        if (hci.ops && hci.ops->cmd)
                            hci.ops->cmd(hci.ctx, 0x0402, NULL, 0); /* our inquiry */
                        if (rl) {
                            if (hci.ops && hci.ops->cmd)
                                hci.ops->cmd(hci.ctx, 0x0408, ini.addr, 6); /* our page */
                            if (h) btlink_drop_handle(rl, h, 800); /* this headset only */
                            btlink_destroy(rl);
                        }
                        note_event("Connection reset");
                        bta_log("link: reset our page and our headset ACL only");
                    }
                }
                persist_gain_if_dirty();
                if (s_npaired || ini.ok) {
                    btlink *back = NULL;
                    unsigned bpsm = 0;
                    if (answer_saved_calls(hci, &ini, &back, &bpsm) ||
                        listen_any_saved(hci, &ini, &back, &bpsm, 400)) {
                        s_ready = back;
                        s_ready_psm = bpsm;
                        break;
                    }
                    (void)woke_up();

                } else {
                    idle_pump(hci, 100);
                }
                CTL_LOCK(&bta_shared);
                paused = bta_shared.paused;
                CTL_UNLOCK(&bta_shared);
                if (auto_ok && !paused && ini.ok && !held(ini.addr) && !cmd_waiting() &&
                    bta_auto_page_ok(s_bg_pages) &&
                    now_ms() >= next_auto && now_ms() - idle_t0 < window) {
                    btlink *back = NULL;
                    unsigned bpsm = 0;
                    int got;
                    bta_log("auto: one background page of %s", ini.name[0] ? ini.name : "the saved headset");
                    s_user_connect = 0;
                    btlink_page_scan_hold(hci, 0);
                    s_bg_page = 1;
                    got = try_saved(hci, &ini, &back, &bpsm, BTA_PAGE_MS);
                    s_bg_page = 0;
                    (void)woke_up();              /* the page blocked up to 5 s */
                    s_bg_pages++;
                    if (!got && !bta_auto_page_ok(s_bg_pages))
                        bta_log("auto: %d background pages done, now only listening", s_bg_pages);
                    if (got) {
                        note_event("%s turned on, connecting", ini.name[0] ? ini.name : "Headset");
                        s_ready = back;
                        s_ready_psm = bpsm;
                        break;
                    }
                    if (bta_stop_requested() || transport_dead(hci)) break;
                    btlink_page_scan_hold(hci, 1);
                    set_why("");
                    write_status("disconnected");
                    ctl_set_state("disconnected", NULL);
                    next_auto = now_ms() + bta_auto_gap_ms(s_bg_pages);   /* backoff after this attempt */
                }
            }
        }
        lw_end("leaving idle");
        if (!transport_dead(hci)) btlink_page_scan_hold(hci, 0);   /* put back once */
        if (bta_stop_requested()) break;
        (void)headset_ini_load(&ini);
        continue;
    }

    if (asess) a2dp_close(asess);
close_hci:
    if (hci.ops) {
        /* Leave the radio the way the system expects it (#29): no page or
         * inquiry of ours left running, our ACL closed, scans put back. */
        hci_scan_release(hci);
        btlink_release(hci);
    }
    if (hci.ops && hci.ops->close) hci.ops->close(hci.ctx);
out:
    if (failed) bt_failed_wait(failed);   /* with the controller closed again */
    if (s_rest_thr_up) {
        s_rest_quit = 1;
        pthread_join(s_rest_thr, NULL);
    }
    persist_gain_if_dirty();
    {
        int cc = btlink_last_close_confirmed();
        bta_log("stop: own ACL close %s%s",
                 cc == 1 ? "confirmed (Disconnection Complete)" :
                 cc == 0 ? "sent, completion NOT seen" : "not needed (no link)",
                 btlink_own_acl_pending() ? "; WARNING: an own handle is still marked up" : "");
    }
    write_status("stopped");
    ctl_set_state("stopped", NULL);
    bta_log("stop: engine closed");
}
