// shell.h - the command-line shell (text UI only).
#pragma once

void shell_init();
void shell_feed(int ch);       // give the shell one typed character
bool shell_should_quit();
void shell_poll();            // collect module replies (call every loop pass)
