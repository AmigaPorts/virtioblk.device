/* SPDX-License-Identifier: MPL-2.0
 * Register and structure layout from the OASIS Virtio 1.x specification:
 * 2.7 (split virtqueues), 4.1 (virtio over PCI) and 5.2 (block device).
 * Every multi-byte field is little-endian.
 */
#pragma once

enum {
    // struct virtio_pci_cap, relative to the capability in configuration space.
    VIRTIO_CAP_VENDOR = 0x00,
    VIRTIO_CAP_NEXT = 0x01,
    VIRTIO_CAP_TYPE = 0x03,
    VIRTIO_CAP_BAR = 0x04,
    VIRTIO_CAP_OFFSET = 0x08,
    VIRTIO_CAP_LENGTH = 0x0c,
    VIRTIO_CAP_MULTIPLIER = 0x10,

    VIRTIO_CAP_COMMON = 1,
    VIRTIO_CAP_NOTIFY = 2,
    VIRTIO_CAP_ISR = 3,
    VIRTIO_CAP_DEVICE = 4,

    // struct virtio_pci_common_cfg.
    VIRTIO_COMMON_DEVICE_FEATURE_SELECT = 0x00,
    VIRTIO_COMMON_DEVICE_FEATURE = 0x04,
    VIRTIO_COMMON_DRIVER_FEATURE_SELECT = 0x08,
    VIRTIO_COMMON_DRIVER_FEATURE = 0x0c,
    VIRTIO_COMMON_MSIX_CONFIG = 0x10,
    VIRTIO_COMMON_NUM_QUEUES = 0x12,
    VIRTIO_COMMON_STATUS = 0x14,
    VIRTIO_COMMON_CONFIG_GENERATION = 0x15,
    VIRTIO_COMMON_QUEUE_SELECT = 0x16,
    VIRTIO_COMMON_QUEUE_SIZE = 0x18,
    VIRTIO_COMMON_QUEUE_MSIX_VECTOR = 0x1a,
    VIRTIO_COMMON_QUEUE_ENABLE = 0x1c,
    VIRTIO_COMMON_QUEUE_NOTIFY_OFF = 0x1e,
    VIRTIO_COMMON_QUEUE_DESC = 0x20,
    VIRTIO_COMMON_QUEUE_DRIVER = 0x28,
    VIRTIO_COMMON_QUEUE_DEVICE = 0x30,
    VIRTIO_COMMON_SIZE = 0x38,

    VIRTIO_MSI_NO_VECTOR = 0xffff,

    VIRTIO_STATUS_ACKNOWLEDGE = 0x01,
    VIRTIO_STATUS_DRIVER = 0x02,
    VIRTIO_STATUS_DRIVER_OK = 0x04,
    VIRTIO_STATUS_FEATURES_OK = 0x08,
    VIRTIO_STATUS_NEEDS_RESET = 0x40,
    VIRTIO_STATUS_FAILED = 0x80,

    VIRTIO_ISR_QUEUE = 0x01,
    VIRTIO_ISR_CONFIG = 0x02,

    // struct virtio_blk_config.
    VIRTIO_BLK_CONFIG_CAPACITY = 0x00, // Always in units of 512 bytes.
    VIRTIO_BLK_CONFIG_SIZE_MAX = 0x08,
    VIRTIO_BLK_CONFIG_BLK_SIZE = 0x14,

    // struct virtio_blk_req: 16 bytes of header, the data, one byte of status.
    VIRTIO_BLK_REQ_TYPE = 0,
    VIRTIO_BLK_REQ_SECTOR = 8, // Always in units of 512 bytes.
    VIRTIO_BLK_REQ_HEADER = 16,

    VIRTIO_BLK_T_IN = 0,
    VIRTIO_BLK_T_OUT = 1,
    VIRTIO_BLK_T_FLUSH = 4,
    VIRTIO_BLK_T_GET_ID = 8,
    VIRTIO_BLK_ID_BYTES = 20,

    VIRTIO_BLK_S_OK = 0,
    VIRTIO_BLK_S_IOERR = 1,
    VIRTIO_BLK_S_UNSUPP = 2,
    VIRTIO_BLK_S_NONE = 0xff, // Not from the specification: no answer yet.

    // Split virtqueue structures.
    VIRTQ_DESC_SIZE = 16,
    VIRTQ_DESC_F_NEXT = 1,
    VIRTQ_DESC_F_WRITE = 2,
    VIRTQ_AVAIL_IDX = 2,
    VIRTQ_AVAIL_RING = 4,
    VIRTQ_USED_IDX = 2,
    VIRTQ_USED_RING = 4,
    VIRTQ_USED_ELEM_SIZE = 8
};

// Feature bits in the first 32-bit feature word, and VERSION_1 (bit 32) in the second.
#define VIRTIO_BLK_F_SIZE_MAX (1UL << 1)
#define VIRTIO_BLK_F_RO (1UL << 5)
#define VIRTIO_BLK_F_BLK_SIZE (1UL << 6)
#define VIRTIO_BLK_F_FLUSH (1UL << 9)
#define VIRTIO_F_VERSION_1_HIGH (1UL << 0)
