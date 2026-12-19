// How a program of this repository starts on macOS: once more, with the random offset of its code turned off.
//
// A saved game is the game's block of memory as it stood, pointers into the program's code among them, and the file
// holds the address of one function of the program, which the program that reads it has to have as well
// (core/sim_heap.cpp, Mine). On Windows a program stands at its linked addresses every time it starts. On a Mac it
// does not: the executable is loaded at a random offset at each start, and on Apple Silicon no other kind links. So
// a game saved on a Mac was refused by the same program that had saved it (2026-12-16: "it was saved by another build
// of the program"). The offset is switched off only where a process is started: a process that finds itself shifted
// starts this program again without the shift, waits for that one, and ends with its status. The first has made
// nothing yet (no log, no thread), so the second is the run.
//
// Once only. The flag is the system's own and in no public header, so another macOS, the Rosetta build or a debugger
// may not keep it: the first process puts MOHO64_MACOS_ONCE_MORE in the second's environment, and a process that has
// the variable and is shifted still goes on without starting a third. Without it each would find itself shifted as the
// one before, up to the user's limit of processes, all waiting for the last.
//
// A start that is shifted (that one, or where the second could not be started) saves no game: Mine writes the shifted
// address into the file, and no later start reads it. The Esc menu's Save is greyed with the reason, as where the block
// of memory is taken (ui/app/game_session.cpp, SaveBlocked), which asks moho_macos_code_at_linked_addresses.
// The variable set beforehand switches the second start off, as under a debugger.
#if defined(__APPLE__)
#include <mach-o/loader.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "core/hostfs.h"

extern "C" {
extern char** environ;
extern const struct mach_header_64 _mh_execute_header;  // (the linker's, at the head of this executable)
}

namespace {

pid_t g_child = 0;
void Pass(int sig) {
  if (g_child > 0) kill(g_child, sig);
}

// The executable's linked address: that of its __TEXT segment, as the linker wrote it into the file.
uintptr_t LinkedAddress() {
  const auto* head = &_mh_execute_header;
  const auto* cmd = reinterpret_cast<const unsigned char*>(head) + sizeof(struct mach_header_64);
  for (uint32_t i = 0; i < head->ncmds; ++i) {
    const auto* segment = reinterpret_cast<const struct segment_command_64*>(cmd);
    if (segment->cmd == LC_SEGMENT_64 && std::strncmp(segment->segname, "__TEXT", 7) == 0)
      return static_cast<uintptr_t>(segment->vmaddr);
    cmd += segment->cmdsize;
  }
  return 0;
}

// (the mark of the process that was started again, or that is not to be; the top of the file)
constexpr char kOnceMore[] = "MOHO64_MACOS_ONCE_MORE";

}  // namespace

// True where this process's code stands at its linked addresses (the executable's slide is 0): a game saved in it is
// read by the next start of the program. False: by none.
bool moho_macos_code_at_linked_addresses() {
  return reinterpret_cast<uintptr_t>(&_mh_execute_header) == LinkedAddress();
}

// True where this process is the run: its code at its linked addresses, or shifted and not started again (the top of
// the file). False where another process is the run now: `status` is how that one ended.
bool moho_macos_stands_at_linked_addresses(char** argv, int* status) {
  if (moho_macos_code_at_linked_addresses()) return true;
  if (getenv(kOnceMore)) {  // (started again already and shifted still, or the second start switched off)
    std::fprintf(stderr, "moho64: started at a random address, though started again already (%s is in its environment):"
                          " a game saved in it could not be read again\n", kOnceMore);
    return true;
  }
  const std::filesystem::path exe = moho::hostfs::ProgramFile();
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  // (the system's own flag for it, which its public header does not name; a debugger's start uses it too)
  int why = posix_spawnattr_setflags(&attr, 0x0100);
  if (why == 0 && setenv(kOnceMore, "1", 1) != 0) why = ENOMEM;  // (no start without the mark; memory is all setenv wants)
  std::signal(SIGCHLD, SIG_DFL);  // (a launcher's SIG_IGN is inherited: the second would be reaped unseen, waitpid saying ECHILD)
  if (why == 0) why = posix_spawn(&g_child, exe.c_str(), nullptr, &attr, argv, environ);
  posix_spawnattr_destroy(&attr);
  if (why != 0) {  // going on as it stands: no game is saved in this start, and SaveBlocked says so to the player
    std::fprintf(stderr, "moho64: started at a random address, and could not be started again at its linked ones (%s):"
                          " a game saved in it could not be read again\n", std::strerror(why));
    return true;
  }
  std::signal(SIGINT, Pass);
  std::signal(SIGTERM, Pass);
  std::signal(SIGHUP, Pass);
  std::signal(SIGQUIT, Pass);
  int how = 0;
  while (waitpid(g_child, &how, 0) < 0 && errno == EINTR) {
  }
  if (WIFEXITED(how)) *status = WEXITSTATUS(how);
  else if (WIFSIGNALED(how)) *status = 128 + WTERMSIG(how);
  return false;
}
#endif
