// main.cpp - the simulation loop.
// The keyboard is polled on EVERY pass, even while paused, so the shell stays responsive.
// The kernel clock ticks once every (1000 / TICK_RATE_HZ) milliseconds.
#include <cstdio>
#include "config.h"
#include "kernel.h"
#include "shell.h"
#include "platform.h"
#include "module.h"

int main() {
    platform_init();
    kernel_init();
    modules_init();
    shell_init();

    const int tick_ms = 1000 / TICK_RATE_HZ;
    uint64_t next_tick = platform_now_ms() + tick_ms;
    bool input_open = true;

    while (!shell_should_quit() && input_open) {
        int c;
        while ((c = platform_poll_char()) != -1) {
            if (c == -2) { input_open = false; break; }
            shell_feed(c);
        }
        shell_poll();                       // module replies, even while paused
        uint64_t now = platform_now_ms();
        while (now >= next_tick) {          // catch up if we fell behind
            kernel_clock();
            next_tick += tick_ms;
        }
        fflush(stdout);
        platform_sleep_ms(5);
    }
    printf("\nSolus OS halted.\n");
    platform_shutdown();
    return 0;
}
