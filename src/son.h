#ifndef ANANAS_SON_H_
#define ANANAS_SON_H_

#include "astron.h"
#include "value.h"

struct AnanasSON_Value;
typedef struct AnanasSON_Value AnanasSON_Value;

ERMIS_DECL_ARRAY(AnanasSON_Value *, AnanasSON_ValueArray)

#define ANANAS_SON_ENUM_VALUE_TYPES \
    X(Bottom) \
    X(Integer)

#define ANANAS_SON_ENUM_VALUE_KINDS \
    X(Start) \
    X(Return) \
    X(Const) \
    X(Add) \
    X(Sub) \
    X(Mul) \
    X(Div) \
    X(Lookup) \
    X(Define)

typedef struct {
    enum {
        #define X(t) AnanasSON_ValueType_##t,
        ANANAS_SON_ENUM_VALUE_TYPES
        #undef X
    } kind;

    B32 is_constant;
    union {
        S64 const_integer;
        HeliosStringView sym_name;
    } u;
} AnanasSON_ValueType;

_Static_assert(AnanasSON_ValueType_Bottom == 0, "Bottom should be 0");

enum {
    AnanasSON_ValueFlag_Visited = 1 << 0,
};

typedef enum {
    #define X(k) AnanasSON_ValueKind_##k,
    ANANAS_SON_ENUM_VALUE_KINDS
    #undef X
} AnanasSON_ValueKind;

struct AnanasSON_Value {
    AnanasSON_ValueType type;

    AnanasSON_ValueKind kind;

    U32 flags;

    AnanasSON_ValueArray inputs;
    AnanasSON_ValueArray outputs;
};

ERMIS_DECL_HASHMAP(HeliosStringView, AnanasSON_Value *, AnanasSON_ScopeMap)

typedef struct AnanasSON_Scope {
    struct AnanasSON_Scope *parent;
    AnanasSON_ScopeMap map;
} AnanasSON_Scope;

typedef struct {
    AnanasArena *arena;
    AnanasSON_Value *start_value;
    AnanasSON_Value *cur_control_value;
    AnanasSON_Scope *cur_scope;
} AnanasSON_CompilerState;

void AnanasSON_FormatValueGraphInto(AnanasSON_CompilerState *, HeliosString8 *);

void AnanasSON_CompilerStateInit(AnanasSON_CompilerState *, AnanasArena *);

AnanasSON_Value *AnanasSON_Compile(AnanasSON_CompilerState *, AnanasValue);

#endif // ANANAS_SON_H_
