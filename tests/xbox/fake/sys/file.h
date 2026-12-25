#pragma once
#include "../ppu-types.h"
#define SYS_O_RDONLY 0
s32 sysLv2FsOpen(const char *p, s32 fl, s32 *fd, u32 mode, const void *a, u64 n);
s32 sysLv2FsRead(s32 fd, void *b, u64 n, u64 *done);
s32 sysLv2FsClose(s32 fd);
