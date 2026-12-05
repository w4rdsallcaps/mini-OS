#include "platform.h"

#ifdef _WIN32
// ------------------------------------------------------------------ Windows
#include <conio.h>
#include <windows.h>

void platform_init() {
    // Enable ANSI escape codes (used by `clear`) on Windows 10+ consoles.
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode)) SetConsoleMode(h, mode | 0x0004);
}
void platform_shutdown() {}
int platform_poll_char() {
    if (!_kbhit()) return -1;
    int c = _getch();
    if (c == 0 || c == 0xE0) { _getch(); return -1; }   // ignore arrow / function keys
    return c;
}
void platform_sleep_ms(int ms) { Sleep(ms); }
uint64_t platform_now_ms() { return GetTickCount64(); }

#else
// ------------------------------------------------------------------ Linux / macOS (for testing)
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#include <time.h>

static termios g_saved;
static bool g_tty = false;

void platform_init() {
    g_tty = isatty(0);
    if (g_tty) {
        tcgetattr(0, &g_saved);
        termios raw = g_saved;
        raw.c_lflag &= ~(ICANON | ECHO);
        tcsetattr(0, TCSANOW, &raw);
    }
}
void platform_shutdown() { if (g_tty) tcsetattr(0, TCSANOW, &g_saved); }
int platform_poll_char() {
    fd_set fds; FD_ZERO(&fds); FD_SET(0, &fds);
    timeval tv = {0, 0};
    if (select(1, &fds, nullptr, nullptr, &tv) <= 0) return -1;
    unsigned char c;
    ssize_t n = read(0, &c, 1);
    if (n == 0) return -2;
    if (n < 0) return -1;
    return c;
}
void platform_sleep_ms(int ms) { usleep(ms * 1000); }
uint64_t platform_now_ms() {
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#endif
