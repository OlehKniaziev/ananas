#ifndef ASTRON_ERMIS_H
#define ASTRON_ERMIS_H

#ifndef ASTRON_HELIOS_H
#    error "ermis.h requires 'helios.h' to be included first"
#endif // ASTRON_HELIOS_H

#define ERMIS_ARRAY_GROW_FACTOR(x) ((((x) + 1) * 3) >> 1)

#define ERMIS_DECL_ARRAY(T, arrname) typedef struct arrname {           \
        HeliosAllocator allocator;                                      \
        T *items;                                                       \
        UZ count;                                                       \
        UZ capacity;                                                    \
    } arrname;                                                          \
                                                                        \
    void arrname##Init(arrname *arr, HeliosAllocator allocator, UZ cap); \
    void arrname##Push(arrname *arr, T item);                           \
    void arrname##OrderedRemove(arrname *arr, UZ idx);                  \
    void arrname##UnorderedRemove(arrname *arr, UZ idx);                \
                                                                        \
    HELIOS_INLINE T arrname##Pop(arrname *arr) {                        \
        HELIOS_VERIFY(arr->count != 0);                                 \
        return arr->items[--arr->count];                                \
    }                                                                   \
                                                                        \
    HELIOS_INLINE T arrname##At(arrname *arr, UZ idx) {                 \
        HELIOS_VERIFY(idx < arr->count);                                \
        return arr->items[idx];                                         \
    }                                                                   \
                                                                        \
    HELIOS_INLINE T *arrname##AtP(arrname *arr, UZ idx) {               \
        HELIOS_VERIFY(idx < arr->count);                                \
        return &arr->items[idx];                                        \
    }                                                                   \
                                                                        \
    HELIOS_INLINE void arrname##Free(arrname *arr) {                    \
        HeliosFree(arr->allocator, arr->items, sizeof(T) * arr->capacity); \
    }                                                                   \
                                                                        \
    HELIOS_INLINE arrname arrname##Copy(arrname *arr) {                 \
        arrname copy = {0};                                             \
        arrname##Init(&copy, arr->allocator, arr->count);               \
        memcpy(copy.items, arr->items, sizeof(*arr->items) * arr->count); \
        copy.count = arr->count;                                        \
        return copy;                                                    \
    }


#define ERMIS_IMPL_ARRAY(T, arrname)                                    \
    void arrname##Init(arrname *arr, HeliosAllocator allocator, UZ cap) { \
        arr->allocator = allocator;                                     \
        arr->capacity = cap;                                            \
        arr->items = HeliosAlloc(allocator, sizeof(T) * cap);           \
        arr->count = 0;                                                 \
    }                                                                   \
                                                                        \
    void arrname##Push(arrname *arr, T item) {                          \
        if (arr->count >= arr->capacity) {                              \
            UZ new_capacity = ERMIS_ARRAY_GROW_FACTOR(arr->capacity);   \
            arr->items = HeliosRealloc(arr->allocator, arr->items, sizeof(T) * arr->capacity, sizeof(T) * new_capacity); \
            arr->capacity = new_capacity;                               \
        }                                                               \
                                                                        \
        arr->items[arr->count++] = item;                                \
    }                                                                   \
                                                                        \
    void arrname##OrderedRemove(arrname *arr, UZ idx) {                 \
        if (idx >= arr->count) HELIOS_PANIC("index out of bounds");     \
        for (SZ i = idx; i < (SZ)arr->count - 1; ++i) {                 \
            arr->items[i] = arr->items[i + 1];                          \
        }                                                               \
        --arr->count;                                                   \
    }

#define ERMIS_DECL_HASHMAP(K, V, hashmapname) typedef struct hashmapname { \
        K *keys;                                                        \
        V *values;                                                      \
        U8 *meta;                                                       \
        UZ capacity;                                                    \
        UZ count;                                                       \
        HeliosAllocator allocator;                                      \
    } hashmapname;                                                      \
                                                                        \
    void hashmapname##Init(hashmapname *map, HeliosAllocator allocator, UZ cap); \
    B32 hashmapname##Insert(hashmapname *map, K key, V value);          \
    V *hashmapname##FindPtr(hashmapname *map, K key);                   \
    void hashmapname##Clear(hashmapname *map);                          \
    hashmapname hashmapname##Copy(hashmapname *map);                    \
                                                                        \
    HELIOS_INLINE B32 hashmapname##Find(hashmapname *map, K key, V *value) { \
        V *found_ptr = hashmapname##FindPtr(map, key);                  \
        if (found_ptr == NULL) {                                        \
            return 0;                                                   \
        } else {                                                        \
            *value = *found_ptr;                                        \
            return 1;                                                   \
        }                                                               \
    }                                                                   \
                                                                        \
    HELIOS_INLINE void hashmapname##Free(hashmapname *map) {            \
        HeliosFree(map->allocator, map->keys, sizeof(K) * map->capacity); \
        HeliosFree(map->allocator, map->values, sizeof(V) * map->capacity); \
        HeliosFree(map->allocator, map->meta, sizeof(map->meta[0]) * map->capacity); \
    }

#define ERMIS_HASHMAP_DEFAULT_CAP (47)

#define ERMIS_HASHMAP_GROW_FACTOR(x) ((x) * 3)

#define ERMIS_HASH_OCCUPIED (1 << 0)

#define ERMIS_HASHMAP_FOREACH(hashmap, keyname, valuename, body)        \
    for (UZ _entry_idx = 0; _entry_idx < (hashmap)->capacity; ++_entry_idx) { \
        if (((hashmap)->meta[_entry_idx] & ERMIS_HASH_OCCUPIED) == 0) continue; \
        __typeof__((hashmap)->keys[0]) keyname = (hashmap)->keys[_entry_idx]; \
        __typeof__((hashmap)->values[0]) valuename = (hashmap)->values[_entry_idx]; \
        body;                                                           \
    }

#define ERMIS_IMPL_HASHMAP(K, V, hashmapname, eqfunc, hashfunc)         \
    void hashmapname##Init(hashmapname *map, HeliosAllocator allocator, UZ cap) { \
        map->allocator = allocator;                                     \
        map->capacity = cap ? cap : ERMIS_HASHMAP_DEFAULT_CAP;          \
        map->keys = HeliosAlloc(allocator, sizeof(K) * map->capacity);  \
        map->values = HeliosAlloc(allocator, sizeof(V) * map->capacity); \
        map->meta = HeliosAlloc(allocator, sizeof(map->meta[0]) * map->capacity); \
        map->count = 0;                                                 \
    }                                                                   \
                                                                        \
    int hashmapname##Insert(hashmapname *map, K key, V value) {         \
        UZ load_percentage = map->count * 100 / map->capacity;          \
        if (load_percentage >= 70) {                                    \
            UZ new_cap = ERMIS_HASHMAP_GROW_FACTOR(map->capacity);      \
            hashmapname new_map;                                        \
            hashmapname##Init(&new_map, map->allocator, new_cap);       \
                                                                        \
            ERMIS_HASHMAP_FOREACH(map, key, value, {                    \
                    HELIOS_ASSERT(hashmapname##Insert(&new_map, key, value)); \
                });                                                     \
                                                                        \
            hashmapname##Free(map);                                     \
            *map = new_map;                                             \
        }                                                               \
                                                                        \
        U64 idx = hashfunc(key) % map->capacity;                        \
                                                                        \
        do {                                                            \
            if ((map->meta[idx] & ERMIS_HASH_OCCUPIED) == 0) {          \
                map->keys[idx] = key;                                   \
                map->values[idx] = value;                               \
                map->meta[idx] |= ERMIS_HASH_OCCUPIED;                  \
                ++map->count;                                           \
                return 1;                                               \
            }                                                           \
                                                                        \
            if (eqfunc(map->keys[idx], key)) {                          \
                map->keys[idx] = key;                                   \
                map->values[idx] = value;                               \
                return 0;                                               \
            }                                                           \
                                                                        \
            ++idx;                                                      \
            if (idx >= map->capacity) idx = 0;                          \
        } while (1);                                                    \
    }                                                                   \
                                                                        \
    V *hashmapname##FindPtr(hashmapname *map, K key) {                  \
        U64 idx = hashfunc(key) % map->capacity;                        \
        U64 start_idx = idx;                                            \
                                                                        \
        do {                                                            \
            if ((map->meta[idx] & ERMIS_HASH_OCCUPIED) && eqfunc(key, map->keys[idx])) { \
                return &map->values[idx];                               \
            }                                                           \
                                                                        \
            ++idx;                                                      \
            /* NOTE: using an `if` instead of modulus */                \
            if (idx >= map->capacity) idx = 0;                          \
        } while (idx != start_idx);                                     \
                                                                        \
        return NULL;                                                    \
    }                                                                   \
                                                                        \
    void hashmapname##Clear(hashmapname *map) {                         \
        memset(map->meta, 0, sizeof(*map->meta) * map->capacity);       \
        map->count = 0;                                                 \
    }                                                                   \
                                                                        \
    hashmapname hashmapname##Copy(hashmapname *map) {                   \
        hashmapname copy = {0};                                         \
        hashmapname##Init(&copy, map->allocator, map->capacity);        \
        memcpy(copy.keys, map->keys, sizeof(*map->keys) * map->capacity); \
        memcpy(copy.values, map->values, sizeof(*map->values) * map->capacity); \
        memcpy(copy.meta, map->meta, sizeof(*map->meta) * map->capacity); \
        copy.count = map->count;                                        \
        return copy;                                                    \
    }


#define ERMIS_HASHSET_DEFAULT_CAP (47)

#define ERMIS_HASHSET_GROW_FACTOR(x) ((x) * 3)

#define ERMIS_DECL_HASHSET(K, hashsetname) typedef struct hashsetname { \
        K *keys;                                                        \
        U8 *meta;                                                       \
        UZ count;                                                       \
        UZ capacity;                                                    \
        HeliosAllocator allocator;                                      \
    } hashsetname;                                                      \
                                                                        \
    void hashsetname##Init(hashsetname *set, HeliosAllocator allocator, UZ cap); \
    B32 hashsetname##Insert(hashsetname *set, K key);                   \
    K *hashsetname##FindPtr(hashsetname *set, K key);                   \
    void hashsetname##Clear(hashsetname *set);                          \
                                                                        \
    HELIOS_INLINE B32 hashsetname##Contains(hashsetname *set, K key) {  \
        K *ptr = hashsetname##FindPtr(set, key);                        \
        return ptr != NULL;                                             \
    }                                                                   \
                                                                        \
    HELIOS_INLINE void hashsetname##Free(hashsetname *set) {            \
        HeliosFree(set->allocator, set->keys, sizeof(K) * set->capacity); \
        HeliosFree(set->allocator, set->meta, sizeof(set->meta[0]) * set->capacity); \
    }

#define ERMIS_IMPL_HASHSET(K, hashsetname, eqfunc, hashfunc)            \
    void hashsetname##Init(hashsetname *set, HeliosAllocator allocator, UZ cap) { \
        set->allocator = allocator;                                     \
        set->capacity = cap ? cap : ERMIS_HASHSET_DEFAULT_CAP;          \
        set->keys = HeliosAlloc(allocator, sizeof(K) * set->capacity);  \
        set->meta = HeliosAlloc(allocator, sizeof(set->meta[0]) * set->capacity); \
        set->count = 0;                                                 \
    }                                                                   \
                                                                        \
    int hashsetname##Insert(hashsetname *set, K key) {                  \
        UZ load_percentage = set->count * 100 / set->capacity;          \
        if (load_percentage >= 70) {                                    \
            UZ new_cap = ERMIS_HASHSET_GROW_FACTOR(set->capacity);      \
            hashsetname new_set;                                        \
            hashsetname##Init(&new_set, set->allocator, new_cap);       \
                                                                        \
            ERMIS_HASHSET_FOREACH(set, key, {                           \
                    HELIOS_ASSERT(hashsetname##Insert(&new_set, key));  \
                });                                                     \
                                                                        \
            hashsetname##Free(set);                                     \
            *set = new_set;                                             \
        }                                                               \
                                                                        \
        U64 idx = hashfunc(key) % set->capacity;                        \
                                                                        \
        do {                                                            \
            if ((set->meta[idx] & ERMIS_HASH_OCCUPIED) == 0) {          \
                set->keys[idx] = key;                                   \
                set->meta[idx] |= ERMIS_HASH_OCCUPIED;                  \
                ++set->count;                                           \
                return 1;                                               \
            }                                                           \
                                                                        \
            if (eqfunc(set->keys[idx], key)) {                          \
                set->keys[idx] = key;                                   \
                return 0;                                               \
            }                                                           \
                                                                        \
            ++idx;                                                      \
            if (idx >= set->capacity) idx = 0;                          \
        } while (1);                                                    \
    }                                                                   \
                                                                        \
    K *hashsetname##FindPtr(hashsetname *set, K key) {                  \
        U64 idx = hashfunc(key) % set->capacity;                        \
        U64 start_idx = idx;                                            \
                                                                        \
        do {                                                            \
            if ((set->meta[idx] & ERMIS_HASH_OCCUPIED) && eqfunc(key, set->keys[idx])) { \
                return &set->keys[idx];                                 \
            }                                                           \
                                                                        \
            ++idx;                                                      \
            /* NOTE: using an `if` instead of modulus */                \
            if (idx >= set->capacity) idx = 0;                          \
        } while (idx != start_idx);                                     \
                                                                        \
        return NULL;                                                    \
    }                                                                   \
                                                                        \
    void hashsetname##Clear(hashsetname *set) {                         \
        memset(set->meta, 0, sizeof(*set->meta) * set->capacity);       \
        set->count = 0;                                                 \
    }

#define ERMIS_HASHSET_FOREACH(hashmap, keyname,  body)                  \
    for (UZ _entry_idx = 0; _entry_idx < (hashmap)->capacity; ++_entry_idx) { \
        if (((hashmap)->meta[_entry_idx] & ERMIS_HASH_OCCUPIED) == 0) continue; \
        __typeof__((hashmap)->keys[0]) keyname = (hashmap)->keys[_entry_idx]; \
        body;                                                           \
    }

// Equality and hash functions

HELIOS_INLINE B32 ErmisEqFuncU32(U32 lhs, U32 rhs) { return lhs == rhs; }
HELIOS_INLINE U64 ErmisHashFuncU32(U32 x) { return (U64)x; }

HELIOS_INLINE B32 ErmisEqFuncUZ(UZ lhs, UZ rhs) { return lhs == rhs; }
HELIOS_INLINE U64 ErmisHashFuncUZ(UZ x) { return (U64)x; }
#endif // ASTRON_ERMIS_H
