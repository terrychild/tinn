#ifndef LIB_CRYPTO_HASH_H
#define LIB_CRYPTO_HASH_H

#include "lib/types.h"

typedef enum {
    SHA_1,
    SHA_2_224,
    SHA_2_256,
    SHA_2_384,
    SHA_2_512
} HashAlgorithm;

typedef struct {
    Size length;
    Size block_length;
} HashDef;

extern const HashDef hashes[];

typedef struct {
    HashAlgorithm algorithum;
} Hash;



Slice hash(Memory* mem, HashAlgorithm algorithum, Slice source);

Hash* hashNew(Memory* mem, HashAlgorithm algorithum);
void hashAdd(Hash* context, Slice source);
Slice hashEnd(Memory* mem, Hash* context);
Slice hashPeek(Memory* mem, Hash* context);

#endif