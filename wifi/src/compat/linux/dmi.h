/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
#ifndef _LINUX_DMI_H
#define _LINUX_DMI_H

#include "types.h"

struct dmi_system_id {
    int (*callback)(const struct dmi_system_id *d);
    const char *ident;
    struct {
        unsigned char slot;
        const char *substr;
    } matches[4];
    void *driver_data;
};

#define DMI_MATCH(a, b) { 0, (b) }
#define DMI_SYS_VENDOR 0
#define DMI_PRODUCT_NAME 1

static inline int dmi_check_system(const struct dmi_system_id *list)
{
    (void)list;
    return 0;
}

static inline const struct dmi_system_id *dmi_first_match(const struct dmi_system_id *list)
{
    (void)list;
    return NULL;
}

#endif
