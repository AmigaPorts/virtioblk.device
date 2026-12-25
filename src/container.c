/* SPDX-License-Identifier: MPL-2.0 */
#include "virtioblk.h"
#include "partition.h"

#include <exec/memory.h>

#define __NOLIBBASE__
#include <proto/exec.h>

static bool readSector(void* context, uint64_t block, void* buffer)
{
    struct BlockUnit* unit = context;
    ULONG actual, bytes = unit->controller->disk.identity.sector_bytes;

    return block <= UINT64_MAX / bytes &&
        !transferBlocks(unit, buffer, block * bytes, bytes, FALSE, &actual) && actual == bytes;
}

static bool addUnit(void* context, uint64_t start, uint64_t count)
{
    struct BlockUnit* disk = context;
    struct BlockBase* base = disk->controller->base;
    struct ExecBase* SysBase = base->exec_base;

    // Do not publish two overlapping container aliases from a corrupt table.
    for (struct Node* node = base->units.lh_Head; node->ln_Succ; node = node->ln_Succ) {
        struct BlockUnit* other = (void*)((UBYTE*)node - offsetof(struct BlockUnit, node));

        if (other->controller == disk->controller && other->start_block &&
            start < other->start_block + other->block_count && other->start_block < start + count) {
            return false;
        }
    }

    struct BlockUnit* unit = AllocMem(sizeof(*unit), MEMF_PUBLIC | MEMF_CLEAR);

    if (!unit) {
        return false;
    }

    unit->controller = disk->controller;
    unit->start_block = start;
    unit->block_count = count;
    Forbid();
    unit->number = base->unit_count++;
    AddTail(&base->units, &unit->node);
    Permit();
    debugLog("[virtioblk] Container unit ");
    debugHex(unit->number);
    debugLog(" parent ");
    debugHex(disk->number);
    debugLog(" start ");
    debugHex(start >> 32);
    debugHex(start);
    debugLog(" sectors ");
    debugHex(count >> 32);
    debugHex(count);
    debugLog("\n");
    mountPartitions(unit);

    return true;
}

void findContainerUnits(struct BlockUnit* unit)
{
    struct ExecBase* SysBase = unit->controller->base->exec_base;
    ULONG bytes = unit->controller->disk.identity.sector_bytes;
    UBYTE* buffer = AllocMem(bytes, MEMF_PUBLIC);

    if (!buffer) {
        debugLog("[virtioblk] No memory for container scan\n");
        return;
    }

    struct PartitionDisk disk = {unit->block_count, bytes, buffer, unit, readSector, addUnit};

    if (!findAmigaPartitions(&disk)) {
        debugLog("[virtioblk] Container scan failed\n");
    }

    FreeMem(buffer, bytes);
}
