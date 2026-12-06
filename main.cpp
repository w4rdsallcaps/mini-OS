// main.cpp - the simulation loop.
// The keyboard is polled on EVERY pass, even while paused, so the shell stays responsive.
// The kernel clock ticks once every (1000 / TICK_RATE_HZ) milliseconds.
#include <cstdio>
#include "config.h"
#include "kernel.h"
#include "shell.h"
#include "platform.h"
#include "module.h"

// tick_ms below is an integer: a rate like 3 Hz would give 333 ms and the clock would drift.
static_assert(TICK_RATE_HZ > 0 && 1000 % TICK_RATE_HZ == 0, "TICK_RATE_HZ must divide 1000");

// Most ticks the loop will catch up on in one pass. If the program was frozen for longer
// (for example while text is selected in the Windows console), the missed time is skipped.
static const int MAX_CATCHUP_TICKS = TICK_RATE_HZ;

int main() {
    platform_init();
    kernel_init(shell_step);            // PID 1 = the shell task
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
        int caught_up = 0;
        while (now >= next_tick && caught_up < MAX_CATCHUP_TICKS) {   // catch up if we fell behind
            kernel_clock();
            next_tick += tick_ms;
            caught_up++;
        }
        if (now >= next_tick) next_tick = now + tick_ms;   // still far behind: skip the lost time
        fflush(stdout);
        platform_sleep_ms(5);
    }
    printf("\nSolus OS halted.\n");
    platform_shutdown();
    return 0;
}
