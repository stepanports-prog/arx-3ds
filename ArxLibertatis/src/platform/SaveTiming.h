// Aggregate save timings; write the report only after saving so logging does not distort disk timings.
#ifndef ARX_PLATFORM_SAVETIMING_H
#define ARX_PLATFORM_SAVETIMING_H
#include <array>
#include <chrono>
#include <cstdio>
#include "Configure.h"
#include "io/log/Logger.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif
namespace saveTiming {
using Clock = std::chrono::steady_clock;
enum Phase { Open, Scripts, Index, Globals, Player, Objects, FileStart, Compress, DataWrite,
             Flush, Defrag, Table, DiskFlush, Copy, MenuRefresh, RewriteData, Count };
inline constexpr const char * Names[] = { "open", "scripts", "level_index", "globals", "player", "objects",
    "file_start", "compression", "data_write", "finalize", "defrag", "file_table", "disk_flush", "copy_slot", "menu_refresh", "rewrite_data" };
struct State {
 bool active = false;
 std::array<long long, Count> ns = {};
 std::array<unsigned, Count> calls = {};
 unsigned long long rawBytes = 0, storedBytes = 0, writes = 0;
};
inline State state;
class Scope {
 Phase phase;
 bool enabled;
 Clock::time_point start;
public:
 explicit Scope(Phase p) : phase(p), enabled(state.active), start(enabled ? Clock::now() : Clock::time_point()) { }
 ~Scope() {
  if(enabled) {
   state.ns[phase] += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
   ++state.calls[phase];
  }
 }
};
inline void report(const char * text) {
 LogInfo << text;
 #if ARX_HAVE_3DS
 ctrTraceEvent(text);
 #endif
}
class Session {
 bool owner;
 bool ok = false;
 const char * kind;
 Clock::time_point start;
public:
 explicit Session(const char * operation = "slot") : owner(!state.active), kind(operation), start(Clock::now()) {
  if(owner) { state = State(); state.active = true; }
 }
 void success() { ok = true; }
 ~Session() {
  if(!owner) return;
  double total = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
  state.active = false;
  char line[256];
  std::snprintf(line, sizeof(line), "save_timing kind=%s result=%s total_ms=%.3f raw_bytes=%llu stored_bytes=%llu writes=%llu",
      kind, ok ? "ok" : "failed", total, state.rawBytes, state.storedBytes, state.writes);
  report(line);
  for(size_t i = 0; i < Count; ++i) {
   std::snprintf(line, sizeof(line), "save_timing %s_ms=%.3f calls=%u", Names[i], double(state.ns[i]) / 1000000., state.calls[i]);
   report(line);
  }
  report("save_timing end; compression/data_write are inside player/objects; defrag/table/disk_flush/rewrite_data are inside finalize");
 }
};
}
#endif
