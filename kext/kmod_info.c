/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
 * kmod_info.c - single kmod_info template compiled per Real88 bundle part.
 */
#include <mach/mach_types.h>

extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);

#ifndef KEXT_ID
#error KEXT_ID must be defined
#endif
#ifndef KEXT_VERSION
#error KEXT_VERSION must be defined
#endif

#define REAL88_KMOD_DECL(id, ver, start, stop) KMOD_EXPLICIT_DECL(id, ver, start, stop)
__attribute__((visibility("default"))) REAL88_KMOD_DECL(KEXT_ID, KEXT_VERSION, _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t  *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
