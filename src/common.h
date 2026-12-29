#ifndef ANANAS_COMMON_H_
#define ANANAS_COMMON_H_

#include "astron.h"
#include "lexer.h"

typedef struct {
    HeliosStringView place;
    U32 row;
    U32 col;
} AnanasLocation;

typedef struct {
    B32 failed;
    HeliosStringView error_buffer;
} AnanasErrorContext;

HELIOS_INLINE void AnanasErrorContextInit(AnanasErrorContext *ctx, U8 *err_buf, UZ err_buf_count) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->error_buffer.data = err_buf;
    ctx->error_buffer.count = err_buf_count;
}

ERMIS_DECL_ARRAY(U8, AnanasDString)

void AnanasErrorContextMessage(AnanasErrorContext *ctx, AnanasToken where, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

typedef struct {
    U8 *data;
    UZ capacity;
    UZ offset;
} AnanasArena;

void AnanasArenaInit(AnanasArena *arena, UZ capacity);

void *AnanasArenaPush(AnanasArena *arena, UZ count);

HeliosAllocator AnanasArenaToHeliosAllocator(AnanasArena *arena);

HeliosStringView AnanasFormat(HeliosAllocator allocator, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define ANANAS_ARENA_PUSH_ZERO(arena, size) (memset(AnanasArenaPush((arena), (size)), 0, (size)))
#define ANANAS_ARENA_STRUCT_ZERO(arena, type) ((type *)ANANAS_ARENA_PUSH_ZERO(arena, sizeof(type)))

static inline UZ AnanasAlignForward(UZ x, UZ align) {
    return x + (align - ((x & (align - 1)) & (align - 1)));
}

static inline U64 AnanasFnv1Hash(HeliosStringView sv) {
    const U64 fnv_offset_basis = 0xCBF29CE484222325;
    const U64 fnv_prime = 0x100000001B3;

    U64 hash = fnv_offset_basis;

    for (UZ i = 0; i < sv.count; ++i) {
        hash *= fnv_prime;

        U8 byte = sv.data[i];
        hash ^= (U64)byte;
    }

    return hash;
}

#endif // ANANAS_COMMON_H_
