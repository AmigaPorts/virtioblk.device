/* SPDX-License-Identifier: MPL-2.0
 * Virtio 1.x PCI transport discovery and feature negotiation follow the
 * OASIS Virtio specification, sections 3.1, 4.1 and 5.2.
 */
#include "hardware.h"
#include "virtio.h"

#include <libraries/pcitags.h>
#define __NOLIBBASE__
#include <proto/pcie.h>

enum {
    PCI_COMMAND = 0x04,
    PCI_STATUS = 0x06,
    PCI_SUBSYSTEM = 0x2e,
    PCI_CAPABILITIES = 0x34,
    PCI_STATUS_CAPABILITIES = 0x10,
    PCI_COMMAND_MEMORY = 0x02,
    PCI_CAP_VENDOR = 0x09,
    VIRTIO_SUBSYSTEM_BLOCK = 2,
    RESET_POLLS = 100000
};

BOOL isVirtioBlock(BlockPci* BLOCK_PCI, struct pci_dev* device)
{
    if (!device || device->vendor != VIRTIO_VENDOR) {
        return FALSE;
    }

    if (device->device == VIRTIO_BLOCK_MODERN) {
        return TRUE;
    }

    return device->device == VIRTIO_BLOCK_TRANSITIONAL &&
        pci_read_config_word(PCI_SUBSYSTEM, device) == VIRTIO_SUBSYSTEM_BLOCK;
}

static UBYTE* mapBar(struct VirtioDisk* disk, unsigned bar, ULONG offset, ULONG length)
{
    BlockPci* BLOCK_PCI = disk->pci;

    if (bar >= VIRTIO_BAR_COUNT) {
        return NULL;
    }

    if (!disk->bars[bar]) {
        ULONG address = 0, size = 0, flags = 0;

        // pci_dev.base_size holds the raw BAR sizing mask, so ask for the decoded size instead.
        struct TagItem tags[] = {
            {PRM_MemoryAddr0 + bar, (ULONG)&address},
            {PRM_MemorySize0 + bar, (ULONG)&size},
            {PRM_MemoryFlags0 + bar, (ULONG)&flags},
            {TAG_DONE, 0},
        };

        if (GetBoardAttrsA(disk->device, tags) != 3 || !address || !size || (flags & 1)) {
            return NULL;
        }

#ifdef __amigaos4__
        // The native library already mapped the BAR, including any 64-bit bus address.
        if (size - 1 > ~0UL - address) {
            return NULL;
        }

        disk->bars[bar] = (UBYTE*)address;
#else
        ULONG bus = (ULONG)pci_logic_to_physic_addr((APTR)address, disk->device);

        disk->bars[bar] = bus ? ObtainPCIRegion(disk->device, bus, size) : NULL;
        if (!disk->bars[bar]) {
            return NULL;
        }
#endif

        disk->bar_sizes[bar] = size;
    }

    if (offset > disk->bar_sizes[bar] || length > disk->bar_sizes[bar] - offset) {
        return NULL;
    }

    return disk->bars[bar] + offset;
}

static BOOL findCapabilities(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;
    struct pci_dev* device = disk->device;

    if (!(pci_read_config_word(PCI_STATUS, device) & PCI_STATUS_CAPABILITIES)) {
        return FALSE;
    }

    UBYTE position = pci_read_config_byte(PCI_CAPABILITIES, device) & ~3;

    // Bound the walk so a malformed list cannot loop forever.
    for (unsigned count = 0; position >= 0x40 && count < 48; ++count) {
        UBYTE id = pci_read_config_byte(position + VIRTIO_CAP_VENDOR, device);
        UBYTE next = pci_read_config_byte(position + VIRTIO_CAP_NEXT, device) & ~3;

        if (id == PCI_CAP_VENDOR) {
            UBYTE type = pci_read_config_byte(position + VIRTIO_CAP_TYPE, device);
            UBYTE bar = pci_read_config_byte(position + VIRTIO_CAP_BAR, device);
            ULONG offset = pci_read_config_long(position + VIRTIO_CAP_OFFSET, device);
            ULONG length = pci_read_config_long(position + VIRTIO_CAP_LENGTH, device);

            // The specification lets a device repeat a type; the first one is preferred.
            switch (type) {
                case VIRTIO_CAP_COMMON:
                    if (!disk->common && length >= VIRTIO_COMMON_SIZE) {
                        disk->common = mapBar(disk, bar, offset, length);
                    }
                    break;
                case VIRTIO_CAP_NOTIFY:
                    if (!disk->notify && length >= 2) {
                        disk->notify = mapBar(disk, bar, offset, length);
                        disk->notify_length = length;
                        disk->notify_multiplier = pci_read_config_long(position + VIRTIO_CAP_MULTIPLIER, device);
                    }
                    break;
                case VIRTIO_CAP_ISR:
                    if (!disk->isr && length >= 1) {
                        disk->isr = mapBar(disk, bar, offset, length);
                    }
                    break;
                case VIRTIO_CAP_DEVICE:
                    if (!disk->config && length >= VIRTIO_BLK_CONFIG_CAPACITY + 8) {
                        disk->config = mapBar(disk, bar, offset, length);
                        disk->config_length = length;
                    }
                    break;
                default:
                    break;
            }
        }

        position = next;
    }

    return disk->common && disk->notify && disk->isr && disk->config;
}

static void setStatus(struct VirtioDisk* disk, UBYTE status)
{
    BlockPci* BLOCK_PCI = disk->pci;

    pci_outb(status, disk->common + VIRTIO_COMMON_STATUS);
}

static UBYTE getStatus(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;

    return pci_inb(disk->common + VIRTIO_COMMON_STATUS);
}

BOOL virtioReset(struct VirtioDisk* disk)
{
    setStatus(disk, 0);

    for (unsigned i = 0; i < RESET_POLLS; ++i) {
        if (!getStatus(disk)) {
            return TRUE;
        }
    }

    return FALSE;
}

static ULONG readFeatures(struct VirtioDisk* disk, ULONG select)
{
    BlockPci* BLOCK_PCI = disk->pci;

    pci_outl(select, disk->common + VIRTIO_COMMON_DEVICE_FEATURE_SELECT);

    return pci_inl(disk->common + VIRTIO_COMMON_DEVICE_FEATURE);
}

static void writeFeatures(struct VirtioDisk* disk, ULONG select, ULONG features)
{
    BlockPci* BLOCK_PCI = disk->pci;

    pci_outl(select, disk->common + VIRTIO_COMMON_DRIVER_FEATURE_SELECT);
    pci_outl(features, disk->common + VIRTIO_COMMON_DRIVER_FEATURE);
}

static ULONG readConfig(struct VirtioDisk* disk, ULONG offset)
{
    BlockPci* BLOCK_PCI = disk->pci;

    return pci_inl(disk->config + offset);
}

// Read the disk's size and limits, and refuse what the driver cannot serve.
static BOOL readIdentity(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;
    struct BlockIdentity* identity = &disk->identity;
    uint64_t capacity = 0;
    ULONG sector_bytes = 512, limit = BLOCK_BUFFER_BYTES;
    BOOL stable = FALSE;

    if (((disk->features & VIRTIO_BLK_F_SIZE_MAX) && disk->config_length < VIRTIO_BLK_CONFIG_SIZE_MAX + 4) ||
        ((disk->features & VIRTIO_BLK_F_BLK_SIZE) && disk->config_length < VIRTIO_BLK_CONFIG_BLK_SIZE + 4)) {
        return FALSE;
    }

    // Device configuration may change mid-read; retry until the generation is stable.
    for (unsigned attempt = 0; attempt < 16 && !stable; ++attempt) {
        UBYTE generation = pci_inb(disk->common + VIRTIO_COMMON_CONFIG_GENERATION);

        capacity = readConfig(disk, VIRTIO_BLK_CONFIG_CAPACITY) |
            (uint64_t)readConfig(disk, VIRTIO_BLK_CONFIG_CAPACITY + 4) << 32;

        if (disk->features & VIRTIO_BLK_F_SIZE_MAX) {
            limit = readConfig(disk, VIRTIO_BLK_CONFIG_SIZE_MAX);
        }

        if (disk->features & VIRTIO_BLK_F_BLK_SIZE) {
            sector_bytes = readConfig(disk, VIRTIO_BLK_CONFIG_BLK_SIZE);
        }

        stable = generation == pci_inb(disk->common + VIRTIO_COMMON_CONFIG_GENERATION);
    }

    if (limit > BLOCK_BUFFER_BYTES) {
        limit = BLOCK_BUFFER_BYTES;
    }

    // Byte offsets of the whole disk must fit 64 bits. The power of two is
    // what the partition code and Amiga filesystems expect.
    if (!stable || capacity > UINT64_MAX / 512 || sector_bytes < 512 || (sector_bytes & (sector_bytes - 1)) ||
        sector_bytes > limit || capacity < sector_bytes / 512) {
        return FALSE;
    }

    identity->sectors = capacity / (sector_bytes / 512);
    identity->sector_bytes = sector_bytes;
    identity->max_transfer = limit & ~(sector_bytes - 1);
    identity->read_only = (disk->features & VIRTIO_BLK_F_RO) != 0;
    identity->flush = (disk->features & VIRTIO_BLK_F_FLUSH) != 0;

    return TRUE;
}

BOOL virtioNegotiate(struct VirtioDisk* disk)
{
    if (!virtioReset(disk)) {
        return FALSE;
    }

    setStatus(disk, VIRTIO_STATUS_ACKNOWLEDGE);
    setStatus(disk, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

    if (!(readFeatures(disk, 1) & VIRTIO_F_VERSION_1_HIGH)) {
        setStatus(disk, VIRTIO_STATUS_FAILED);
        return FALSE;
    }

    disk->features = readFeatures(disk, 0) &
        (VIRTIO_BLK_F_SIZE_MAX | VIRTIO_BLK_F_RO | VIRTIO_BLK_F_BLK_SIZE | VIRTIO_BLK_F_FLUSH);
    writeFeatures(disk, 0, disk->features);
    writeFeatures(disk, 1, VIRTIO_F_VERSION_1_HIGH);
    setStatus(disk, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK);

    if (!(getStatus(disk) & VIRTIO_STATUS_FEATURES_OK) || !readIdentity(disk)) {
        setStatus(disk, VIRTIO_STATUS_FAILED);
        return FALSE;
    }

    return TRUE;
}

BOOL claimVirtio(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;
    struct pci_dev* device = disk->device;

    disk->owner.ln_Name = (char*)"virtioblk.device";

    struct TagItem owner[] = {
        {PRM_BoardOwner, (ULONG)&disk->owner},
        {TAG_DONE, 0},
    };

    if (!SetBoardAttrsA(device, owner)) {
        return FALSE;
    }

    disk->saved_command = pci_read_config_word(PCI_COMMAND, device);
    disk->command_saved = TRUE;
    pci_write_config_word(PCI_COMMAND, disk->saved_command | PCI_COMMAND_MEMORY, device);

    return findCapabilities(disk);
}

// The device must be reset, or never have been started.
void releaseVirtio(struct VirtioDisk* disk)
{
    BlockPci* BLOCK_PCI = disk->pci;

    if (!disk->command_saved) {
        return;
    }

    pci_write_config_word(PCI_COMMAND, disk->saved_command, disk->device);
    disk->command_saved = FALSE;
    disk->common = disk->notify = disk->isr = disk->config = NULL;

    for (unsigned i = 0; i < VIRTIO_BAR_COUNT; ++i) {
#ifndef __amigaos4__
        if (disk->bars[i]) {
            ReleasePCIRegion(disk->device, disk->bars[i]);
        }
#endif

        disk->bars[i] = NULL;
    }

    struct TagItem owner[] = {
        {PRM_BoardOwner, 0},
        {TAG_DONE, 0},
    };

    SetBoardAttrsA(disk->device, owner);
}
