#ifndef LIB_MEM_MEMORY_H
#define LIB_MEM_MEMORY_H

#include "lib/types.h"
#include "lib/sys/polling.h"

Memory* memoryNew(Size size);
void memoryInit(Memory* mem, Arena* arena);
void memoryReset(Memory* mem);
void memoryRelease(Memory* mem);

void* allocate(Memory* mem, Size size);
void* reallocate(Memory* mem, void* original, Size size);

Memory* programMemory();
Memory* scratchMemory(Memory* current);

void memoryDebug();
Size memoryAllocated(Memory* mem);

#endif