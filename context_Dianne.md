# fs_core - my part (Dianne)

Files: fs_core.h, fs_core.cpp, tests/fs_core_test.cpp

## What I made

This is the "disk" of our file system. It only handles the data: the
blocks, which blocks are free, which block comes next, and the directory.
It has no IPC or shell stuff in it. fs_server and the file commands
just call my functions.

## How it works

I used linked allocation (FAT style). The disk is 128 blocks, 64 bytes each.
I have 4 arrays:

- blocks - the actual data
- used - a true/false list of which blocks are taken (the bitmap)
- next - for each block, which block comes after it (-1 = last block)
- dir - the directory: name, size, first block

A file is a chain of blocks. Example: if "b" is 140 bytes, it needs 3 blocks.
Say they are blocks 2, 3, 7. Then first_block = 2, next[2] = 3, next[3] = 7,
and next[7] = -1. The blocks don't have to be beside each other.

## My functions

- fs_format() - clears everything. Call it once when fs_server starts.
- fs_create(name) - makes an empty file (size 0, no blocks yet).
- fs_delete(name) - frees every block in the chain and clears the directory entry.
  It does NOT check if the file is open, so the open-file part needs to check that first (ERR_BUSY).
- fs_rename(old, new) - only changes the name in the directory.
- fs_find(name) - gives the directory index, or ERR_NOTFOUND.
- fs_read_at(idx, offset, buf, max) - reads bytes, returns how many. It does not add '\0'.
- fs_write_at(idx, offset, data, len) - writes bytes and allocates new blocks when the file grows.
- fs_dir_entry(i), fs_stats(...), fs_block_state(b) - for ls, fsstat and fsmap.

Error codes are the same as in the proposal (ERR_NOTFOUND = -1, ERR_EXISTS = -2, etc).

## Things to know when using it

- File names: 1 to 15 characters, no spaces, or it gives ERR_NAME.
- For fs_write_at, offset has to be from 0 up to the current size. To append, use offset = size.
- If the disk gets full in the middle of a write, it returns how many bytes it did write.
  It only gives ERR_NOSPACE if it couldn't write anything.

## How I tested it

I made tests/fs_core_test.cpp. It has its own main(), so it is not part of the
normal build. To run it:

    g++ -std=c++17 -Wall -Wextra -o fs_test tests/fs_core_test.cpp fs_core.cpp
    ./fs_test

It should end with "ALL TESTS PASSED". It tests create, bad names, writing past
one block (more than 64 bytes), appending, delete freeing blocks, reusing blocks,
rename, directory full (32 files), and disk full.

## Not done

No seek, attributes, or other allocation methods (these are stretch goals).
