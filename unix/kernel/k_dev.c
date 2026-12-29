/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The device table: an array and a linear search. There are a handful of
 * devices on a board, so that is all a table has to be; a hash table
 * would be faster and would not teach anything.
 */

#include <inttypes.h>
#include <lib/string.h>

#include <unix/kernel/k_dev.h>

static const struct k_dev *s_devs[K_MAX_DEVS];

bool k_dev_register(const struct k_dev *dev)
{
    if (k_dev_find(dev->name) != NULL) {
        return false;
    }
    for (unsigned i = 0; i < K_MAX_DEVS; i++) {
        if (s_devs[i] == NULL) {
            s_devs[i] = dev;
            return true;
        }
    }
    return false;
}

const struct k_dev *k_dev_find(const char *name)
{
    for (unsigned i = 0; i < K_MAX_DEVS; i++) {
        if (s_devs[i] != NULL && strcmp(s_devs[i]->name, name) == 0) {
            return s_devs[i];
        }
    }
    return NULL;
}

const char *k_dev_name(unsigned index)
{
    if (index >= K_MAX_DEVS || s_devs[index] == NULL) {
        return NULL;
    }
    return s_devs[index]->name;
}
