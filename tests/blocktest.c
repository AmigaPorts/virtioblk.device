/* SPDX-License-Identifier: MPL-2.0
 * BlockTest DEVICE UNIT [write] [ro] [bad SECTOR]: exercises a disk device below
 * the file system. "write" OVERWRITES the disk from its middle on, 1 MB of it.
 * "ro" expects a write-protected disk; "bad" expects that sector to fail and its
 * neighbours to work. Prints one line per check, and returns 20 if any failed.
 */
#include <exec/errors.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <devices/newstyle.h>
#include <devices/scsidisk.h>
#include <devices/trackdisk.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef TD_READ64
#define TD_READ64 24
#define TD_WRITE64 25
#endif

enum { AREA = 1024 * 1024 };

static struct IOStdReq* io;
static struct SCSICmd scsi;
static UBYTE sense[32];
static ULONG sector_bytes, sectors;
static LONG failures;

static void check(const char* name, LONG got, LONG expected)
{
    LONG values[] = {(LONG)name, got, expected, (LONG)(got == expected ? "ok" : "FAILED")};

    VPrintf("%-34s %8ld, expected %8ld: %s\n", values);
    failures += got != expected;
}

static LONG transfer(UWORD command, ULONG sector, ULONG length, APTR data)
{
    uint64_t offset = (uint64_t)sector * sector_bytes;

    // CMD_READ and CMD_WRITE have 32-bit offsets, and would reach the wrong place.
    if (offset >> 32) {
        command = command == CMD_READ ? TD_READ64 : command == CMD_WRITE ? TD_WRITE64 : command;
    }

    io->io_Command = command;
    io->io_Data = data;
    io->io_Length = length;
    io->io_Offset = offset;
    io->io_Actual = offset >> 32;

    return DoIO((struct IORequest*)io);
}

static LONG command(const UBYTE* cdb, ULONG length, APTR data, ULONG bytes, UBYTE direction)
{
    memset(sense, 0, sizeof(sense));
    memset(&scsi, 0, sizeof(scsi));
    scsi.scsi_Command = (UBYTE*)cdb;
    scsi.scsi_CmdLength = length;
    scsi.scsi_Data = data;
    scsi.scsi_Length = bytes;
    scsi.scsi_Flags = direction | SCSIF_AUTOSENSE;
    scsi.scsi_SenseData = sense;
    scsi.scsi_SenseLength = sizeof(sense);
    io->io_Command = HD_SCSICMD;
    io->io_Data = &scsi;
    io->io_Length = sizeof(scsi);

    return DoIO((struct IORequest*)io);
}

// Every long names its place on the disk, so data at a wrong place shows.
static void fill(ULONG* data, ULONG sector, ULONG bytes)
{
    for (ULONG i = 0; i < bytes / 4; ++i) {
        data[i] = (sector + i / (sector_bytes / 4)) * 0x9e3779b1UL ^ i % (sector_bytes / 4);
    }
}

static void testWrites(UBYTE* first, UBYTE* second)
{
    ULONG middle = sectors / 2, count = AREA / sector_bytes;

    // More than the driver's buffer, then an unaligned address, then single sectors.
    fill((ULONG*)first, middle, AREA);
    check("write 1 MB", transfer(CMD_WRITE, middle, AREA, first), 0);
    check("  bytes", io->io_Actual, AREA);
    memset(second, 0, AREA);
    check("read it back with TD_READ64", transfer(TD_READ64, middle, AREA, second), 0);
    check("  differs", memcmp(first, second, AREA) != 0, 0);
    memset(second, 0, AREA);
    check("read to an odd address", transfer(CMD_READ, middle, AREA - sector_bytes, second + 1), 0);
    check("  differs", memcmp(first, second + 1, AREA - sector_bytes) != 0, 0);
    memset(second, 0, AREA);

    LONG errors = 0;

    for (ULONG i = 0; i < count && i < 256; ++i) {
        errors += transfer(CMD_READ, middle + i, sector_bytes, second + i * sector_bytes) != 0;
    }

    check("single sectors, errors", errors, 0);
    check("  differs", memcmp(first, second, (count < 256 ? count : 256) * sector_bytes) != 0, 0);

    // One sector changes, its neighbours do not.
    memset(second, 0x5a, sector_bytes);
    check("write one sector", transfer(TD_WRITE64, middle + 1, sector_bytes, second), 0);
    memcpy(first + sector_bytes, second, sector_bytes);
    transfer(CMD_READ, middle, 4 * sector_bytes, second);
    check("  and only that one, differs", memcmp(first, second, 4 * sector_bytes) != 0, 0);
    io->io_Command = CMD_UPDATE;
    check("flush", DoIO((struct IORequest*)io), 0);

    UBYTE cdb[10] = {0x2a, 8, middle >> 24, middle >> 16, middle >> 8, middle, 0, 0, 2, 0};

    fill((ULONG*)first, middle + 77, 2 * sector_bytes);
    check("SCSI write(10) with FUA", command(cdb, 10, first, 2 * sector_bytes, SCSIF_WRITE), 0);
    cdb[0] = 0x28;
    cdb[1] = 0;
    memset(second, 0, 2 * sector_bytes);
    check("SCSI read(10)", command(cdb, 10, second, 2 * sector_bytes, SCSIF_READ), 0);
    check("  differs", memcmp(first, second, 2 * sector_bytes) != 0, 0);

    // The last sector is there, and what is past it is not.
    check("read the last sector", transfer(CMD_READ, sectors - 1, sector_bytes, second), 0);
}

static void testLimits(UBYTE* data)
{
    check("read past the end", transfer(TD_READ64, sectors, sector_bytes, data), TDERR_SeekError);
    check("read across the end", transfer(TD_READ64, sectors - 1, 2 * sector_bytes, data), TDERR_SeekError);
    check("read half a sector", transfer(CMD_READ, 0, sector_bytes / 2, data), IOERR_BADLENGTH);
    check("read nothing", transfer(CMD_READ, 0, 0, data), 0);
    io->io_Command = 0x7123;
    check("unknown command", DoIO((struct IORequest*)io), IOERR_NOCMD);

    static const UBYTE inquiry[6] = {0x12, 0, 0, 0, 36, 0};
    static const UBYTE capacity[10] = {0x25};
    static const UBYTE nonsense[6] = {0x1f};

    check("SCSI inquiry", command(inquiry, 6, data, 36, SCSIF_READ), 0);
    data[36] = 0;
    LONG text[] = {(LONG)(data + 8)};
    VPrintf("  \"%s\"\n", text);
    check("SCSI capacity", command(capacity, 10, data, 8, SCSIF_READ), 0);
    check("  last sector", ((ULONG*)data)[0], sectors - 1);
    check("  sector size", ((ULONG*)data)[1], sector_bytes);
    check("SCSI unknown command", command(nonsense, 6, NULL, 0, SCSIF_READ), HFERR_BadStatus);
    check("  sense key", sense[2], 5);
    check("  additional sense", sense[12], 0x20);

    // An abort answers at once if queued, and else after the transfer under way.
    struct IOStdReq other = *io;

    io->io_Command = other.io_Command = CMD_READ;
    io->io_Data = other.io_Data = data;
    io->io_Length = other.io_Length = AREA;
    io->io_Offset = other.io_Offset = 0;
    SendIO((struct IORequest*)io);
    SendIO((struct IORequest*)&other);
    AbortIO((struct IORequest*)&other);
    check("abort a queued read", WaitIO((struct IORequest*)&other), IOERR_ABORTED);
    WaitIO((struct IORequest*)io);
    check("  the one before it", io->io_Error, 0);
}

static void testReadOnly(UBYTE* data)
{
    static const UBYTE write[10] = {0x2a, 0, 0, 0, 0, 0, 0, 0, 1, 0};

    check("write to a read-only disk", transfer(CMD_WRITE, 0, sector_bytes, data), TDERR_WriteProt);
    check("SCSI write to it", command(write, 10, data, sector_bytes, SCSIF_WRITE), HFERR_BadStatus);
    check("  sense key", sense[2], 7);
    check("read from it", transfer(CMD_READ, 0, sector_bytes, data), 0);
}

static void testBadSector(ULONG sector, UBYTE* data)
{
    check("read the bad sector", transfer(CMD_READ, sector, sector_bytes, data) != 0, 1);
    check("  bytes", io->io_Actual, 0);
    check("read the one before", transfer(CMD_READ, sector - 1, sector_bytes, data), 0);
    check("read the one after", transfer(CMD_READ, sector + 1, sector_bytes, data), 0);
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        PutStr("BlockTest DEVICE UNIT [write] [ro] [bad SECTOR]\n");
        return 20;
    }

    struct MsgPort* port = CreateMsgPort();
    UBYTE* first = AllocMem(AREA, MEMF_PUBLIC);
    UBYTE* second = AllocMem(AREA + 4, MEMF_PUBLIC);
    int result = 20;

    io = (struct IOStdReq*)CreateIORequest(port, sizeof(*io));

    if (!io || !first || !second) {
        PutStr("no memory\n");
        goto done;
    }

    if (OpenDevice((STRPTR)argv[1], atoi(argv[2]), (struct IORequest*)io, 0)) {
        PutStr("cannot open the unit\n");
        goto done;
    }

    struct DriveGeometry geometry;

    io->io_Command = TD_GETGEOMETRY;
    io->io_Data = &geometry;
    io->io_Length = sizeof(geometry);
    check("geometry", DoIO((struct IORequest*)io), 0);
    sector_bytes = geometry.dg_SectorSize;
    sectors = geometry.dg_TotalSectors;
    LONG size[] = {sectors, sector_bytes};
    VPrintf("%ld sectors of %ld bytes\n", size);

    if (sectors == ~0UL || sectors / 4 < AREA / sector_bytes) {
        PutStr("the disk is too small or too large for this test\n");
        CloseDevice((struct IORequest*)io);
        goto done;
    }

    io->io_Command = TD_PROTSTATUS;
    DoIO((struct IORequest*)io);

    BOOL protected = io->io_Actual != 0, expected = FALSE;

    testLimits(first);

    for (int i = 3; i < argc; ++i) {
        if (!strcmp(argv[i], "write")) {
            testWrites(first, second);
        } else if (!strcmp(argv[i], "ro")) {
            expected = TRUE;
            testReadOnly(first);
        } else if (!strcmp(argv[i], "bad") && i + 1 < argc) {
            testBadSector(atoi(argv[++i]), first);
        }
    }

    check("write protection", protected, expected);
    CloseDevice((struct IORequest*)io);
    result = failures ? 20 : 0;
    PutStr(failures ? "BLOCKTEST FAILED\n" : "BLOCKTEST PASSED\n");
done:
    if (io) {
        DeleteIORequest((struct IORequest*)io);
    }

    if (first) {
        FreeMem(first, AREA);
    }

    if (second) {
        FreeMem(second, AREA + 4);
    }

    DeleteMsgPort(port);
    return result;
}
