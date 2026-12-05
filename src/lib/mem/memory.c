#include <string.h>

#include "lib/mem/memory.h"
#include "lib/mem/align.h"
#include "lib/mem/arena.h"
#include "lib/mem/pool.h"

#include "lib/macros.h"
#include "lib/log.h"
#include "lib/cli.h"

typedef enum {
    NORMAL,
    SCRATCH,
} MemoryType;

typedef struct {
    Size size;
    U8 data[];
} Allocation;

struct Memory {
    MemoryType type;
    Arena* arena;
    Size start;
    Allocation* last_allocation;
};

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
    mem->type = NORMAL;
    mem->arena = arena;
    mem->start = arena->allocated;
    mem->last_allocation = NULL;
}
void memoryReset(Memory* mem) {
    mem->arena->allocated = mem->start;
    mem->last_allocation = NULL;
}
void memoryRelease(Memory* mem) {
    if (mem->type == SCRATCH) {
        mem->arena->allocated = mem->start - sizeof(Memory);
    } else {
        arenaRelease(mem->arena);
    }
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

Memory* scratchMemory(Memory* current) {
    Size scratch_count = sizeof(scratch_memory)/sizeof(scratch_memory[0]);
    for (Size i=0; i<scratch_count; i++) {
        if (!scratch_memory[i]) {
            scratch_memory[i] = memoryNew(GiB(1));
        }
        if (!current || (current->arena != scratch_memory[i]->arena)) {
            Memory* mem = arenaAllocate(scratch_memory[i]->arena, sizeof(Memory)).start;
            mem->type = SCRATCH;
            mem->arena = scratch_memory[i]->arena;
            mem->start = scratch_memory[i]->arena->allocated;
            mem->last_allocation = NULL;
            return mem;
        }
    }

    PANIC("No scratch memory available");
    return NULL; // unreachable
}

// debug
void memoryDebug() {
    if (!program_memory) {
        PRINT(CC_MAGENTA, "Program memory: %lu\n", program_memory->arena->allocated);
    }

    Size scratch_count = sizeof(scratch_memory)/sizeof(scratch_memory[0]);
    for (Size i=0; i<scratch_count; i++) {
        if (scratch_memory[i]) {
            PRINT(CC_MAGENTA, "Scratch memory %lu: %lu\n", i, scratch_memory[i]->arena->allocated);
        }
    }
}

Size memoryAllocated(Memory* mem) {
    return mem->arena->allocated;
}