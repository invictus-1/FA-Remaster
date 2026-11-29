// Engine log. Lines are written in the same "level: message" form as the original
// game log so the two can be compared line by line.
#pragma once
#include <string>
#include <vector>
#include <string_view>

namespace moho {

enum class LogLevel { Debug, Info, Warning, Error };

// False when the file could not be made (its folder is missing, no right to write there).
bool LogOpenFile(const std::string& path);
// The log a program with a window writes when no --log names one: `<folder>/<program>_YYYYMMDD_HHMMSS.log` (the
// PC's own time; the folder is made if it is missing), with the build (core/build_stamp.h) as its first line. Of
// that program's logs there only the newest `keep` stay, this one counted: older ones go, each with its crash dump
// (`<the same name>.dmp`, core/crash.h); a file of any other name in the folder is never touched. Returns the
// file's name, "" when it could not be made (then nothing is open, as after a failed LogOpenFile).
std::string LogOpenDefault(const std::string& folder, const std::string& program, int keep = 10);
void LogSetEcho(bool echoToStdout);
// MOHO64_WARNINGS=<file> (the gate's script-error check, engine-ref\gate.ps1): from this call on every warning and
// error message of the game (channel 0, below) is counted, and at the program's end the file gets "total N" and
// one "count<TAB>message" line per distinct message, sorted: the message's first line, cut at 200 characters, with
// every word of 6 or more hex digits (a digit among them) as '#' (addresses and large numbers differ run to run).
// Counting only: the log is the same with it as without.
void LogTallyToFile(const std::string& path);
// The same count kept in memory for a report (the debugger: a game's script errors and warnings by kind, with the
// game tick each kind first and last came at). LogTallyKeep starts the counting (no file; nothing if it runs
// already); LogTallyClear empties it and forgets the tick (a new game in the same process); LogTallyEntries is what is counted so far,
// by message. The tick is the one the simulation last said with LogSetGameTick (Sim::Tick does, at each beat's
// start and again at its end with the tick the game has then, so that what happens between two beats, an order
// applied there, carries the coming beat's tick; -1: no game yet). Counting only: the log is the same with it as
// without.
// The count is the game's: channel 0. A host that runs another simulation beside the game (a replay scan, a menu
// battle) wraps that work in LogTallyChannel(1) ... LogTallyChannel(0): a thread whose channel is not 0 adds
// nothing to the count and does not change the game tick (its LogSetGameTick does nothing), while its log lines are
// written as before. The channel is the thread's own (thread_local, 0 at a thread's start). A sim's worker pool
// (core/workers.h) carries the channel of the thread that starts a job into the workers for that job, so a host
// sets it on the thread that runs the other sim's beats only; any other thread such a sim uses, the host sets
// itself. LogTallyKeep, LogTallyClear, LogTallyEntries and MOHO64_WARNINGS' file are about channel 0 only, from
// whatever thread they are called.
struct LogTallyEntry {
  std::string message;  // (as in MOHO64_WARNINGS' file: the first line, cut, addresses and large numbers as '#')
  int count = 0;
  bool error = false;   // an error line among them (else warnings only)
  int firstTick = -1, lastTick = -1;
};
void LogTallyKeep();
void LogTallyClear();
std::vector<LogTallyEntry> LogTallyEntries();
void LogSetGameTick(int tick);
void LogTallyChannel(int channel);  // this thread's channel from now on (0: the game)
int LogTallyChannelNow();           // this thread's channel
// A tripwire at a declared gap: something the engine knowingly does not carry out yet has just happened in a game (an
// order with no task behind it, a script calling an engine function that is a stub). Log only: nothing of the game
// changes. The message is written as a warning the first time it comes in this process (a gap an AI reaches every
// beat would fill the log), and EVERY case of the game's (channel 0) is counted for MOHO64_WARNINGS (`times` cases
// at once, for a count taken elsewhere), so the gate's warning check sees a gap that a change newly reaches, or
// reaches more often. Keep what differs from case to case (ticks, unit ids) out of the message: the same kind of
// case must give the same text.
void LogTripwire(std::string_view message, int times = 1);
void LogWrite(LogLevel level, std::string_view message);
void Logf(LogLevel level, const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
// For the crash handler (core/crash.h): one "error: " line to the log file and to stderr, without waiting for the
// log's lock (the crashing thread may hold it), then flushed; and the log file's buffer written out.
void LogEmergency(const char* line);
void LogFlush();
// The crash handler says that this thread is in it (core/crash.cpp, before its first line): from then on this thread's
// LogWrite / Logf / LogTripwire do not wait for the log's lock either (they try it and write anyway), so a host's
// call at the crash (CrashSetBeforeReport; moho64ui's hands the renderer's last line to Logf) cannot hang on a lock
// the crashing thread itself holds. Found by the check of 2026-11-17: a fault inside a log write then lost the dump.
void LogCrashing();
// For the crash tests only (moho64 --crash-test-log): takes the log's lock as a write does and faults while it holds
// it: the crash handler, and a host's call in it that writes to the log, must not wait for that lock.
void LogTestFaultUnderLock();

}  // namespace moho
