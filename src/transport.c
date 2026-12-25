/* SPDX-License-Identifier: MPL-2.0
 * AmigaOS 3 half of the transport: DMA memory, interrupts, deadlines and
 * waiting. The unit's task owns everything here.
 */
#include "hardware.h"
#include "virtio.h"

#include <devices/trackdisk.h>
#include <exec/errors.h>
#include <exec/memory.h>
#include <libraries/pci_constants.h>

#define __NOLIBBASE__
#include <proto/exec.h>
#include <proto/pcie.h>

enum {
    COMMAND_SECONDS = 30,
    FLUSH_SECONDS = 120,
};

static ULONG interruptServer(ULONG irq asm("d0"), struct VirtioDisk* disk asm("a1"), struct ExecBase* SysBase asm("a6"))
{
    (void)irq;

    if (!queueInterrupt(disk)) {
        return 0;
    }

    Signal(disk->task, 1UL << disk->signal);

    return 1;
}

// Bus address of a buffer the device sees as one contiguous block, or 0.
static ULONG busAddress(struct VirtioDisk* disk, UBYTE* memory, ULONG size)
{
    struct Library* PCIEBase = disk->pci;
    ULONG first = (ULONG)pci_logic_to_physic_addr(memory, disk->device);
    ULONG last = (ULONG)pci_logic_to_physic_addr(memory + size - 1, disk->device);

    return first && last > first && last - first == size - 1 ? first : 0;
}

static BOOL allocateBuffers(struct VirtioDisk* disk)
{
    struct Library* PCIEBase = disk->pci;
    ULONG size = BLOCK_CONTROL_BYTES + BLOCK_CONTROL_ALIGN;

    disk->control_allocation = AllocateDMAMemoryForBoard(disk->device, size, MEM_NONCACHEABLE);

    if (!disk->control_allocation) {
        return FALSE;
    }

    ULONG bus = busAddress(disk, disk->control_allocation, size);

    if (!bus) {
        return FALSE;
    }

    ULONG adjustment = (0UL - bus) & (BLOCK_CONTROL_ALIGN - 1);

    disk->control = disk->control_allocation + adjustment;
    disk->control_bus = bus + adjustment;
    disk->buffer = AllocateDMAMemoryForBoard(disk->device, BLOCK_BUFFER_BYTES, 0);

    if (!disk->buffer) {
        return FALSE;
    }

    disk->buffer_bus = busAddress(disk, disk->buffer, BLOCK_BUFFER_BYTES);

    return disk->buffer_bus != 0;
}

// A message interrupt left enabled over a warm reset looks to pcie.library
// like one that another driver uses, and the next boot would not get any.
void releaseInterrupts(struct VirtioDisk* disk)
{
    struct Library* PCIEBase = disk->pci;

    if (disk->server) {
        RemIntVectorServer(disk->device, 0, &disk->interrupt);
        disk->server = FALSE;
    }

    if (disk->vectors) {
        FreeIntVectors(disk->device);
        disk->vectors = FALSE;
    }
}

BOOL closeDisk(struct VirtioDisk* disk)
{
    struct ExecBase* SysBase = disk->exec_base;
    struct Library* PCIEBase = disk->pci;

    disk->online = FALSE;

    // After a completed reset the device no longer accesses memory (Virtio 2.4.1). If it does
    // not complete, keep everything: freeing live DMA memory would let it write into Exec's.
    if (disk->common && !virtioReset(disk)) {
        return FALSE;
    }

    releaseInterrupts(disk);

    if (disk->buffer) {
        ReleaseDMAMemoryForBoard(disk->device, disk->buffer, BLOCK_BUFFER_BYTES);
        disk->buffer = NULL;
    }

    if (disk->control_allocation) {
        ReleaseDMAMemoryForBoard(disk->device, disk->control_allocation, BLOCK_CONTROL_BYTES + BLOCK_CONTROL_ALIGN);
        disk->control_allocation = disk->control = NULL;
    }

    releaseVirtio(disk);

    if (disk->signal >= 0) {
        FreeSignal(disk->signal);
        disk->signal = -1;
    }

    if (disk->timer) {
        if (disk->timer->tr_node.io_Device) {
            CloseDevice(&disk->timer->tr_node);
        }

        DeleteIORequest(&disk->timer->tr_node);
        disk->timer = NULL;
    }

    if (disk->timer_port) {
        DeleteMsgPort(disk->timer_port);
        disk->timer_port = NULL;
    }

    return TRUE;
}

BOOL openDisk(struct VirtioDisk* disk, struct ExecBase* exec_base, struct Library* pci, struct pci_dev* device)
{
    struct ExecBase* SysBase = exec_base;
    struct Library* PCIEBase = pci;

    disk->exec_base = exec_base;
    disk->pci = pci;
    disk->device = device;
    disk->task = FindTask(NULL);
    disk->signal = -1;
    disk->error = "timer.device";
    disk->timer_port = CreateMsgPort();

    if (!disk->timer_port) {
        goto fail;
    }

    disk->timer = (void*)CreateIORequest(disk->timer_port, sizeof(struct timerequest));

    if (!disk->timer) {
        goto fail;
    }

    if (OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, &disk->timer->tr_node, 0)) {
        disk->timer->tr_node.io_Device = NULL;
        goto fail;
    }

    disk->error = "completion signal";
    disk->signal = AllocSignal(-1);

    if (disk->signal < 0) {
        goto fail;
    }

    disk->error = "PCI ownership or virtio 1.x capabilities";

    if (!claimVirtio(disk)) {
        goto fail;
    }

    disk->error = "features or disk geometry";

    if (!virtioNegotiate(disk)) {
        goto fail;
    }

    disk->error = "DMA memory";

    if (!allocateBuffers(disk)) {
        goto fail;
    }

    disk->error = "PCI interrupt";

    if (AllocIntVectors(device, 1, 1, PCI_IRQ_MSIX | PCI_IRQ_INTX) != 1) {
        goto fail;
    }

    disk->vectors = TRUE;
    disk->msix = GetIntVectorType(device) == PCI_IRQ_MSIX;
    disk->interrupt.is_Node.ln_Type = NT_INTERRUPT;
    disk->interrupt.is_Node.ln_Name = disk->owner.ln_Name;
    disk->interrupt.is_Data = disk;
    disk->interrupt.is_Code = (APTR)interruptServer;

    if (AddIntVectorServer(device, 0, &disk->interrupt) != PCIE_OK) {
        goto fail;
    }

    disk->server = TRUE;
    disk->error = "PCI bus mastering";

    if (!pci_set_master(device)) {
        goto fail;
    }

    disk->error = "request queue";

    if (!startQueue(disk)) {
        goto fail;
    }

    disk->online = TRUE;

    // Optional: a device without an id string answers "unsupported".
    if (!commandDisk(disk, BLOCK_IDENTIFY, 0, 0)) {
        for (unsigned i = 0; i < VIRTIO_BLK_ID_BYTES && disk->buffer[i]; ++i) {
            UBYTE character = disk->buffer[i];

            disk->identity.serial[i] = character >= ' ' && character < 127 ? character : '?';
        }
    }

    if (disk->failed) {
        disk->error = "no answer to the first request";
        goto fail;
    }

    disk->error = NULL;

    return TRUE;
fail:
    closeDisk(disk);

    return FALSE;
}

static void restartDisk(struct VirtioDisk* disk)
{
    struct BlockIdentity before = disk->identity;

    if (!virtioNegotiate(disk) || disk->identity.sectors != before.sectors ||
        disk->identity.sector_bytes != before.sector_bytes || disk->identity.max_transfer != before.max_transfer ||
        !startQueue(disk)) {
        (void)virtioReset(disk);
        return;
    }

    disk->failed = FALSE;
    disk->online = TRUE;
}

LONG commandDisk(struct VirtioDisk* disk, enum BlockOperation operation, uint64_t block, ULONG count)
{
    struct ExecBase* SysBase = disk->exec_base;
    ULONG bytes;

    if (disk->failed || !disk->online || FindTask(NULL) != disk->task) {
        return TDERR_NotSpecified;
    }

    if (!prepareRequest(disk, operation, block, count, &bytes)) {
        return TDERR_SeekError;
    }

    ULONG length = bytes, cache_flags = operation == BLOCK_WRITE ? DMA_ReadFromRAM : 0;

    if (bytes) {
        CachePreDMA(disk->buffer, &length, cache_flags);

        if (length != bytes) {
            CachePostDMA(disk->buffer, &length, cache_flags);

            return TDERR_NotSpecified;
        }
    }

    struct timerequest* timer = disk->timer;

    timer->tr_node.io_Command = TR_ADDREQUEST;
    timer->tr_time.tv_secs = operation == BLOCK_FLUSH ? FLUSH_SECONDS : COMMAND_SECONDS;
    timer->tr_time.tv_micro = 0;
    SendIO(&timer->tr_node);
    SetSignal(0, 1UL << disk->signal);
    submitRequest(disk);

    while (!requestDone(disk) && !CheckIO(&timer->tr_node)) {
        Wait((1UL << disk->signal) | (1UL << disk->timer_port->mp_SigBit));
    }

    if (!CheckIO(&timer->tr_node)) {
        AbortIO(&timer->tr_node);
    }

    WaitIO(&timer->tr_node);

    enum BlockResult result = finishRequest(disk);

    if (result == BLOCK_BROKEN) {
        disk->failed = TRUE;
        disk->online = FALSE;

        // Never return or reuse a data buffer while DMA may still be running.
        // On a failed reset, retain the buffer and prevent all later I/O.
        if (!virtioReset(disk)) {
            return TDERR_NotSpecified;
        }

        // The device answered the reset, so start it again for the next request. The
        // one that failed is not repeated: the file system has to know about it.
        // A device that breaks down twice in a row, or while it is opened, is given up:
        // reading its partitions would otherwise hold up the boot for minutes.
        if (++disk->breakdowns < 2 && !disk->error) {
            restartDisk(disk);
        }
    } else {
        disk->breakdowns = 0;
    }

    if (bytes) {
        CachePostDMA(disk->buffer, &length, cache_flags);
    }

    // An error of one request leaves the disk usable.
    return result == BLOCK_OK ? 0 : TDERR_NotSpecified;
}
