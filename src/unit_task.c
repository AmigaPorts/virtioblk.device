/*
 * Copyright © 2021 Michal Schulz <michal.schulz@gmx.de>
 * Task and boot-node organization based on brcm-sdhc.device.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. https://mozilla.org/MPL/2.0/
 */
#include "virtioblk.h"

#include <exec/errors.h>
#include <libraries/pcitags.h>

#define __NOLIBBASE__
#include <proto/exec.h>
#include <proto/pcie.h>

#ifdef VIRTIOBLK_DEBUG
// Exec's existing debugger output vector, also used by brcm-sdhc.device.
// No UART registers or Emu68-private diagnostic address is accessed here.
static void debugCharacter(UBYTE value)
{
    register ULONG data asm("d0") = value;
    register struct ExecBase* exec_base asm("a6") = *(struct ExecBase**)4;

    __asm__ volatile("jsr -516(a6)" : "+r"(data) : "r"(exec_base) : "d1", "a0", "a1", "cc", "memory");
}

void debugLog(const char* text)
{
    while (*text) {
        debugCharacter(*text++);
    }
}

void debugHex(ULONG value)
{
    for (unsigned i = 0; i < 8; ++i) {
        debugCharacter("0123456789abcdef"[(value >> (28 - 4 * i)) & 15]);
    }
}

#endif

void controllerTask(void)
{
    struct ExecBase* SysBase = *(struct ExecBase**)4;
    struct BlockController* controller = FindTask(NULL)->tc_UserData;

    controller->queue = CreateMsgPort();

    struct Library* PCIEBase = controller->base->pci_base;
    ULONG bus = 0, slot = 0, function = 0;
    struct TagItem attributes[] = {
        {PRM_BusNumber, (ULONG)&bus}, {PRM_SlotNumber, (ULONG)&slot},
        {PRM_FunctionNumber, (ULONG)&function}, {TAG_DONE, 0}};
    debugLog("[virtioblk] Opening disk");

    if (GetBoardAttrsA(controller->board, attributes) == 3) {
        debugLog(" PCI ");
        debugHex(bus);
        debugLog(":");
        debugHex(slot);
        debugLog(".");
        debugHex(function);
    }

    debugLog("\n");

    struct VirtioDisk* disk = &controller->disk;

    if (controller->queue && openDisk(disk, SysBase, PCIEBase, controller->board)) {
        const struct BlockIdentity* identity = &disk->identity;
        struct BlockUnit* unit = &controller->unit;

        unit->controller = controller;
        unit->block_count = identity->sectors;
        Forbid();
        unit->number = controller->base->unit_count++;
        AddTail(&controller->base->units, &unit->node);
        Permit();
        debugLog("[virtioblk] Unit ");
        debugHex(unit->number);
        debugLog(": \"");
        debugLog(identity->serial);
        debugLog("\" sectors ");
        debugHex(identity->sectors >> 32);
        debugHex(identity->sectors);
        debugLog(" bytes/sector ");
        debugHex(identity->sector_bytes);
        debugLog(identity->read_only ? " read-only" : "");
        debugLog(identity->flush ? " flush" : "");
        debugLog(disk->msix ? " MSI-X\n" : " INTx\n");
        mountPartitions(unit);
        findContainerUnits(unit);
    } else {
        debugLog("[virtioblk] Disk unavailable: ");
        debugLog(disk->error ? disk->error : "request queue");
        debugLog("\n");
    }

    Signal(controller->caller, controller->ready_signal);
    controller->caller = NULL;

    if (!controller->queue) {
        RemTask(NULL);
        return;
    }

    for (;;) {
        WaitPort(controller->queue);

        for (;;) {
            Disable();

            struct IOStdReq* request = (void*)GetMsg(controller->queue);

            controller->active = request;
            controller->abort = FALSE;
            Enable();

            if (!request) {
                break;
            }

            performIO(request);
            Disable();

            if (controller->abort) {
                request->io_Error = IOERR_ABORTED;
            }

            controller->active = NULL;
            ReplyMsg(&request->io_Message);
            Enable();
        }
    }
}
