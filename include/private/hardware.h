/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <exec/interrupts.h>
#include <exec/libraries.h>
#include <exec/tasks.h>
#include <devices/timer.h>
#include <libraries/openpci.h>
#include <stdint.h>
#include "platform.h"

enum {
    VIRTIO_VENDOR = 0x1af4,
    VIRTIO_BLOCK_MODERN = 0x1042,
    VIRTIO_BLOCK_TRANSITIONAL = 0x1001,
    VIRTIO_BAR_COUNT = 6,

    // One request at a time uses three descriptors.
    BLOCK_QUEUE_SIZE = 4,

    // Rings and request share one non-cacheable block, aligned for all rings.
    BLOCK_QUEUE_AVAIL = 128,
    BLOCK_QUEUE_USED = 256,
    BLOCK_HEADER = 512,
    BLOCK_STATUS = 768,
    BLOCK_CONTROL_BYTES = 1024,
    BLOCK_CONTROL_ALIGN = 1024,
};

#define BLOCK_BUFFER_BYTES 131072UL

struct BlockIdentity {
    uint64_t sectors; // In units of sector_bytes.
    ULONG sector_bytes;
    ULONG max_transfer; // Largest request, a multiple of sector_bytes.
    BOOL read_only;
    BOOL flush; // Without this feature a finished write is already durable.
    char serial[21];
};

enum BlockOperation {
    BLOCK_READ,
    BLOCK_WRITE,
    BLOCK_FLUSH,
    BLOCK_IDENTIFY
};

enum BlockResult {
    BLOCK_OK,
    BLOCK_ERROR, // This request failed; the disk stays usable.
    BLOCK_BROKEN // Timed out or nonsense in the ring; reset the device.
};

struct VirtioDisk {
    BlockExec* exec_base;
    BlockPci* pci;
    struct pci_dev* device;
    struct Node owner;
    const char* error;
    struct BlockIdentity identity;

    // PCI transport.
    UBYTE* bars[VIRTIO_BAR_COUNT];
    ULONG bar_sizes[VIRTIO_BAR_COUNT];
    UBYTE* common;
    UBYTE* notify;
    UBYTE* isr;
    UBYTE* config;
    ULONG notify_multiplier, notify_length, config_length;
    ULONG features;
    UWORD saved_command;
    BOOL command_saved;

    // Queue and buffers.
    UBYTE* control_allocation;
    UBYTE* control;
    ULONG control_bus;
    UBYTE* buffer;
    ULONG buffer_bus;
    APTR queue_notify;
    UWORD avail_index, used_index;

    // Completion.
    struct Task* task;
    struct MsgPort* timer_port;
    struct timerequest* timer;
    struct Interrupt interrupt;
    BYTE signal;
    BOOL vectors, server, msix;
    volatile BOOL online;
    BOOL failed; // For good: every later request is refused.
    UBYTE breakdowns; // In a row; see commandDisk().
};

// hardware.c: PCI discovery, feature negotiation and configuration.
BOOL isVirtioBlock(BlockPci* pci, struct pci_dev* device);
BOOL claimVirtio(struct VirtioDisk* disk);
void releaseVirtio(struct VirtioDisk* disk);
BOOL virtioReset(struct VirtioDisk* disk);
BOOL virtioNegotiate(struct VirtioDisk* disk);

// queue.c: one request at a time, without waiting. The caller maintains the
// data buffer's caches between prepareRequest() and submitRequest(), and
// after finishRequest().
BOOL startQueue(struct VirtioDisk* disk);
BOOL queueInterrupt(struct VirtioDisk* disk);
BOOL prepareRequest(struct VirtioDisk* disk, enum BlockOperation operation, uint64_t block, ULONG count, ULONG* length);
void submitRequest(struct VirtioDisk* disk);
BOOL requestDone(struct VirtioDisk* disk);
enum BlockResult finishRequest(struct VirtioDisk* disk);
void haltDisk(struct VirtioDisk* disk);

// transport.c: these belong to the task that called openDisk().
BOOL openDisk(struct VirtioDisk* disk, BlockExec* exec_base, BlockPci* pci, struct pci_dev* device);
BOOL closeDisk(struct VirtioDisk* disk);
void releaseInterrupts(struct VirtioDisk* disk);
LONG commandDisk(struct VirtioDisk* disk, enum BlockOperation operation, uint64_t block, ULONG count);
