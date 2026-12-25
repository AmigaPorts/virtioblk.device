/* SPDX-License-Identifier: MPL-2.0
 * Split virtqueue handling follows the OASIS Virtio 1.x specification,
 * sections 2.7, 4.1.5 and 5.2.6. The unit's task has one request in flight:
 * a header, a bounce buffer and a status byte in descriptors 0 to 2.
 * Nothing here waits, allocates or depends on the operating system.
 */
#include "hardware.h"
#include "virtio.h"

#define __NOLIBBASE__
#include <proto/pcie.h>

enum {
    PCI_COMMAND = 0x04,
    PCI_COMMAND_MASTER = 0x04,
};

static void putWord(UBYTE* address, UWORD value)
{
    *(volatile UWORD*)address = __builtin_bswap16(value);
}

static void putLong(UBYTE* address, ULONG value)
{
    *(volatile ULONG*)address = __builtin_bswap32(value);
}

static UWORD getWord(const UBYTE* address)
{
    return __builtin_bswap16(*(const volatile UWORD*)address);
}

static ULONG getLong(const UBYTE* address)
{
    return __builtin_bswap32(*(const volatile ULONG*)address);
}

static void writeWord(struct VirtioDisk* disk, ULONG reg, UWORD value)
{
    BlockPci* BLOCK_PCI = disk->pci;

    pci_outw(value, disk->common + reg);
}

static UWORD readWord(struct VirtioDisk* disk, ULONG reg)
{
    BlockPci* BLOCK_PCI = disk->pci;

    return pci_inw(disk->common + reg);
}

static void writeAddress(struct VirtioDisk* disk, ULONG reg, ULONG address)
{
    BlockPci* BLOCK_PCI = disk->pci;

    // 64-bit fields may be written as two 32-bit halves (Virtio 4.1.3.1).
    pci_outl(address, disk->common + reg);
    pci_outl(0, disk->common + reg + 4);
}

static void setDescriptor(struct VirtioDisk* disk, UWORD index, ULONG address, ULONG length, UWORD flags, UWORD next)
{
    UBYTE* descriptor = disk->control + index * VIRTQ_DESC_SIZE;

    putLong(descriptor, address);
    putLong(descriptor + 4, 0);
    putLong(descriptor + 8, length);
    putWord(descriptor + 12, flags);
    putWord(descriptor + 14, next);
}

BOOL startQueue(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;

    writeWord(disk, VIRTIO_COMMON_MSIX_CONFIG, VIRTIO_MSI_NO_VECTOR);

    if (!readWord(disk, VIRTIO_COMMON_NUM_QUEUES)) {
        return FALSE;
    }

    writeWord(disk, VIRTIO_COMMON_QUEUE_SELECT, 0);

    if (readWord(disk, VIRTIO_COMMON_QUEUE_SIZE) < BLOCK_QUEUE_SIZE || readWord(disk, VIRTIO_COMMON_QUEUE_ENABLE)) {
        return FALSE;
    }

    for (ULONG i = 0; i < BLOCK_CONTROL_BYTES; ++i) {
        disk->control[i] = 0;
    }

    disk->avail_index = disk->used_index = 0;
    writeWord(disk, VIRTIO_COMMON_QUEUE_SIZE, BLOCK_QUEUE_SIZE);
    writeAddress(disk, VIRTIO_COMMON_QUEUE_DESC, disk->control_bus);
    writeAddress(disk, VIRTIO_COMMON_QUEUE_DRIVER, disk->control_bus + BLOCK_QUEUE_AVAIL);
    writeAddress(disk, VIRTIO_COMMON_QUEUE_DEVICE, disk->control_bus + BLOCK_QUEUE_USED);

    UWORD vector = disk->msix ? 0 : VIRTIO_MSI_NO_VECTOR;

    writeWord(disk, VIRTIO_COMMON_QUEUE_MSIX_VECTOR, vector);

    if (readWord(disk, VIRTIO_COMMON_QUEUE_MSIX_VECTOR) != vector) {
        return FALSE;
    }

    uint64_t notify = (uint64_t)readWord(disk, VIRTIO_COMMON_QUEUE_NOTIFY_OFF) * disk->notify_multiplier;

    // The 16-bit notify write must stay inside the mapped notification region.
    if (notify > disk->notify_length - 2) {
        return FALSE;
    }

    disk->queue_notify = disk->notify + (ULONG)notify;
    writeWord(disk, VIRTIO_COMMON_QUEUE_ENABLE, 1);
    pci_outb(VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK,
        disk->common + VIRTIO_COMMON_STATUS);

    return !(pci_inb(disk->common + VIRTIO_COMMON_STATUS) & (VIRTIO_STATUS_NEEDS_RESET | VIRTIO_STATUS_FAILED));
}

// A warm CPU reset leaves PCI hardware running. This runs in the rebooting
// task: no signals, timer or allocator. The caller releases the interrupt.
void haltDisk(struct VirtioDisk* disk)
{
    if (!disk->common) {
        return;
    }

    BlockPci* BLOCK_PCI = disk->pci;

    disk->online = FALSE;
    (void)virtioReset(disk);

    // With bus mastering off the device cannot reach memory, even if the reset did not finish.
    pci_write_config_word(PCI_COMMAND, pci_read_config_word(PCI_COMMAND, disk->device) & ~PCI_COMMAND_MASTER,
        disk->device);
}

BOOL queueInterrupt(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;

    if (disk->msix) {
        return disk->online;
    }

    if (!disk->isr) {
        return FALSE;
    }

    // Reading the ISR status acknowledges and deasserts INTx (Virtio 4.1.4.5). Always read
    // it, even while going offline, or a shared level-triggered line stays asserted.
    return (pci_inb(disk->isr) & (VIRTIO_ISR_QUEUE | VIRTIO_ISR_CONFIG)) != 0;
}

BOOL prepareRequest(struct VirtioDisk* disk, enum BlockOperation operation, uint64_t block, ULONG count, ULONG* length)
{
    const struct BlockIdentity* identity = &disk->identity;
    ULONG bytes = 0, type;
    BOOL write = operation == BLOCK_WRITE;
    uint64_t sector = 0;

    switch (operation) {
        case BLOCK_READ:
        case BLOCK_WRITE:
            if (!count || count > identity->max_transfer / identity->sector_bytes ||
                block >= identity->sectors || count > identity->sectors - block) {
                return FALSE;
            }

            type = write ? VIRTIO_BLK_T_OUT : VIRTIO_BLK_T_IN;
            bytes = count * identity->sector_bytes;
            sector = block * (identity->sector_bytes / 512);
            break;
        case BLOCK_FLUSH:
            type = VIRTIO_BLK_T_FLUSH;
            break;
        default:
            type = VIRTIO_BLK_T_GET_ID;
            bytes = VIRTIO_BLK_ID_BYTES;
            break;
    }

    UBYTE* header = disk->control + BLOCK_HEADER;

    putLong(header + VIRTIO_BLK_REQ_TYPE, type);
    putLong(header + 4, 0);
    putLong(header + VIRTIO_BLK_REQ_SECTOR, sector);
    putLong(header + VIRTIO_BLK_REQ_SECTOR + 4, sector >> 32);
    *(volatile UBYTE*)(disk->control + BLOCK_STATUS) = VIRTIO_BLK_S_NONE;
    setDescriptor(disk, 0, disk->control_bus + BLOCK_HEADER, VIRTIO_BLK_REQ_HEADER, VIRTQ_DESC_F_NEXT, bytes ? 1 : 2);

    if (bytes) {
        setDescriptor(disk, 1, disk->buffer_bus, bytes, VIRTQ_DESC_F_NEXT | (write ? 0 : VIRTQ_DESC_F_WRITE), 2);
    }

    setDescriptor(disk, 2, disk->control_bus + BLOCK_STATUS, 1, VIRTQ_DESC_F_WRITE, 0);
    *length = bytes;

    return TRUE;
}

void submitRequest(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;
    UBYTE* avail = disk->control + BLOCK_QUEUE_AVAIL;

    putWord(avail + VIRTQ_AVAIL_RING + (disk->avail_index % BLOCK_QUEUE_SIZE) * 2, 0);
    BLOCK_BARRIER();
    putWord(avail + VIRTQ_AVAIL_IDX, ++disk->avail_index);
    BLOCK_BARRIER();
    pci_outw(0, disk->queue_notify);
}

BOOL requestDone(struct VirtioDisk* disk)
{
    BOOL done = getWord(disk->control + BLOCK_QUEUE_USED + VIRTQ_USED_IDX) != disk->used_index;

    BLOCK_BARRIER();

    return done;
}

enum BlockResult finishRequest(struct VirtioDisk* disk)
{
    const UBYTE* used = disk->control + BLOCK_QUEUE_USED;

    // The queue holds one request, so anything but its completion is a broken device.
    if (getWord(used + VIRTQ_USED_IDX) != (UWORD)(disk->used_index + 1) ||
        getLong(used + VIRTQ_USED_RING + (disk->used_index % BLOCK_QUEUE_SIZE) * VIRTQ_USED_ELEM_SIZE)) {
        return BLOCK_BROKEN;
    }

    ++disk->used_index;

    // The preset status is no valid answer: never report unread bytes from a
    // reused buffer as disk data.
    return *(volatile UBYTE*)(disk->control + BLOCK_STATUS) == VIRTIO_BLK_S_OK ? BLOCK_OK : BLOCK_ERROR;
}
