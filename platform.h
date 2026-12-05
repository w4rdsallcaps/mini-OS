// platform.h - the only file that knows about Windows vs. Linux.
#pragma once
#include <cstdint>

void     platform_init();
void     platform_shutdown();
int      platform_poll_char();   // next key, -1 = none waiting, -2 = input closed
void     platform_sleep_ms(int ms);
uint64_t platform_now_ms();
