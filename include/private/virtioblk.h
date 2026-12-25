/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <stddef.h>
#include <exec/devices.h>
#include <exec/io.h>
#include <libraries/configvars.h>
#include "hardware.h"

struct BlockBase;
struct BlockController;
struct BlockUnit {
    struct Unit unit;
    struct Node node;
    struct BlockController* controller;
    ULONG number;
    uint64_t start_block, block_count;
    UBYTE sense[18];
};

struct BlockController {
    struct Node node;
    struct BlockBase* base;
    struct VirtioDisk disk;
    struct pci_dev* board;
    struct Task task;
    UBYTE stack[16384];
    struct MsgPort* queue;
    struct IOStdReq* active;
    BOOL abort;
    struct Task* caller;
    ULONG ready_signal;
    struct BlockUnit unit;
};

struct BlockBase {
    struct Device device;
    BlockExec* exec_base;
    BlockPci* pci_base;
    struct ConfigDev* config;
    struct List controllers, units;
    ULONG unit_count;
    APTR previous_cold_reboot;
};

extern const char deviceName[];
extern const char deviceId[];
extern const APTR deviceVectors[];
APTR deviceInit(ULONG seglist BLOCK_REG("a0"), BlockExec* exec_base BLOCK_REG("a6"));
void beginIO(struct IOStdReq* request BLOCK_REG("a1"), struct BlockBase* base BLOCK_REG("a6"));
LONG abortIO(struct IOStdReq* request BLOCK_REG("a1"), struct BlockBase* base BLOCK_REG("a6"));
void controllerTask(void);
void performIO(struct IOStdReq* request);
void performScsi(struct IOStdReq* request);
LONG transferBlocks(struct BlockUnit* unit, APTR data, uint64_t offset, ULONG length, BOOL write, ULONG* actual);
void mountPartitions(struct BlockUnit* unit);
void findContainerUnits(struct BlockUnit* unit);
#ifdef VIRTIOBLK_DEBUG
void debugLog(const char* text);
void debugHex(ULONG value);
#else
static inline void debugLog(const char* text)
{
    (void)text;
}

static inline void debugHex(ULONG value)
{
    (void)value;
}
#endif
static inline void initializeList(struct List* list)
{
    list->lh_Head = (struct Node*)&list->lh_Tail;
    list->lh_Tail = NULL;
    list->lh_TailPred = (struct Node*)&list->lh_Head;
}
