#ifndef LIB_CRYPTO_SHA_H
#define LIB_CRYPTO_SHA_H

#include "lib/types.h"
#include "lib/crypto/hash.h"

Slice sha(Memory* mem, HashAlgorithm algorithm, const Slice source);

#endif