#pragma once
#include <string>
#include <vector>

// Returns true if the command was a file-system command (handled by fs_shell).
// Sets out_waiting = true if the shell must stay BLOCKED waiting for FS_REPLY.
bool fs_shell_try_execute(const std::vector<std::string>& args,
                          const std::string& raw_line,
                          bool& out_waiting,
                          int& out_wait_pid);

// Handles incoming FS_REPLY messages in shell_poll().
// Returns true if text was printed to the console; sets still_waiting = false when done.
bool fs_shell_on_reply(const struct Message& m, bool& still_waiting);

// Resets compound command state if the fs module crashes or is killed mid-command.
void fs_shell_abort();