#pragma once
#include "ppu-types.h"
u64 k_peek(u64 a); void k_poke(u64 a, u64 v); s32 k_call(int n, u64 a, u64 b, u64 c, u64 d);
#define lv2syscall1(n, a)          u64 rr_ = (n) == 6 ? k_peek(a) : 0
#define FAKE_LV2 1
#define lv2syscall2(n, a, v)       do { if ((n) == 7) k_poke(a, v); } while (0)
#define lv2syscall4(n, a, b, c, d) s32 rr_ = k_call(n, a, b, c, d)
#define return_to_user_prog(t)     return (t)rr_
