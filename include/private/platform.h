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
// NOP waits for all pending bus cycles on a 68040 and 68060. MEM_NONCACHEABLE is only a wish:
// a PCI host whose DMA does not see the CPU's caches needs a pcie.library that grants it.
#define BLOCK_BARRIER() __asm__ volatile("nop" : : : "memory")
#endif
