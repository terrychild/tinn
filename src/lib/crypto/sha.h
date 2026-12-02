#ifndef LIB_CRYPTO_SHA_H
#define LIB_CRYPTO_SHA_H

#include "lib/types.h"
#include "lib/crypto/hash.h"

typedef struct Sha Sha;

Slice sha(Memory* mem, HashAlgorithm algorithm, const Slice source);

Sha* shaNew(Memory* mem, HashAlgorithm algorithm);
void shaAdd(Sha* context, Slice source);
Slice shaEnd(Memory* mem, Sha* context);
Slice shaPeek(Memory* mem, Sha* context);

#endif