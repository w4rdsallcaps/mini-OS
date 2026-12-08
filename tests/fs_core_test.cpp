// tests/fs_core_test.cpp - standalone test for fs_core.
// Build from the project folder:  g++ -std=c++17 -Wall -Wextra -o fs_test tests/fs_core_test.cpp fs_core.cpp
#include <cstdio>
#include <cstring>
#include "../fs_core.h"

static int g_fail = 0;

// Print PASS/FAIL for one check.
static void check(const char* what, bool ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) g_fail++;
}

// Count used blocks.
static int used() { int f, u, t; fs_stats(&f, &u, &t); return u; }

int main() {
    fs_format();
    check("format: 0 blocks used", used() == 0);

    // create / exists / bad name
    check("create a", fs_create("a") == FS_OK);
    check("create a again -> ERR_EXISTS", fs_create("a") == ERR_EXISTS);
    check("create empty name -> ERR_NAME", fs_create("") == ERR_NAME);
    check("create name with space -> ERR_NAME", fs_create("a b") == ERR_NAME);
    check("create 16-char name -> ERR_NAME", fs_create("abcdefghijklmnop") == ERR_NAME);
    check("empty file uses 0 blocks", used() == 0);

    // small write + read
    int a = fs_find("a");
    check("find a", a >= 0);
    check("write 'hello' = 5 bytes", fs_write_at(a, 0, "hello", 5) == 5);
    check("size is 5, 1 block used", fs_dir_entry(a)->size == 5 && used() == 1);
    char buf[200];
    memset(buf, 0, sizeof(buf));
    check("read 5 bytes", fs_read_at(a, 0, buf, 100) == 5 && strcmp(buf, "hello") == 0);

    // write across a block boundary: 100 bytes = 2 blocks
    char big[100];
    for (int i = 0; i < 100; i++) big[i] = (char)('A' + (i % 26));
    fs_create("b");
    int b = fs_find("b");
    check("write 100 bytes to b", fs_write_at(b, 0, big, 100) == 100);
    check("b uses 2 blocks (total 3)", used() == 3);
    memset(buf, 0, sizeof(buf));
    check("read 100 bytes back, same data", fs_read_at(b, 0, buf, 200) == 100 && memcmp(buf, big, 100) == 0);

    // append (grow past 128 -> 3 blocks)
    check("append 40 bytes at offset 100", fs_write_at(b, 100, big, 40) == 40);
    check("b size is 140, total 4 blocks", fs_dir_entry(b)->size == 140 && used() == 4);

    // delete frees the whole chain, and blocks get reused
    check("delete b", fs_delete("b") == FS_OK);
    check("after delete only 1 block used", used() == 1);
    check("b is gone", fs_find("b") == ERR_NOTFOUND);
    fs_create("c");
    fs_write_at(fs_find("c"), 0, "x", 1);
    check("new file reuses a freed block (block 1)", fs_block_state(1) == '#');

    // rename
    check("rename a -> z", fs_rename("a", "z") == FS_OK);
    check("a gone, z there", fs_find("a") == ERR_NOTFOUND && fs_find("z") >= 0);
    check("rename to existing name -> ERR_EXISTS", fs_rename("z", "c") == ERR_EXISTS);
    check("rename missing -> ERR_NOTFOUND", fs_rename("nope", "q") == ERR_NOTFOUND);
    memset(buf, 0, sizeof(buf));
    fs_read_at(fs_find("z"), 0, buf, 100);
    check("data survives rename", strcmp(buf, "hello") == 0);

    // directory full
    fs_format();
    char nm[16];
    int ok = 0;
    for (int i = 0; i < FS_MAX_FILES; i++) { snprintf(nm, sizeof(nm), "f%d", i); if (fs_create(nm) == FS_OK) ok++; }
    check("32 files fit", ok == FS_MAX_FILES);
    check("33rd -> ERR_DIRFULL", fs_create("extra") == ERR_DIRFULL);

    // disk full: one big file fills all 128 blocks
    fs_format();
    fs_create("fat");
    static char chunk[FS_NUM_BLOCKS * FS_BLOCK_SIZE + 100];
    memset(chunk, 'q', sizeof(chunk));
    int w = fs_write_at(fs_find("fat"), 0, chunk, (int)sizeof(chunk));
    check("disk full: wrote 8192 bytes (partial)", w == FS_NUM_BLOCKS * FS_BLOCK_SIZE);
    check("all 128 blocks used", used() == FS_NUM_BLOCKS);
    fs_create("more");
    check("write to full disk -> ERR_NOSPACE", fs_write_at(fs_find("more"), 0, "x", 1) == ERR_NOSPACE);
    fs_delete("fat");
    check("delete big file frees everything", used() == 0);

    // truncate frees chain and resets size while keeping directory entry
    fs_create("trunc");
    int tr = fs_find("trunc");
    check("write 100 bytes before truncate", fs_write_at(tr, 0, big, 100) == 100 && used() == 2);
    check("truncate valid file -> FS_OK", fs_truncate(tr) == FS_OK);
    check("truncate frees blocks and resets size",
          used() == 0 && fs_dir_entry(tr)->size == 0 && fs_dir_entry(tr)->first_block == -1);
    check("truncated file remains writable", fs_write_at(tr, 0, "ok", 2) == 2 && fs_dir_entry(tr)->size == 2);
    check("truncate invalid index -> ERR_NOTFOUND", fs_truncate(-1) == ERR_NOTFOUND);

    printf("\n%s (%d failed)\n", g_fail == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED", g_fail);
    return g_fail == 0 ? 0 : 1;
}
