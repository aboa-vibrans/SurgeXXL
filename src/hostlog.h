// The host event log (src/hostlog.c): what MPC and the plugin say to each other, for comparing MPCs (a Force, a Live
// III, the virtual Live III) on the same written procedure (docs/HOST_EVENTS.md). Off unless log.conf in the user
// folder says host_events = on. Free of anything that ties a log to a person or a unit: no serial numbers, network
// addresses, host names, file paths, or patch and file names.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

// once per instance: reads (or makes) <userDir>/log.conf; when it is on, opens <userDir>/host_events.log, writes the
// header (first instance) and an "instance" line, and starts the writer thread. version: the plugin's.
void hostlog_init(const char *userDir, const char *version);
// once per instance, as it goes: the last one stops the writer (before MPC may unload the plugin)
void hostlog_release(void);
int hostlog_on(void);
// the wrapper's raw host calls (vst2_wrap.c TRACE, tools/wrap_chunk.py): kind 0 MPC set the parameter, 1 MPC read it,
// 2 the plugin reported it (audioMasterAutomate). idx: the wrapper's parameter index (params.h PARAMS).
void wrap_trace(int kind, int idx, float value);
// the engine's own line about parameter idx (the engine's P_ index: the same as the wrapper's for every engine
// parameter, params.h PARAMS lists them first, in order) (its verdict on a pick mode set: "tap", "UNDO", "REDO", "echo", ...)
void hostlog_verdict(int idx, const char *text);
// a note-on (a pad hit): a step mark of the procedure
void hostlog_mark(int note, int velocity);
// anything else worth a line ("state restored")
void hostlog_note(const char *text);

#ifdef __cplusplus
}
#endif
