/* SPDX-License-Identifier: MPL-2.0
 * What differs between AmigaOS 3 and 4 in the code they can share: hardware.c,
 * queue.c, io.c, scsi.c, partition.c and rdb_reader.c. Both are big-endian.
 */
#pragma once

#include <exec/types.h>

#ifdef __amigaos4__
typedef struct PCIEIFace BlockPci;
typedef struct ExecIFace BlockExec;
#define BLOCK_PCI IPCIE
#define BLOCK_EXEC IExec
#define BLOCK_REG(name)
// Order ring accesses against each other and against device registers.
#define BLOCK_BARRIER() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#else
typedef struct Library BlockPci;
typedef struct ExecBase BlockExec;
#define BLOCK_PCI PCIEBase
#define BLOCK_EXEC SysBase
#define BLOCK_REG(name) asm(name)
// The rings are not cacheable, and a 68040 or 68060 keeps the order of such accesses.
#define BLOCK_BARRIER() __asm__ volatile("" : : : "memory")
#endif
