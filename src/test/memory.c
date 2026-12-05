#include "test/expect.h"

#include "lib/macros.h"
#include "lib/types.h"
#include "lib/cli.h"
#include "lib/mem/memory.h"
#include "lib/mem/arena.h"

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

void testMemory() {
    PRINT(CC_BLUE, "================\n Memory tests\n================\n");
    Memory* mem = programMemory();

    expect("size", mem->arena->size, GiB(1));
    expect("committed", mem->arena->committed, KiB(4));
    expect("allocated", mem->arena->allocated, sizeof(Arena) + sizeof(Memory));
    memoryDebug();

    U64* some_data = allocate(mem, 8);
    *some_data = 14;
    expect("allocate", mem->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Allocation) + 8);
    expect("allocate (data)", *some_data, 14);
    U64* updated_data = reallocate(mem, some_data, 16);
    expect("reallocate (size)", mem->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Allocation) + 16);
    expect("reallocate (pointers)", updated_data, some_data);
    expect("reallocate (data)", *updated_data, 14);
    allocate(mem, 8);
    expect("allocate other thing", mem->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Allocation) + 16 + sizeof(Allocation) + 8);
    updated_data = reallocate(mem, some_data, 24);
    expect("reallocate again (size)", mem->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Allocation) + 16 + sizeof(Allocation) + 8 + sizeof(Allocation) + 24);
    expectDiff("reallocate again (pointers)", updated_data, some_data);
    expect("reallocate again (data)", *updated_data, 14);

    memoryReset(mem);
    expect("clear", mem->arena->allocated, sizeof(Arena) + sizeof(Memory));
    memoryDebug();

    Memory* scratch1 = scratchMemory(mem);
    allocate(scratch1, 8);
    expect("scratch 1 (allocated)", scratch1->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Memory) + sizeof(Allocation) + 8);

    Memory* scratch2 = scratchMemory(scratch1);
    allocate(scratch2, 16);
    expect("scratch 2 (allocated)", scratch2->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Memory) + sizeof(Allocation) + 16);
    expectDiff("scratch 1 != scratch 2", scratch1->arena, scratch2->arena);

    Memory* scratch3 = scratchMemory(scratch2);
    allocate(scratch3, 40);
    expect("scratch 3 (allocated)", scratch3->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Memory) + sizeof(Memory) + sizeof(Allocation) + 8 + sizeof(Allocation) + 40);
    expect("scratch 1 == scratch 3", scratch1->arena, scratch3->arena);
    expect("scratch 1 (allocated)", scratch1->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Memory) + sizeof(Allocation) + 8 + sizeof(Memory) + sizeof(Allocation) + 40);

    memoryRelease(scratch3);
    expect("scratch 1 (allocated)", scratch1->arena->allocated, sizeof(Arena) + sizeof(Memory) + sizeof(Memory) + sizeof(Allocation) + 8);
    memoryRelease(scratch2);
    memoryRelease(scratch1);
}