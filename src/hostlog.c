// The host event log: see hostlog.h and docs/HOST_EVENTS.md.
//
// Events come from any thread (MPC's UI thread sets and reads parameters, the audio thread reports them and plays the
// pads), so each one is only copied into a ring under a spin lock held for a struct copy; a writer thread formats them
// and writes host_events.log every 20 ms. Nothing touches the file from the audio thread. With the log off every entry
// point returns at its first test.
//
// Never recorded: the unit's serial number (the device tree has one: not read), network addresses, the host name
// (uname's nodename: not read), file paths, patch and file names.
#define _GNU_SOURCE
#include "hostlog.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "params.h"

enum { K_SET, K_READ, K_REPORT, K_VERDICT, K_MARK, K_NOTE };
enum { RING = 8192, TEXT = 96, MAX_LOG = 4 << 20 };

typedef struct {
  int kind, idx, a, b;
  float v, was;
  double t;
  char text[TEXT];
} rec_t;

static rec_t ring[RING];
static unsigned head, tail;              // under lock: head the next to fill, tail the next to write
static unsigned dropped;
static volatile int lock_;
static int on_;                          // host_events = on (and the file opened)
static int fd = -1, refs, stopping, marks;
static pthread_t writer;
static int writer_up;
static pthread_mutex_t life = PTHREAD_MUTEX_INITIALIZER;   // init / release (UI thread)
static struct timespec t0;
static float last[NPARAMS];              // the value MPC last set, was told or read (NAN: not yet)
static unsigned char skip[NPARAMS];      // the waveform's columns, the readouts' values: not logged

static void lock(void) { while (__atomic_test_and_set(&lock_, __ATOMIC_ACQUIRE)) {} }
static void unlock(void) { __atomic_clear(&lock_, __ATOMIC_RELEASE); }

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) * 1e-9;
}

static void put(int kind, int idx, float v, float was, int a, int b, const char *text) {
  rec_t r;
  r.kind = kind, r.idx = idx, r.v = v, r.was = was, r.a = a, r.b = b, r.t = now();
  r.text[0] = 0;
  if (text) snprintf(r.text, sizeof r.text, "%s", text);
  lock();
  if (head - tail < RING) ring[head++ % RING] = r;
  else ++dropped;
  unlock();
}

int hostlog_on(void) { return __atomic_load_n(&on_, __ATOMIC_RELAXED); }

void wrap_trace(int kind, int idx, float v) {
  if (!hostlog_on() || idx < 0 || idx >= NPARAMS || skip[idx]) return;
  float was = last[idx];
  if (kind == 1) {                       // a read: only one that differs from what MPC set, was told or read
    last[idx] = v;
    if (isnan(was) || fabsf(v - was) < 1e-6f) return;
    put(K_READ, idx, v, was, 0, 0, NULL);
    return;
  }
  last[idx] = v;
  put(kind == 0 ? K_SET : K_REPORT, idx, v, was, 0, 0, NULL);
}

void hostlog_verdict(int idx, const char *text) {
  if (hostlog_on()) put(K_VERDICT, idx, 0, 0, 0, 0, text);
}

void hostlog_mark(int note, int velocity) {
  if (hostlog_on()) put(K_MARK, -1, 0, 0, note, velocity, NULL);
}

void hostlog_note(const char *text) {
  if (hostlog_on()) put(K_NOTE, -1, 0, 0, 0, 0, text);
}

// ---- the file ----
static void out(const char *fmt, ...) {
  char buf[2048];   // the header's format legend is one call
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (n >= (int)sizeof buf) n = sizeof buf - 1;
  if (fd >= 0 && write(fd, buf, n) < 0) {}
}

// a small text file's first line, or "" (the device tree's strings: their NULs as ", ")
static void read_line(const char *path, char *buf, int len) {
  buf[0] = 0;
  FILE *f = fopen(path, "r");
  if (!f) return;
  int n = (int)fread(buf, 1, len - 1, f);
  fclose(f);
  if (n < 0) n = 0;
  buf[n] = 0;
  for (int i = 0; i < n; ++i)
    if (buf[i] == '\n') { buf[i] = 0; break; }
  // NUL-separated (compatible): join
  for (int i = 0; i + 1 < n; ++i)
    if (buf[i] == 0 && buf[i + 1]) buf[i] = ',';
  while (n > 0 && (buf[n - 1] == 0 || buf[n - 1] == ' ' || buf[n - 1] == ',')) buf[--n] = 0;
}

static void os_release(char *buf, int len) {
  buf[0] = 0;
  FILE *f = fopen("/etc/os-release", "r");
  if (!f) return;
  char line[256], id[64] = "", ver[64] = "";
  while (fgets(line, sizeof line, f)) {
    if (sscanf(line, "ID=%63s", id) == 1) continue;
    if (sscanf(line, "VERSION_ID=%63s", ver) == 1) continue;
  }
  fclose(f);
  snprintf(buf, len, "%s %s", id, ver);
}

static void header(const char *version) {
  char model[128], compat[256], mpc[64], os[160];
  struct utsname u;
  read_line("/proc/device-tree/model", model, sizeof model);
  read_line("/proc/device-tree/compatible", compat, sizeof compat);
  read_line("/usr/share/Akai/SME0/VERSION", mpc, sizeof mpc);
  os_release(os, sizeof os);
  int un = uname(&u) == 0;
  int virt = strstr(compat, "dummy-virt") || (un && strstr(u.release, "mpclab"));
  time_t t = time(NULL);
  struct tm tm;
  char when[64];
  localtime_r(&t, &tm);
  strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
#if defined(__aarch64__)
  const char *arch = "aarch64";
#elif defined(__arm__)
  const char *arch = "armv7";
#elif defined(__x86_64__)
  const char *arch = "x86_64";
#else
  const char *arch = "other";
#endif
  out("\n======== SurgeXXL host event log, started %s (local time) ========\n", when);
  out("plugin   SurgeXXL %s, %d-bit %s build, %d parameters (VST), built %s\n", version, (int)sizeof(void *) * 8, arch,
      NPARAMS, __DATE__);
  out("device   %s\n", model[0] ? model : "(no device-tree model: not an MPC)");
  out("         device tree: %s\n", compat[0] ? compat : "-");
  out("         %s\n", virt ? "VIRTUAL: the QEMU lab (stock MPC firmware in a virtual machine), not a real unit"
                             : "a real unit, as far as the plugin can tell (no QEMU lab traces)");
  out("software MPC %s; system %s; kernel %s %s\n", mpc[0] ? mpc : "(unknown)", os[0] ? os : "(unknown)",
      un ? u.release : "?", un ? u.machine : "?");
  out("privacy  not recorded: serial numbers, network addresses, host names, file paths, patch and file names\n");
  out("format   seq  seconds  who        parameter (VST index)    value    meaning\n"
      "         MPC>set     MPC set the parameter (a tap, a drag, a Q-Link, UNDO, REDO, an echo); \"was\": what it\n"
      "                     had last set, been told or read\n"
      "         plug>MPC    the plugin reported a value (audioMasterAutomate); MPC records none\n"
      "                     as UNDO steps (a Force, a Live III and the VM, 2026-12-08)\n"
      "         MPC read    MPC read a value other than the last one set, told or read\n"
      "         engine      the engine's verdict on that set (pick mode: tap, UNDO, REDO, echo, ...)\n"
      "         MARK n      a pad hit (note-on): the start of step n of the written procedure\n"
      "         value: as MPC sends it (0..1); [n label]: an option; (= x): in the parameter's own units\n"
      "         not logged: the waveform's columns (wf_, wb_) and readouts' values\n");
}

static void value_text(int idx, float v, char *buf, int len) {
  const param_t *p = &PARAMS[idx];
  if (p->nopts > 1 && p->opts) {
    int n = (int)lroundf(v * (p->nopts - 1));
    if (n < 0) n = 0;
    if (n >= p->nopts) n = p->nopts - 1;
    snprintf(buf, len, "[%d %s]", n, p->opts[n]);
  } else if (p->max > p->min) {
    snprintf(buf, len, "(= %.4g%s%s)", p->min + v * (p->max - p->min), p->unit[0] ? " " : "", p->unit);
  } else {
    buf[0] = 0;
  }
}

static unsigned seq;

static void write_rec(const rec_t *r) {
  char vt[96], wt[32];
  const char *key = r->idx >= 0 && r->idx < NPARAMS ? PARAMS[r->idx].key : "-";
  switch (r->kind) {
    case K_SET: case K_REPORT: case K_READ: {
      static const char *who[] = {"MPC>set", "MPC read", "plug>MPC"};
      const char *w = who[r->kind == K_SET ? 0 : r->kind == K_READ ? 1 : 2];
      value_text(r->idx, r->v, vt, sizeof vt);
      if (isnan(r->was)) snprintf(wt, sizeof wt, "was ?");
      else snprintf(wt, sizeof wt, "was %.5f", r->was);
      out("%06u %9.3f  %-10s %-20s (%3d)  %.5f  %-28s %s\n", ++seq, r->t, w, key, r->idx, r->v, vt, wt);
      break;
    }
    case K_VERDICT:
      out("%06u %9.3f  %-10s %-20s        %s\n", ++seq, r->t, "engine", key, r->text);
      break;
    case K_MARK:
      out("%06u %9.3f  -------- MARK %d -------- (pad note %d, velocity %d)\n", ++seq, r->t, ++marks, r->a, r->b);
      break;
    case K_NOTE:
      out("%06u %9.3f  %-10s %s\n", ++seq, r->t, "note", r->text);
      break;
  }
}

static void drain(void) {
  rec_t batch[256];
  for (;;) {
    unsigned n = 0, lost;
    lock();
    while (tail != head && n < 256) batch[n++] = ring[tail++ % RING];
    lost = dropped, dropped = 0;
    unlock();
    if (lost) out("------ %u events lost (the log fell behind) ------\n", lost);
    for (unsigned i = 0; i < n; ++i) write_rec(&batch[i]);
    if (n < 256) return;
  }
}

static void *writer_main(void *arg) {
  (void)arg;
  for (;;) {
    struct timespec d = {0, 20 * 1000 * 1000};
    nanosleep(&d, NULL);
    drain();
    if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE)) {
      drain();
      return NULL;
    }
  }
}

// log.conf: host_events = on | off (made, off, the first time)
static int conf_on(const char *dir) {
  char path[1024], line[256], v[16];
  snprintf(path, sizeof path, "%s/log.conf", dir);
  FILE *f = fopen(path, "r");
  if (!f) {
    if ((f = fopen(path, "w"))) {
      fputs("# SurgeXXL's host event log: host_events.log in this folder. Read when an instance of the plugin is made\n"
            "# (a project load, a new plugin track).\n"
            "# host_events = on: every value MPC sets for a parameter, every value the plugin reports back, a value MPC\n"
            "#   reads that differs from those, the engine's verdicts on pick mode's taps (UNDO, REDO), and every pad\n"
            "#   hit (note-on) as a numbered MARK. For comparing MPCs on a written procedure (docs/HOST_EVENTS.md).\n"
            "#   off: nothing is logged and nothing is slowed down.\n"
            "# The log holds no serial numbers, network addresses, host names, file paths, or patch or file names.\n"
            "host_events = off\n", f);
      fclose(f);
    }
    return 0;
  }
  int on = 0;
  while (fgets(line, sizeof line, f))
    if (line[0] != '#' && sscanf(line, " host_events = %15s", v) == 1) on = !strcmp(v, "on");
  fclose(f);
  return on;
}

void hostlog_init(const char *dir, const char *version) {
  pthread_mutex_lock(&life);
  ++refs;
  if (!writer_up && conf_on(dir)) {
    char path[1024];
    snprintf(path, sizeof path, "%s/host_events.log", dir);
    int flags = O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC;
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > MAX_LOG) flags |= O_TRUNC;   // a new log past 4 MB
    fd = open(path, flags, 0644);
    if (fd >= 0) {
      clock_gettime(CLOCK_MONOTONIC, &t0);
      seq = 0, marks = 0, head = tail = dropped = 0;
      for (int i = 0; i < NPARAMS; ++i) {
        last[i] = NAN;
        const char *k = PARAMS[i].key;
        skip[i] = (k[0] == 'w' && (k[1] == 'f' || k[1] == 'b') && k[2] == '_') || PARAMS[i].string_display;
      }
      header(version);
      __atomic_store_n(&stopping, 0, __ATOMIC_RELEASE);
      if (pthread_create(&writer, NULL, writer_main, NULL) == 0) {
        writer_up = 1;
        __atomic_store_n(&on_, 1, __ATOMIC_RELEASE);
      } else {
        close(fd), fd = -1;
      }
    }
  }
  if (writer_up) {
    char buf[64];
    snprintf(buf, sizeof buf, "instance made (%d now)", refs);
    put(K_NOTE, -1, 0, 0, 0, 0, buf);
  }
  pthread_mutex_unlock(&life);
}

void hostlog_release(void) {
  pthread_mutex_lock(&life);
  if (refs > 0) --refs;
  if (writer_up) {
    char buf[64];
    snprintf(buf, sizeof buf, "instance closed (%d left)", refs);
    put(K_NOTE, -1, 0, 0, 0, 0, buf);
  }
  if (writer_up && refs == 0) {          // the last one: the writer finishes before the library can go
    __atomic_store_n(&on_, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&stopping, 1, __ATOMIC_RELEASE);
    pthread_join(writer, NULL);
    writer_up = 0;
    close(fd), fd = -1;
  }
  pthread_mutex_unlock(&life);
}
