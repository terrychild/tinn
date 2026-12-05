#include <string.h>

#include "lib/mem/memory.h"
#include "lib/mem/align.h"
#include "lib/mem/arena.h"
#include "lib/mem/mfile.h"
#include "lib/mem/pool.h"

#include "lib/macros.h"
#include "lib/log.h"
#include "lib/cli.h"

// files
MappedFile* allocateFile(Memory* mem, Polling* polling, const char* path) {
    if (!mem->files) {
        mem->files = poolNew(mem, sizeof(MappedFile), 8);
    }
    MappedFile* file = poolAdd(mem->files);
    if (!mfileOpen(file, polling, path)) {
        poolRemove(mem->files, file);
        return NULL;
    }
    return file;
}
void deallocateFile(Memory* mem, MappedFile* file) {
    if (mem->files) {
        if (poolRemove(mem->files, file)) {
            mfileClose(file);
        }
    }
}

// normal allocation
void* allocate(Memory* mem, Size size) {
    ArenaAllocation arena_allocation = arenaAllocate(mem->arena, sizeof(Allocation) + size);
    mem->last_allocation = (Allocation*)arena_allocation.start;
    mem->last_allocation->size = arena_allocation.size - sizeof(Allocation);
    return mem->last_allocation->data;
}
void* reallocate(Memory* mem, void* original, Size size) {
    Allocation* original_allocation = (Allocation*)((U8*)original - sizeof(Allocation));
    if (original_allocation == mem->last_allocation) {
        ArenaAllocation arena_allocation = arenaAllocate(mem->arena, size - original_allocation->size);
        mem->last_allocation->size += arena_allocation.size;
    } else {
        void* new_data = allocate(mem, size);
        memcpy(new_data, original_allocation->data, original_allocation->size);
    }
    return mem->last_allocation->data;
}

// Allocator
Memory* memoryNew(Size size) {
    Arena* arena = arenaNew(size);
    Memory* mem = arenaAllocate(arena, sizeof(Memory)).start;
    memoryInit(mem, arena);
    return mem;
}
void memoryInit(Memory* mem, Arena* arena) {
    mem->arena = arena;
    mem->files = NULL;
}
void memoryReset(Memory* mem) {
    // release files
    if (mem->files) {
        PoolNode* node = mem->files->first;
        while (node != NULL) {
            memoryRelease((Memory*)node->data);
            node = node->next;
        }
    }

    // reset arena
    const Size AREAN_SIZE = alignToWord(sizeof(Arena));
    const Size ALLOCATOR_SIZE = alignToWord(sizeof(Memory));

    if ((U8*)mem->arena == mem->arena->start) {
        if ((U8*)mem == mem->arena->start + AREAN_SIZE) {
            mem->arena->allocated = AREAN_SIZE + ALLOCATOR_SIZE;
        } else {
            mem->arena->allocated = AREAN_SIZE;
        }
    } else {
        mem->arena->allocated = 0;
    }

    mem->files = NULL;
    mem->last_allocation = NULL;
}
void memoryRelease(Memory* mem) {
    arenaRelease(mem->arena);
}

// Global memory
static Memory* program_memory = NULL;
static Memory* scratch_memory[] = { NULL, NULL };

Memory* programMemory() {
    if (!program_memory) {
        program_memory = memoryNew(GiB(1));
    }
    return program_memory;
}

ScratchMemory scratchMemory(Memory* current) {
    Size scratch_count = sizeof(scratch_memory)/sizeof(scratch_memory[0]);
    if (!scratch_memory[0]) {
        for (Size i=0; i<scratch_count; i++) {
            scratch_memory[i] = memoryNew(MiB(512));
        }
    }

    for (Size i=0; i<scratch_count; i++) {
        if (scratch_memory[i] != current) {
            return (ScratchMemory) {
                .mem = scratch_memory[i],
                .allocated = scratch_memory[i]->arena->allocated
            };
        }
    }

    PANIC("No scratch memory available");
    return (ScratchMemory) { .mem = NULL, .allocated = 0 }; // unreachable
}

void scratchRelease(ScratchMemory scratch) {
    scratch.mem->arena->allocated = scratch.allocated;
}

// debug
void memoryDebug(Memory* mem) {
    PRINT(CC_MAGENTA, "Allocated: %lu\n", mem->arena->allocated);
}