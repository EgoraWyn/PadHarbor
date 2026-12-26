#pragma once
#include "../ppu-types.h"
#define SYS_O_RDONLY 0
#define SYS_O_WRONLY 1
#define SYS_O_CREAT 0100
#define SYS_O_TRUNC 01000
s32 sysLv2FsOpen(const char *p, s32 fl, s32 *fd, u32 mode, const void *a, u64 n);
s32 sysLv2FsRead(s32 fd, void *b, u64 n, u64 *done);
s32 sysLv2FsWrite(s32 fd, const void *b, u64 n, u64 *done);
s32 sysLv2FsClose(s32 fd);
s32 sysLv2FsMkdir(const char *p, s32 mode);
s32 sysLv2FsRename(const char *a, const char *b);
s32 sysLv2FsUnlink(const char *p);
s32 sysLv2FsFsync(s32 fd);
