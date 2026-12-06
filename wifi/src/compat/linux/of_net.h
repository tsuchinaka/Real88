/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
#ifndef _LINUX_OF_NET_H
#define _LINUX_OF_NET_H
#include "of.h"
static inline int of_get_mac_address(struct device_node *np, unsigned char *addr) {
    (void)np; (void)addr; return -1;
}
#endif
