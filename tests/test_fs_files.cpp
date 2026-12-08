// tests/test_fs_files.cpp - standalone unit test for the open-file table (fs_files) on fs_core.
// Build from the project folder:
//   g++ -std=c++17 -Wall -Wextra -O2 -o tests/test_fs_files.exe tests/test_fs_files.cpp fs_core.cpp fs_files.cpp
// Run:  tests/test_fs_files.exe   (ends with "ALL FS_FILES TESTS PASSED")
#include <cstdio>
#include <cstring>
#include "../fs_core.h"
#include "../fs_files.h"

static int g_fail = 0;

// Print PASS/FAIL for one check and count failures.
static void check(const char* what, bool ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) g_fail++;
}

int main() {
    fs_format();
    fs_files_reset();
    check("reset: 0 open fds", fs_open_count() == 0);

    // ---- open errors ----
    check("open missing file -> ERR_NOTFOUND", fs_open("nope", FS_MODE_RDWR) == ERR_NOTFOUND);
    check("create 'data'", fs_create("data") == FS_OK);
    check("open with bad mode -> ERR_BADFD", fs_open("data", 99) == ERR_BADFD);

    // ---- write > 64 bytes (crosses a block boundary) ----
    const char* text =
        "The quick brown fox jumps over the lazy dog. Solus OS fs_files test spans blocks!!";
    int tlen = (int)strlen(text);                // 82 bytes > FS_BLOCK_SIZE (64)
    int fd = fs_open("data", FS_MODE_RDWR);
    check("open 'data' -> fd 0", fd == 0);
    check("open_count == 1", fs_open_count() == 1);
    int idx = fs_find("data");
    check("fs_is_open(data) true while open", fs_is_open(idx));

    // write in two pieces like the shell's chunking (63 + rest)
    int w1 = fs_write(fd, text, 63);
    int w2 = fs_write(fd, text + 63, tlen - 63);
    check("write chunk 1 = 63 bytes", w1 == 63);
    check("write chunk 2 = rest", w2 == tlen - 63);
    const DirEntry* e = fs_dir_entry(idx);
    check("file size == text length", e && e->size == tlen);
    int f = 0, used = 0, total = 0;
    fs_stats(&f, &used, &total);
    check("file uses 2 blocks", used == 2);

    check("close fd", fs_close(fd) == FS_OK);
    check("fs_is_open(data) false after close", !fs_is_open(idx));
    check("open_count == 0 after close", fs_open_count() == 0);

    // ---- ERR_BADFD on closed / invalid fds ----
    char buf[128];
    check("read closed fd -> ERR_BADFD", fs_read(fd, buf, 10) == ERR_BADFD);
    check("write closed fd -> ERR_BADFD", fs_write(fd, "x", 1) == ERR_BADFD);
    check("close closed fd -> ERR_BADFD", fs_close(fd) == ERR_BADFD);
    check("read fd -1 -> ERR_BADFD", fs_read(-1, buf, 10) == ERR_BADFD);
    check("write fd 16 -> ERR_BADFD", fs_write(FS_MAX_OPEN, "x", 1) == ERR_BADFD);
    check("close fd 999 -> ERR_BADFD", fs_close(999) == ERR_BADFD);

    // ---- re-open and read back in 63-byte pieces (like cat) ----
    fd = fs_open("data", FS_MODE_READ);
    check("re-open read-only", fd >= 0);
    memset(buf, 0, sizeof(buf));
    int r1 = fs_read(fd, buf, 63);
    int r2 = fs_read(fd, buf + 63, 63);
    int r3 = fs_read(fd, buf + 126 - 1, 1);   // at EOF now
    check("read 1 = 63 bytes", r1 == 63);
    check("read 2 = rest", r2 == tlen - 63);
    check("read 3 at EOF = 0", r3 == 0);
    check("data read back matches exactly", memcmp(buf, text, (size_t)tlen) == 0);
    check("write on read-only fd -> ERR_BADFD", fs_write(fd, "x", 1) == ERR_BADFD);
    check("close read-only fd", fs_close(fd) == FS_OK);

    // ---- append mode starts at end of file ----
    fd = fs_open("data", FS_MODE_APPEND);
    check("append write 3 bytes", fs_write(fd, "END", 3) == 3);
    check("size grew by 3", fs_dir_entry(idx)->size == tlen + 3);
    check("read on write-only fd -> ERR_BADFD", fs_read(fd, buf, 5) == ERR_BADFD);
    fs_close(fd);

    // ---- FS_MODE_WRITE truncates existing content and guards already-open files ----
    fd = fs_open("data", FS_MODE_READ);
    check("open 'data' read-only while testing write guard", fd >= 0);
    check("FS_MODE_WRITE on already-open file -> ERR_BUSY", fs_open("data", FS_MODE_WRITE) == ERR_BUSY);
    check("existing size preserved after rejected FS_MODE_WRITE", fs_dir_entry(idx)->size == tlen + 3);
    fs_close(fd);

    fd = fs_open("data", FS_MODE_WRITE);
    check("FS_MODE_WRITE on closed multi-block file succeeds", fd >= 0);
    check("FS_MODE_WRITE truncates size to 0 and frees blocks",
          fs_dir_entry(idx)->size == 0 && fs_dir_entry(idx)->first_block == -1);
    check("write 'hi' after truncate", fs_write(fd, "hi", 2) == 2);
    check("new size is 2", fs_dir_entry(idx)->size == 2);
    fs_close(fd);

    fd = fs_open("data", FS_MODE_READ);
    memset(buf, 0, sizeof(buf));
    check("read back truncated file equals 'hi'", fs_read(fd, buf, 16) == 2 && strcmp(buf, "hi") == 0);
    fs_close(fd);

    // ---- delete/rename guard info + fd reuse ----
    check("create 'b'", fs_create("b") == FS_OK);
    int fa = fs_open("data", FS_MODE_RDWR);
    int fb = fs_open("b", FS_MODE_RDWR);
    check("two fds are 0 and 1", fa == 0 && fb == 1);
    check("is_open(b) true", fs_is_open(fs_find("b")));
    fs_close(fa);
    check("is_open(data) false, is_open(b) still true",
          !fs_is_open(idx) && fs_is_open(fs_find("b")));
    check("lowest free fd reused (0)", fs_open("data", FS_MODE_RDWR) == 0);
    fs_files_reset();
    check("reset closes everything", fs_open_count() == 0 && !fs_is_open(fs_find("b")));
    check("is_open(-1) false", !fs_is_open(-1));

    // ---- fill the open-file table ----
    bool all_ok = true;
    for (int i = 0; i < FS_MAX_OPEN; i++) {
        int x = fs_open("data", FS_MODE_READ);   // same file may be opened many times
        if (x != i) all_ok = false;
        if (fs_open_count() != i + 1) all_ok = false;
    }
    check("open FS_MAX_OPEN (16) fds, counts 1..16", all_ok);
    check("17th open -> ERR_BUSY (table full)", fs_open("data", FS_MODE_READ) == ERR_BUSY);
    check("close fd 7", fs_close(7) == FS_OK);
    check("open_count == 15", fs_open_count() == FS_MAX_OPEN - 1);
    check("next open reuses fd 7", fs_open("b", FS_MODE_RDWR) == 7);
    for (int i = 0; i < FS_MAX_OPEN; i++) fs_close(i);
    check("all closed -> open_count 0", fs_open_count() == 0);

    // ---- disk full through fs_write ----
    fs_format();
    fs_files_reset();
    fs_create("big");
    fd = fs_open("big", FS_MODE_RDWR);
    char block[FS_BLOCK_SIZE];
    memset(block, 'A', sizeof(block));
    int total_w = 0;
    for (int i = 0; i < FS_NUM_BLOCKS; i++) total_w += fs_write(fd, block, FS_BLOCK_SIZE);
    check("filled whole disk", total_w == FS_NUM_BLOCKS * FS_BLOCK_SIZE);
    check("write on full disk -> ERR_NOSPACE", fs_write(fd, "x", 1) == ERR_NOSPACE);
    fs_close(fd);

    if (g_fail == 0) printf("\nALL FS_FILES TESTS PASSED\n");
    else             printf("\n%d TEST(S) FAILED\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
