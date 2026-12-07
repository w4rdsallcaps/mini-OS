// shell.h - the command-line shell (text UI only).
#pragma once
#include "kernel.h"

void shell_init();
void shell_feed(int ch);       // give the shell one typed character
bool shell_should_quit();
void shell_poll();            // collect module replies (call every loop pass)
void shell_step(PCB& self);   // the shell task (PID 1): sleeps BLOCKED until a command is typed
