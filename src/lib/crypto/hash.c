#include "lib/crypto/hash.h"
#include "lib/crypto/sha.h"
#include "lib/mem/memory.h"
#include "lib/mem/slice.h"
#include "lib/log.h"

const HashDef hashes[] = {
    [SHA_1] = {
        .length = 20,
        .block_length = 64,
    },
    [SHA_2_224] = {
        .length = 28,
        .block_length = 64,
    },
    [SHA_2_256] = {
        .length = 32,
        .block_length = 64,
    },
    [SHA_2_384] = {
        .length = 48,
        .block_length = 128,
    },
    [SHA_2_512] = {
        .length = 64,
        .block_length = 128,
    },
};

struct Hash {
    HashAlgorithm algorithm;
    union {
        Sha* sha;
    } context;
};

Slice hash(Memory* mem, HashAlgorithm algorithm, Slice source) {
    switch (algorithm) {
        case SHA_1:
        case SHA_2_224:
        case SHA_2_256:
        case SHA_2_384:
        case SHA_2_512:
            return sha(mem, algorithm, source);
        default:
            PANIC("Unknown hash algorithm.");
            return sliceEmpty();
    }
}

Hash* hashNew(Memory* mem, HashAlgorithm algorithm) {
    Hash* context = allocate(mem, sizeof(Hash));
    context->algorithm = algorithm;
    switch (algorithm) {
        case SHA_1:
        case SHA_2_224:
        case SHA_2_256:
        case SHA_2_384:
        case SHA_2_512:
            context->context.sha = shaNew(mem, algorithm);
            break;
        default:
            PANIC("Unknown hash algorithm.");
    }
    return context;
}
void hashAdd(Hash* context, Slice source) {
    switch (context->algorithm) {
        case SHA_1:
        case SHA_2_224:
        case SHA_2_256:
        case SHA_2_384:
        case SHA_2_512:
            shaAdd(context->context.sha, source);
            break;
        default:
            PANIC("Unknown hash algorithm.");
    }
}
Slice hashEnd(Memory* mem, Hash* context) {
    switch (context->algorithm) {
        case SHA_1:
        case SHA_2_224:
        case SHA_2_256:
        case SHA_2_384:
        case SHA_2_512:
            return shaEnd(mem, context->context.sha);
        default:
            PANIC("Unknown hash algorithm.");
            return sliceEmpty();
    }
}
Slice hashPeek(Memory* mem, Hash* context) {
    switch (context->algorithm) {
        case SHA_1:
        case SHA_2_224:
        case SHA_2_256:
        case SHA_2_384:
        case SHA_2_512:
            return shaPeek(mem, context->context.sha);
        default:
            PANIC("Unknown hash algorithm.");
            return sliceEmpty();
    }
}