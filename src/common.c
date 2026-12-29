#include "common.h"
#include "astron.h"
#include "platform.h"

#include <stdarg.h>

#define PAGE_SIZE 4096

void AnanasArenaInit(AnanasArena *arena, UZ cap) {
    cap = AnanasAlignForward(cap, PAGE_SIZE);
    arena->data = AnanasPlatformAllocPages(cap);
    arena->capacity = cap;
    arena->offset = 0;
}

// NOTE(oleh): This is useful in cases where we need to detect memory violations
// using address sanitizer.
#ifdef ANANAS_REPLACE_ARENA_WITH_MALLOC
void *AnanasArenaPush(AnanasArena *arena, UZ count) {
    HELIOS_UNUSED(arena);
    return calloc(count, sizeof(U8));
}

static void ArenaFreeStub(void *arena, void *ptr, UZ count) {
    HELIOS_UNUSED(arena);
    HELIOS_UNUSED(count);
    free(ptr);
}
#else
void *AnanasArenaPush(AnanasArena *arena, UZ count) {
    count = AnanasAlignForward(count, sizeof(void *));
    UZ bytes_avail = arena->capacity - arena->offset;
    if (bytes_avail < count)
        HELIOS_PANIC_FMT("Tried to allocate %zu bytes on the arena with %zu bytes available",
                         count,
                         bytes_avail);

    void *ptr = arena->data + arena->offset;
    arena->offset += count;
    return memset(ptr, 0, count);
}

static void ArenaFreeStub(void *arena, void *ptr, UZ count) {
    HELIOS_UNUSED(arena);
    HELIOS_UNUSED(ptr);
    HELIOS_UNUSED(count);
}
#endif // 0

static void *ArenaAllocStub(void *arena, UZ count) {
    return AnanasArenaPush((AnanasArena *)arena, count);
}

HeliosAllocator AnanasArenaToHeliosAllocator(AnanasArena *arena) {
    return (HeliosAllocator) {
        .data = arena,
        .vtable = (HeliosAllocatorVTable) {
            .alloc = ArenaAllocStub,
            .free = ArenaFreeStub,
            .realloc = NULL,
        },
    };
}

HeliosStringView AnanasFormat(HeliosAllocator allocator, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    UZ bytes_needed = vsnprintf(NULL, 0, fmt, args);
    va_end(args);

    U8 *buffer = HeliosAlloc(allocator, bytes_needed + 1);
    va_start(args, fmt);
    vsprintf((char *)buffer, fmt, args);
    va_end(args);

    return (HeliosStringView){.data = buffer, .count = bytes_needed};
}

void AnanasErrorContextMessage(AnanasErrorContext *ctx, AnanasToken where, const char *fmt, ...) {
    ctx->failed = 1;

    HeliosAllocator temp_alloc = HeliosGetTempAllocator();

    HeliosStringView place = where.place;
    if (place.count == 0) {
        place = HELIOS_SV_LIT("<unknown>");
    }

    HeliosStringView format = AnanasFormat(temp_alloc,
                                           HELIOS_SV_FMT ":%u:%u: %s",
                                           HELIOS_SV_ARG(place),
                                           where.row,
                                           where.col,
                                           fmt);

    va_list args;
    va_start(args, fmt);
    // NOTE(oleh): It's safe to pass the format.data field here, as we know it's always null-terminated.
    vsnprintf((char *)ctx->error_buffer.data, ctx->error_buffer.count, (const char *)format.data, args);
    va_end(args);
}

ERMIS_IMPL_ARRAY(U8, AnanasDString)
