#pragma once
#define ATTRIBUTE_PRXPTR
typedef struct { u32 func, rtoc; } opd32;
#define __get_opd32(fn) ((uintptr_t)(fn))
