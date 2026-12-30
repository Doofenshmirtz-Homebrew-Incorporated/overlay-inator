// SPDX-License-Identifier: ISC
#pragma once
#include <switch/types.h>
#include <switch/result.h>

typedef struct Service Service;
typedef struct { void* handle; } Thread;
typedef struct { u32 tag; } Mutex;

#define serviceDispatchIn(s, id, in) ((void)(s), (void)(id), (void)sizeof(in), (Result)0)
#define serviceDispatchOut(s, id, out) ((void)(s), (void)(id), (void)sizeof(out), (Result)0)
#define serviceDispatchInOut(s, id, in, out) \
    ((void)(s), (void)(id), (void)sizeof(in), (void)sizeof(out), (Result)0)
