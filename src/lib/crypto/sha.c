#include <string.h>

#include "lib/crypto/sha.h"
#include "lib/mem/memory.h"
#include "lib/mem/slice.h"
#include "lib/mem/reader.h"
#include "lib/bits.h"
#include "lib/bytes.h"
#include "lib/maths/minmax.h"
#include "lib/maths/bigint.h"

typedef void (*Compression)(void*, const U8*);

struct Sha {
    Size word_size;
    Size word_count;
    void* hash;
    Size hash_length;
    U8* block;
    Size block_length;
    Size total_bytes;
    Size bytes_written;
    Compression compression;
};

static void add(Sha* context, Slice source) {
    Reader reader = readerFromSlice(source);
    while (!readerEnd(&reader)) {
        Slice slice = readSlice(&reader, context->block_length - context->bytes_written);
        memcpy(context->block + context->bytes_written, slice.start, slice.length);
        context->total_bytes += slice.length;
        context->bytes_written += slice.length;
        if (context->bytes_written == context->block_length) {
            context->compression(context->hash, context->block);
            context->bytes_written = 0;
        }
    }
}

static void end(Sha* context) {
    Size length_bytes = context->block_length / 8;
    memset(context->block + context->bytes_written, 0x80, 1);
    int padding_bytes = context->block_length - context->bytes_written - length_bytes - 1;
    if (padding_bytes >= 0) {
        memset(context->block + (context->bytes_written + 1), 0, padding_bytes);
    } else {
        memset(context->block + (context->bytes_written + 1), 0, context->block_length - context->bytes_written - 1);
        context->compression(context->hash, context->block);
        memset(context->block, 0, context->block_length - length_bytes);
    }
    if (length_bytes == 8) {
        toBE64(context->block + context->block_length - length_bytes, context->total_bytes * 8);
    } else {
        ScratchMemory scratch = scratchMemory(NULL);
        toBE128(context->block + context->block_length - length_bytes, biMul(scratch.mem, context->total_bytes, 8));
        scratchRelease(scratch);
    }
    context->compression(context->hash, context->block);
}

static void sha_1_compression(void* hash_ptr, const U8 source[64]) {
    U32* hash = hash_ptr;

    // build schedule
    U32 w[80];
    for (int i=0; i<16; i++) {
        w[i] = fromBE32(source + (i*4));
    }
    for (int i=16; i<80; i++) {
        w[i] = rotl32((w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16]), 1);
    }

    // read hash
    U32 a = hash[0];
    U32 b = hash[1];
    U32 c = hash[2];
    U32 d = hash[3];
    U32 e = hash[4];

    // main loop
    for (int i=0; i<80; i++) {
        U32 f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) ^ (b & d) ^ (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }

        U32 temp = rotl32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30);
        b = a;
        a = temp;
    }

    // export hash
    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
}

static U32 sha_256_k[] = {
   0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
   0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
   0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
   0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
   0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
   0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
   0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
   0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static void sha_2_256_compression(void* hash_ptr, const U8 source[64]) {
    U32* hash = hash_ptr;

    // build schedule
    U32 w[64];
    for (int i=0; i<16; i++) {
        w[i] = fromBE32(source + (i*4));
    }
    for (int i=16; i<64; i++) {
        U32 s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        U32 s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }

    // read hash
    U32 a = hash[0];
    U32 b = hash[1];
    U32 c = hash[2];
    U32 d = hash[3];
    U32 e = hash[4];
    U32 f = hash[5];
    U32 g = hash[6];
    U32 h = hash[7];

    // main loop
    for (int i=0; i<64; i++) {
        U32 temp0 = h + sha_256_k[i] + w[i];
        temp0 += (e & f) ^ (~e & g);
        temp0 += rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);

        U32 temp1 = temp0;
        temp1 += (a & b) ^ (a & c) ^ (b & c);
        temp1 += rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);

        h = g;
        g = f;
        f = e;
        e = d + temp0;
        d = c;
        c = b;
        b = a;
        a = temp1;
    }

    // export hash
    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
    hash[5] += f;
    hash[6] += g;
    hash[7] += h;
}

static U64 sha_512_k[] = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
    0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
    0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
    0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
    0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
    0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
    0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
    0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
    0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817
};

static void sha_2_512_compression(void* hash_ptr, const U8 source[128]) {
    U64* hash = hash_ptr;

    // build schedule
    U64 w[80];
    for (int i=0; i<16; i++) {
        w[i] = fromBE64(source + (i*8));
    }
    for (int i=16; i<80; i++) {
        U64 s0 = rotr64(w[i-15], 1) ^ rotr64(w[i-15], 8) ^ (w[i-15] >> 7);
        U64 s1 = rotr64(w[i-2], 19) ^ rotr64(w[i-2], 61) ^ (w[i-2] >> 6);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }

    // read hash
    U64 a = hash[0];
    U64 b = hash[1];
    U64 c = hash[2];
    U64 d = hash[3];
    U64 e = hash[4];
    U64 f = hash[5];
    U64 g = hash[6];
    U64 h = hash[7];

    // main loop
    for (int i=0; i<80; i++) {
        U64 temp0 = h + sha_512_k[i] + w[i];
        temp0 += (e & f) ^ (~e & g);
        temp0 += rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);

        U64 temp1 = temp0;
        temp1 += (a & b) ^ (a & c) ^ (b & c);
        temp1 += rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);

        h = g;
        g = f;
        f = e;
        e = d + temp0;
        d = c;
        c = b;
        b = a;
        a = temp1;
    }

    // export hash
    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
    hash[5] += f;
    hash[6] += g;
    hash[7] += h;
}

static Slice export_32(Memory* mem, Sha* context) {
    U32* hash = context->hash;
    int ints = context->hash_length / 4;
    U8* dest = allocate(mem, context->hash_length);
    for (int i=0; i<ints; i++) {
        toBE32(dest + (i*4), hash[i]);
    }
    return sliceNew(dest, context->hash_length);
}
static Slice export_64(Memory* mem, Sha* context) {
    U64* hash = context->hash;
    int ints = context->hash_length / 8;
    U8* dest = allocate(mem, context->hash_length);
    for (int i=0; i<ints; i++) {
        toBE64(dest + (i*8), hash[i]);
    }
    return sliceNew(dest, context->hash_length);
}

typedef struct {
    Size word_size;
    Size word_count;
    union {
        const U32* u32;
        const U64* u64;
    } hash;
    Size hash_length;
    Size block_length;
    Compression compression;
} ShaDef;

static const ShaDef sha_defs[] = {
    [SHA_1] = {
        .word_size = 4,
        .word_count = 5,
        .hash.u32 = (const U32[]) {
            0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0
        },
        .hash_length = 20,
        .block_length = 64,
        .compression = sha_1_compression,
    },
    [SHA_2_224] = {
        .word_size = 4,
        .word_count = 8,
        .hash.u32 = (const U32[]) {
            0xc1059ed8, 0x367cd507, 0x3070dd17, 0xf70e5939,
            0xffc00b31, 0x68581511, 0x64f98fa7, 0xbefa4fa4
        },
        .hash_length = 28,
        .block_length = 64,
        .compression = sha_2_256_compression,
    },
    [SHA_2_256] = {
        .word_size = 4,
        .word_count = 8,
        .hash.u32 = (const U32[]) {
            0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
        },
        .hash_length = 32,
        .block_length = 64,
        .compression = sha_2_256_compression,
    },
    [SHA_2_384] = {
        .word_size = 8,
        .word_count = 8,
        .hash.u64 = (const U64[]) {
            0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939,
            0x67332667ffc00b31, 0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4
        },
        .hash_length = 48,
        .block_length = 128,
        .compression = sha_2_512_compression,
    },
    [SHA_2_512] = {
        .word_size = 8,
        .word_count = 8,
        .hash.u64 = (const U64[]) {
            0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
            0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179
        },
        .hash_length = 64,
        .block_length = 128,
        .compression = sha_2_512_compression,
    },
};

static void setContext(Memory* mem, Sha* context, HashAlgorithm algorithm) {
    ShaDef def = sha_defs[algorithm];

    context->word_size = def.word_size;
    context->word_count = def.word_count;
    context->hash = allocate(mem, def.word_size * def.word_count);
    context->hash_length = def.hash_length;
    context->block = allocate(mem, def.block_length);
    context->block_length = def.block_length;
    context->total_bytes = 0;
    context->bytes_written = 0;
    context->compression = def.compression;

    memcpy(context->hash, context->word_size == 4 ? (void*)def.hash.u32 : (void*)def.hash.u64, def.word_size * def.word_count);
}

Slice sha(Memory* mem, HashAlgorithm algorithm, const Slice source) {
    ScratchMemory scratch = scratchMemory(mem);

    Sha context;
    setContext(scratch.mem, &context, algorithm);
    add(&context, source);
    end(&context);
    Slice rv = context.word_size == 4 ? export_32(mem, &context) : export_64(mem, &context);

    scratchRelease(scratch);
    return rv;
}

Sha* shaNew(Memory* mem, HashAlgorithm algorithm) {
    Sha* context = allocate(mem, sizeof(Sha));
    setContext(mem, context, algorithm);

    return context;
}
void shaAdd(Sha* context, Slice source) {
    add(context, source);
}
Slice shaEnd(Memory* mem, Sha* context) {
    end(context);
    return context->word_size == 4 ? export_32(mem, context) : export_64(mem, context);
}
Slice shaPeek(Memory* mem, Sha* context) {
    ScratchMemory scratch = scratchMemory(mem);

    Sha copy = *context;
    copy.hash = allocate(mem, copy.word_size * copy.word_count);
    memcpy(copy.hash, context->hash, copy.word_size * copy.word_count);
    copy.block = allocate(mem, copy.block_length);
    memcpy(copy.block, context->block, copy.block_length);
    end(&copy);
    Slice rv = copy.word_size == 4 ? export_32(mem, &copy) : export_64(mem, &copy);

    scratchRelease(scratch);
    return rv;
}