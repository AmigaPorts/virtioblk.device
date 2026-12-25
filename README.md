# virtioblk.device

A disk driver for virtio-blk PCI devices (`1af4:1042`, or the transitional
`1af4:1001`) on AmigaOS 3.x. It uses `pcie.library` for PCI resources, DMA and
interrupts. Virtio disks exist only in virtual machines: the driver is made for
[m68k-machine](https://github.com/sidick/m68k-machine) in QEMU, and for other
AmigaOS systems that run in one and have a `pcie.library`. It is of no use on a
PiStorm or a real PC.

Every disk is a unit, with RDB boot support, trackdisk/TD64/NSD I/O and
SCSI-direct commands. Amiga containers in primary MBR (`0x76`) or GPT
(`3F82EEBC-87C9-4097-8165-89D6540557C0`) partitions appear as additional units;
the whole disk remains accessible. Read-only disks report themselves as write
protected.

In QEMU, add for example
`-drive file=amiga.hdf,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0`.
The driver needs the virtio 1.x (modern) interface. It has one request in flight
per disk, of up to 128 KB, through a buffer of its own. Discard, resizing and
hotplug are not supported.

## Building

Requires CMake, Git, `xxd`, and an `m68k-amigaos` cross-toolchain with AmigaOS
headers and `sfdc`. From a configured cross-toolchain environment:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    -DM68K_CPU=custom -DM68K_FPU=custom -DM68K_CRT=custom
cmake --build build --parallel
```

`-DVIRTIOBLK_DEBUG=ON` logs units and boot nodes to Exec's raw serial output.
Without a serial port behind that, as on Emu68's PC version, such a build hangs.
Outputs are `build/virtioblk.device` and `build/virtioblk.device.h` for ROM
embedding. The driver must start before DOS to boot from its disks. Runtime
requires `pcie.library` 2.0 or later. Use `HDToolBox virtioblk.device` to
inspect disks.

There is no AmigaOS 4 driver. The code it could share (PCI and virtio, the request
ring, disk and SCSI commands, partition parsing) has no AmigaOS 3 code in it, and
builds as a library with the `ppc-amigaos` toolchain. Missing are the resident,
DMA memory, waiting for requests, and mounting.

## Testing

Tested with m68k-machine's UEFI board and its `pcie.library`, in QEMU, on x86 (MSI-X
and INTx) and ARM (INTx):

- Kickstart 3.2 boots from a virtio disk with the driver in ROM, writes to it, resets
  and boots again.
- A blank disk partitioned with AmiPart (FFS and PFS3) mounts by itself after a reset.
- File trees copied by the Amiga are the same when read by the host.
- `BlockTest`, from this repository, on disks with 512 and 4096 byte sectors, a
  read-only one and one with a bad sector. `BlockTest DEVICE UNIT write` overwrites
  1 MB in the middle of the disk.
- [devsoak](https://github.com/sidick/devsoak) with SCSI tests and no quirks: up to a minute
  on both sector sizes, and an earlier build for ten minutes on x86 with 512 byte sectors.
- A disk that does not answer: the request fails after 30 seconds, the device is started
  again, and later requests work. After two such failures in a row the disk is given up.

On Emu68's PC version (x86ume `4d5fc1b`) in QEMU, loaded from `DEVS:`, `BlockTest` passes on
all but the bad sector, which was not tried. devsoak hangs that system within seconds, but
does so with its `sata.device` as well, so nothing is known there about longer use.

Not tested with another hypervisor.

## Possible improvements

- Polling for a short time before waiting for the interrupt, as an option. In one
  test (m68k-machine on ARM) 32 KB reads went from 60 to 93 MB/s and small reads
  from 2.0 to 2.9 MB/s, but the driver then uses all the CPU time there is.
- Transfers straight to the caller's memory, and more than one request in flight.

## Development

Written with the help of Claude (Anthropic), which adapted the code and ran the
tests above.

## License

[Mozilla Public License 2.0](LICENSE). See [sources](SOURCES.md).
