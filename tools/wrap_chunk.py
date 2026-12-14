#!/usr/bin/env python3
"""Copy mpc-vst-plugins' wrapper/vst2_wrap.c into the build with SurgeXXL's changes.

    python3 tools/wrap_chunk.py <mpc-vst-plugins dir> <out file>

1. A bigger state chunk. The framework's wrapper keeps the plugin's state chunk in a fixed 8192-byte buffer. A Surge
   sound is far bigger (the whole patch: parameters, modulation, the wavetables it uses, step sequences, MSEGs: 35-160
   KB, as base64 text 50-210 KB), so SurgeXXL builds the wrapper with that buffer CHUNK_MAX bytes long (vst.json
   "defines"). The same change, a CHUNK_MAX define defaulting to 8192, is offered upstream (docs/UPSTREAM.md); once
   mpc-vst-plugins has it, that part goes.
2. The OSC page's waveform columns (wf_N, wb_N; src/engine.cpp) go to MPC in the block the engine names them
   (mpc_engine_changed), not with the other engine and CC changes every 1024 frames: the engine paces them itself, a
   few per block, and a 1024-frame batch put up to 256 audioMasterAutomate calls into one audio callback (dropouts
   on a Force, 2026-11-27). The display_rev poll leaves them out, so they are never reported twice.
3. The host event log (src/hostlog.c, docs/HOST_EVENTS.md): the wrapper's own trace hook (WRAP_TRACE: every
   setParameter and getParameter, kinds 0 and 1) is on, and every audioMasterAutomate goes through SXXL_AUTOMATE,
   which traces it as kind 2 first. hostlog.c's wrap_trace() returns at once while log.conf has the log off.
4. Q-Link turns on an option list (a button list, a popup field, a switch) are counted: SXXL_QL_TICKS events per option
   (SXXL_QL_TICKS_LONG on a list of more than 16), one way; a turn back starts over. The framework steps one option per
   event, so on a Force a list ran on too fast, and in a spin, where MPC sends from its own running value instead of the
   value it read back, a move of half an option or more was taken as a direct set and could skip one or land one back
   (2026-12-13). The data wheel sends the same kind of event, so the framework cannot count Q-Link events without
   making the wheel take as many clicks; here they are told apart by size: a Q-Link event is a whole number (1..4 on a
   Force) of 1/128 of the range from the value MPC read back or, in a spin, from the value it sent last, exact to float
   precision (not put on a 1/128 grid first, as the wheel's value is on 0.01: the Force probe's whole-number knob, at
   k/7, got exactly 7/128 per event), where a wheel click is 0.01 (1.28/128) and a drag an arbitrary amount (docs/NOTES.md "Input probe" in
   mpc-vst-plugins). SurgeXXL has no list of 33 or 65 options, where a tap on the next option would also be a whole
   number of 1/128 within the limit. A data wheel click (or +/-) is the read-back value put on a 0.01 grid and moved
   0.01 or 0.02 (host event log, virtual Live III, 2026-12-14: 0.0909 -> 0.08). It steps one option its way: settle()
   took a wheel reversal on a list of over 25 options (a click is under half an option there) for a move on.
   Taps, drags and automation step as before.
5. A changed display_rev's re-read of every parameter (to report the values the engine moved by itself) is spread over
   the next blocks, SXXL_REV_SCAN parameters a block, instead of all ~2170 in the one block: it took about 90 % of a
   block's time on a Raspberry Pi 5 (test/host_bench.c), several blocks' on a Force, after every change that bumps
   display_rev (a TABLE or TYPE step, a patch load): crackles (2026-12-14). A value the engine moved reaches MPC within
   about 17 blocks (50 ms). A display_rev change during a scan finishes it and scans once more.
6. A key the engine reports changed (mpc_engine_changed: the waveform's columns, a list's marks, a type change's
   controls) is found by a hash of the keys, not by comparing it with every parameter's (up to ~2170 strcmp a key, on
   the audio thread, several keys a block).
Everything else is the framework's file as it is.
"""
import os
import re
import sys

OLD = "    char chunk[8192];"
NEW = "    char chunk[CHUNK_MAX];   /* SurgeXXL (tools/wrap_chunk.py): the state chunk's buffer, from vst.json */"
GUARD = ("#ifndef CHUNK_MAX\n#define CHUNK_MAX 8192 /* SurgeXXL (tools/wrap_chunk.py): the state chunk buffer's size */\n"
         "#endif\n")
WAVE_KEY = ("/* SurgeXXL (tools/wrap_chunk.py): the waveform's columns, which the engine reports and paces itself */\n"
            "static int sxxl_wave(int i) {\n"
            "    const char *k = PARAMS[i].key;\n"
            "    return k[0] == 'w' && (k[1] == 'f' || k[1] == 'b') && k[2] == '_';\n"
            "}\n")
REV_OLD = "                if (PARAMS[i].momentary || popup_is(i) || reset_is(i) || PARAMS[i].string_display) continue;"
REV_NEW = ("                if (PARAMS[i].momentary || popup_is(i) || reset_is(i) || PARAMS[i].string_display || sxxl_wave(i))"
           " continue;   /* SurgeXXL */")
NOW_OLD = "        pthread_mutex_unlock(&w->lock);\n    }\n    if ((w->cc_report -= n) <= 0) {"
NOW_NEW = ("        pthread_mutex_unlock(&w->lock);\n"
           "        for (int i = 0; i < NPARAMS; i++)   /* SurgeXXL: the waveform's columns at once, outside the lock */\n"
           "            if (w->cc_changed[i] && sxxl_wave(i)) {\n"
           "                w->cc_changed[i] = 0;\n"
           "                w->master(&w->fx, audioMasterAutomate, i, 0, 0, get_norm(w, i));\n"
           "            }\n"
           "    }\n    if ((w->cc_report -= n) <= 0) {")


TRACE_OLD = "#ifdef WRAP_TRACE"
TRACE_NEW = ("#define WRAP_TRACE 1   /* SurgeXXL (tools/wrap_chunk.py): wrap_trace() is src/hostlog.c's */\n"
             "#ifdef WRAP_TRACE")
AUTO_DEF = ("/* SurgeXXL (tools/wrap_chunk.py): a report to the host, traced first (src/hostlog.c) */\n"
            "#define SXXL_AUTOMATE(w_, i_, v_) do { float sv_ = (v_); TRACE(2, (i_), sv_); "
            "(w_)->master(&(w_)->fx, audioMasterAutomate, (i_), 0, 0, sv_); } while (0)\n")
QL_FUNC = r"""/* SurgeXXL (tools/wrap_chunk.py, 4): Q-Link turns on an option list, counted */
#ifndef SXXL_QL_TICKS
#define SXXL_QL_TICKS 3        /* Q-Link events per option on a list of up to 16 options */
#endif
#ifndef SXXL_QL_TICKS_LONG
#define SXXL_QL_TICKS_LONG 2   /* on a longer list (filter, waveshaper and effect types) */
#endif
#define SXXL_QL_MAX 6          /* the largest Q-Link event, in 1/128 of the range (a Force: 1..4 in a spin) */
/* a Q-Link event's size in 1/128 of the range, from the value MPC measured it from; 0: not a Q-Link event */
static int sxxl_ql_units(float n, float from) {
    if (from < 0) return 0;
    float u = (n - from) * 128, r = roundf(u);
    if (r == 0 || fabsf(r) > SXXL_QL_MAX || fabsf(u - r) > 0.002f) return 0;
    return (int)r;
}
"""
QL_FIELD_OLD = "    float qacc[NPARAMS];"
QL_FIELD_NEW = ("    int sxxl_scan, sxxl_again;   /* SurgeXXL (tools/wrap_chunk.py, 5): the re-read's next parameter (-1 = none), once more */\n"
                "    float sxxl_sent[NPARAMS];   /* SurgeXXL (tools/wrap_chunk.py, 4): an option list's last host value (-1 = none) */\n"
                "    float qacc[NPARAMS];")
QL_INIT_OLD = "for (int i = 0; i < NPARAMS; i++) w->last_pos[i] = w->last_norm[i] = -1;"
QL_INIT_NEW = ("for (int i = 0; i < NPARAMS; i++) w->last_pos[i] = w->last_norm[i] = w->sxxl_sent[i] = -1;\n"
               "    w->sxxl_scan = -1;   /* SurgeXXL (tools/wrap_chunk.py, 5) */")
QL_OLD = """        nudge = fabsf(pos - roundf(pos)) > 0.001f;
        if (p->qlink_ticks > 1 && nudge && fabsf(pos - cur) < 0.5f) {"""
QL_NEW = """        nudge = fabsf(pos - roundf(pos)) > 0.001f;
        /* SurgeXXL (tools/wrap_chunk.py, 4): a Q-Link event, measured from the value MPC read back or, in a spin, from
         * the value it sent last, counts toward the next option; MPC then reads the same option back */
        float from = get_norm(w, i), sent = w->sxxl_sent[i], wk = n * 100;
        int qk = p->momentary ? 0 : sxxl_ql_units(n, from);
        if (!qk && !p->momentary) qk = sxxl_ql_units(n, sent);
        /* MPC clamps what it sends: an event that ends on the first or last option, in a run of Q-Link events */
        int edge = !qk && !p->momentary && (n <= 0 || n >= 1) && sent >= 0 && n != sent &&
                   fabsf(n - sent) * 128 <= SXXL_QL_MAX + 0.002f;
        if (edge) qk = n >= 1 ? 1 : -1;
        w->sxxl_sent[i] = qk ? n : -1;
        /* a data wheel click (or +/-): MPC sends the value it read back put on a 0.01 grid, one or two 0.01 on (a Live
         * III: 0.0909 -> 0.08). One option its way: settle() takes a wheel reversal on a list of over 25 options (a click
         * is under half an option there) for a move on */
        int wheel = !qk && !p->momentary && nudge && n != from && fabsf(n - from) < 0.031f && fabsf(wk - roundf(wk)) < 0.0001f;
        if (qk && (nudge || edge)) {
            int dir = qk > 0 ? 1 : -1;
            int ticks = p->qlink_ticks > 1 ? p->qlink_ticks : p->nopts > 16 ? SXXL_QL_TICKS_LONG : SXXL_QL_TICKS;
            w->last_pos[i] = -1;             /* a wheel click next takes its way from the option (settle()) */
            if (dir * w->qacc[i] < 0) w->qacc[i] = 0;
            w->qacc[i] += dir;
            if (fabsf(w->qacc[i]) < ticks) return;
            w->qacc[i] = 0;
            idx = roundf(cur) + dir;
            if (idx < 0 || idx > p->nopts - 1) return;
        } else if (wheel && p->qlink_ticks <= 1) {
            w->qacc[i] = 0;
            w->last_pos[i] = pos;            /* as settle() keeps it: a drag event that landed on the grid goes on */
            idx = fminf(fmaxf(roundf(cur) + (n > from ? 1 : -1), 0), p->nopts - 1);
        } else if (p->qlink_ticks > 1 && nudge && fabsf(pos - cur) < 0.5f) {"""
AUTO_RE = re.compile(r"(\w+)->master\(&\1->fx, audioMasterAutomate, (\w+(?:->\w+)?(?:\[\w+\])?), 0, 0, (.*?)\);")


SCAN_OLD = """            /* report what the engine changed by itself, so the host moves controls and re-evaluates
             * IndexedEnabling (when= panels), not only text */
            for (int i = 0; i < NPARAMS; i++) {
""" + REV_NEW + """
                float v = get_norm(w, i);
                if (fabsf(v - w->last_norm[i]) > 1e-4f) { w->last_norm[i] = v; w->master(&w->fx, audioMasterAutomate, i, 0, 0, v); }
            }
        }
    }
"""
SCAN_NEW = """            /* report what the engine changed by itself, so the host moves controls and re-evaluates
             * IndexedEnabling (when= panels), not only text: SurgeXXL (tools/wrap_chunk.py, 5) over the next blocks */
            if (w->sxxl_scan < 0) w->sxxl_scan = 0;
            else w->sxxl_again = 1;
        }
    }
    if (HAS_DISPLAY_REV && w->sxxl_scan >= 0) {
        int end = w->sxxl_scan + SXXL_REV_SCAN < NPARAMS ? w->sxxl_scan + SXXL_REV_SCAN : NPARAMS;
        for (int i = w->sxxl_scan; i < end; i++) {
""" + REV_NEW + """
                float v = get_norm(w, i);
                if (fabsf(v - w->last_norm[i]) > 1e-4f) { w->last_norm[i] = v; w->master(&w->fx, audioMasterAutomate, i, 0, 0, v); }
        }
        if (end < NPARAMS) w->sxxl_scan = end;
        else w->sxxl_scan = w->sxxl_again ? 0 : -1, w->sxxl_again = 0;
    }
"""
SCAN_DEF = "#ifndef SXXL_REV_SCAN\n#define SXXL_REV_SCAN 128   /* SurgeXXL (tools/wrap_chunk.py, 5): parameters re-read a block */\n#endif\n"


KEYS_OLD = """            for (int i = 0; i < NPARAMS; i++)
                if (!strcmp(PARAMS[i].key, key)) {
                    w->last_pos[i] = -1;   /* the host's last position no longer stands (settle()) */
                    w->cc_changed[i] = 1;
                    if (PARAMS[i].nopts > 1) w->need_update_display = 1;
                    break;
                }
"""
KEYS_NEW = """            for (int i = sxxl_key_index(key); i >= 0; i = -1) {   /* SurgeXXL (tools/wrap_chunk.py, 6) */
                    w->last_pos[i] = -1;   /* the host's last position no longer stands (settle()) */
                    w->cc_changed[i] = 1;
                    if (PARAMS[i].nopts > 1) w->need_update_display = 1;
            }
"""
KEYS_FUNC = r"""/* SurgeXXL (tools/wrap_chunk.py, 6): a parameter's index by its key, from a hash table made once */
#define SXXL_KEY_SLOTS 8192   /* a power of two, over twice NPARAMS */
static int sxxl_key_slot[SXXL_KEY_SLOTS];
static pthread_once_t sxxl_key_once = PTHREAD_ONCE_INIT;
static unsigned sxxl_key_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}
static void sxxl_key_init(void) {
    for (int s = 0; s < SXXL_KEY_SLOTS; s++) sxxl_key_slot[s] = -1;
    for (int i = 0; i < NPARAMS; i++) {
        unsigned s = sxxl_key_hash(PARAMS[i].key) & (SXXL_KEY_SLOTS - 1);
        while (sxxl_key_slot[s] >= 0) s = (s + 1) & (SXXL_KEY_SLOTS - 1);
        sxxl_key_slot[s] = i;
    }
}
static int sxxl_key_index(const char *key) {
    pthread_once(&sxxl_key_once, sxxl_key_init);
    for (unsigned s = sxxl_key_hash(key) & (SXXL_KEY_SLOTS - 1); sxxl_key_slot[s] >= 0; s = (s + 1) & (SXXL_KEY_SLOTS - 1))
        if (!strcmp(PARAMS[sxxl_key_slot[s]].key, key)) return sxxl_key_slot[s];
    return -1;
}
_Static_assert(NPARAMS * 2 < SXXL_KEY_SLOTS, "SXXL_KEY_SLOTS too small");
"""


def once(text, old, new):
    if text.count(old) != 1:
        sys.exit("wrap_chunk: mpc-vst-plugins' vst2_wrap.c changed; update tools/wrap_chunk.py (%r)" % old[:50])
    return text.replace(old, new)


def main():
    src = os.path.join(sys.argv[1], "wrapper", "vst2_wrap.c")
    out = sys.argv[2]
    text = open(src).read()
    if "CHUNK_MAX" not in text:          # upstream has it already: leave that part as it is
        text = once(text, OLD, NEW)
        text = once(text, '#include "params.h"\n', '#include "params.h"\n' + GUARD)
    text = once(text, '#include "params.h"\n', '#include "params.h"\n' + WAVE_KEY)
    text = once(text, '#include "params.h"\n', '#include "params.h"\n' + QL_FUNC)
    text = once(text, QL_FIELD_OLD, QL_FIELD_NEW)
    text = once(text, QL_INIT_OLD, QL_INIT_NEW)
    text = once(text, QL_OLD, QL_NEW)
    text = once(text, REV_OLD, REV_NEW)
    text = once(text, SCAN_OLD, SCAN_NEW)
    text = once(text, KEYS_OLD, KEYS_NEW)
    text = once(text, "#ifndef HAS_TRANSPORT", KEYS_FUNC + "#ifndef HAS_TRANSPORT")
    text = once(text, '#include "params.h"\n', '#include "params.h"\n' + SCAN_DEF)
    text = once(text, NOW_OLD, NOW_NEW)
    text = once(text, TRACE_OLD, TRACE_NEW)
    text = once(text, "#ifndef HAS_TRANSPORT", AUTO_DEF + "#ifndef HAS_TRANSPORT")
    text, n = AUTO_RE.subn(lambda m: "SXXL_AUTOMATE(%s, %s, %s);" % (m.group(1), m.group(2), m.group(3)), text)
    if n < 6 or re.search(r"master\(&\w+->fx, audioMasterAutomate, (?!\(i_\))", text):
        sys.exit("wrap_chunk: an audioMasterAutomate call SXXL_AUTOMATE didn't take; update tools/wrap_chunk.py")
    open(out, "w").write(text)


if __name__ == "__main__":
    main()
