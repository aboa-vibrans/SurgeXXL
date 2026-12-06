// Gen2 MPC (MPC OS 3.x, aarch64) decodes every image of every plugin skin it loads into a RAM disk,
// /var/volatile/tmp/filmstrips/temp_<hex>.img, and never deletes them: a new set at every app start and every plugin
// load, kept until a reboot (measured on a virtual MPC Live III, 2026-12-06: ~225 MB at each app start, ~330 MB for
// SurgeXXL's skin before its images were shared; also reported by lichthaus/mpc-vst-mem-purge). The files of the app
// that is running are its own (it may read them again; they need not be open), but those of an app that has since quit
// or been restarted are no one's. purgeFilmstrips() deletes those: temp_*.img older than the running process, that no
// process has open or mapped. Gen1 (the Force) keeps no such files.
#pragma once
#include <dirent.h>
#include <string>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace sxxl {

struct PurgeResult {
  int deleted = 0, kept = 0, failed = 0;
  long long bytes = 0;
};

// the running process's start, in seconds since the epoch (0: unknown)
inline time_t processStart() {
  long long btime = 0, ticks = 0;
  if (FILE *f = fopen("/proc/stat", "r")) {
    char line[256];
    while (fgets(line, sizeof line, f))
      if (sscanf(line, "btime %lld", &btime) == 1) break;
    fclose(f);
  }
  if (FILE *f = fopen("/proc/self/stat", "r")) {
    char buf[1024];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    const char *p = strrchr(buf, ')');          // (the command's name may hold spaces)
    // after ") ": state is field 3; starttime is field 22
    for (int field = 2; p && *p && field < 22; ++p)
      if (*p == ' ') ++field;
    if (p) ticks = atoll(p);
  }
  long hz = sysconf(_SC_CLK_TCK);
  if (!btime || !ticks || hz <= 0) return 0;
  return (time_t)(btime + ticks / hz);
}

// every file under dir that a process has open or mapped (by /proc/<pid>/fd and /proc/<pid>/maps)
inline std::set<std::string> filesInUse(const std::string &dir) {
  std::set<std::string> used;
  DIR *proc = opendir("/proc");
  if (!proc) return used;
  while (struct dirent *e = readdir(proc)) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    std::string pid = std::string("/proc/") + e->d_name;
    if (DIR *fds = opendir((pid + "/fd").c_str())) {
      while (struct dirent *fd = readdir(fds)) {
        char target[4096];
        ssize_t n = readlink((pid + "/fd/" + fd->d_name).c_str(), target, sizeof target - 1);
        if (n <= 0) continue;
        target[n] = 0;
        if (!strncmp(target, dir.c_str(), dir.size())) used.insert(target);
      }
      closedir(fds);
    }
    if (FILE *maps = fopen((pid + "/maps").c_str(), "r")) {
      char line[4096 + 128];
      while (fgets(line, sizeof line, maps)) {
        const char *path = strstr(line, dir.c_str());
        if (!path) continue;
        std::string s(path);
        while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
        used.insert(s);
      }
      fclose(maps);
    }
  }
  closedir(proc);
  return used;
}

// delete dir's temp_*.img last changed before `before` that no process has open or mapped
inline PurgeResult purgeFilmstrips(const std::string &dir, time_t before) {
  PurgeResult r;
  DIR *d = opendir(dir.c_str());
  if (!d) return r;
  std::set<std::string> used = filesInUse(dir);
  while (struct dirent *e = readdir(d)) {
    size_t n = strlen(e->d_name);
    if (n <= 9 || strncmp(e->d_name, "temp_", 5) || strcmp(e->d_name + n - 4, ".img")) continue;
    std::string path = dir + "/" + e->d_name;
    struct stat st;
    if (lstat(path.c_str(), &st) || !S_ISREG(st.st_mode)) continue;
    if (st.st_mtime >= before || used.count(path)) {
      ++r.kept;
      continue;
    }
    if (unlink(path.c_str()) == 0) ++r.deleted, r.bytes += st.st_size;
    else ++r.failed;
  }
  closedir(d);
  return r;
}

// in MPC on Gen2: the leftovers of the apps that ran before this one (none, anywhere else)
inline bool insideGen2Mpc() {
#if defined(__aarch64__)
  char exe[256];
  ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
  if (n <= 0) return false;
  exe[n] = 0;
  return !strcmp(exe, "/usr/bin/MPC");
#else
  return false;
#endif
}

}  // namespace sxxl
