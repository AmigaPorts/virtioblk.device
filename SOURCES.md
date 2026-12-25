# Sources

The device, unit, SCSI-direct, partition and RDB code is adapted from
[sata.device](https://github.com/AmigaPorts/sata.device) at `4a63a7a` (MPL-2.0). Its device
and RDB integration derive from Michal Schulz's
[brcm-sdhc.device](https://github.com/michalsc/brcm-sdhc.device/tree/0ad06bc4559ed6f2986b2d77f14afc8941aba3ad).

PCI discovery, feature negotiation and the ring helpers are adapted from
[virtionet.device](https://github.com/AmigaPorts/virtionet.device) at `e9acaeb` (MPL-2.0).

Register layouts and the block device follow the OASIS
[Virtio 1.x specification](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html).
