/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <exec/errors.h>
#include <devices/trackdisk.h>
#include "virtioblk.h"

#define __NOLIBBASE__
#include <proto/exec.h>

static inline const struct BlockIdentity* diskIdentity(const struct BlockUnit* unit)
{
    return &unit->controller->disk.identity;
}

static inline LONG flushDisk(struct BlockUnit* unit)
{
    return diskIdentity(unit)->flush ? commandDisk(&unit->controller->disk, BLOCK_FLUSH, 0, 0) : 0;
}
