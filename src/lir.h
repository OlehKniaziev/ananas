#ifndef ANANAS_LIR_H_
#define ANANAS_LIR_H_

#include "astron.h"
#include "value.h"

#define ANANAS_LIR_ENUM_OPS \
    X(Const) \
    X(Add) \
    X(Sub) \
    X(Mul) \
    X(Rem) \
    X(Define) \
    X(Lookup) \
    X(Update) \
    X(Call) \
    X(Return) \
    X(PushScope) \
    X(PopScope) \
    X(CondJmp) \
    X(Jmp) \
    X(LoadLambda)

typedef enum : U8 {
#define X(op) AnanasLIR_Op_##op,
    ANANAS_LIR_ENUM_OPS
#undef X
} AnanasLIR_Op;

typedef enum : U8 {
    AnanasLIR_ConstKind_Bool,
    AnanasLIR_ConstKind_String,
    AnanasLIR_ConstKind_Int,
} AnanasLIR_ConstKind;

typedef struct {
    AnanasLIR_Op op;
    AnanasLIR_ConstKind kind;
    AnanasInt x;
} AnanasLIR_OpConst;

typedef struct {
    AnanasLIR_Op op;
    HeliosStringView name;
} AnanasLIR_OpDefine;

typedef struct {
    AnanasLIR_Op op;
    HeliosStringView name;
} AnanasLIR_OpLookup;

typedef struct {
    AnanasLIR_Op op;
    HeliosStringView name;
} AnanasLIR_OpUpdate;

typedef struct {
    AnanasLIR_Op op;
    UZ ip;
} AnanasLIR_OpJmp;

typedef struct {
    AnanasLIR_Op op;
    UZ ip;
} AnanasLIR_OpCondJmp;

typedef struct {
    AnanasLIR_Op op;
    U32 index;
} AnanasLIR_OpLoadLambda;

typedef struct {
    AnanasLIR_Op op;
    U32 args_count;
} AnanasLIR_OpCall;

ERMIS_DECL_ARRAY(U8, AnanasLIR_Bytecode)

ERMIS_DECL_HASHMAP(UZ, AnanasToken, AnanasLIR_LocationMap)

typedef struct {
    U8 *bytecode;
    UZ bytecode_count;
    AnanasParams params;
    AnanasLIR_LocationMap location_map;
} AnanasLIR_CompiledLambda;

typedef struct {
    AnanasString string;
    U64 id;
} AnanasLIR_InternedString;

ERMIS_DECL_HASHSET(AnanasLIR_InternedString, AnanasLIR_StringPoolMap)
ERMIS_DECL_ARRAY(AnanasString, AnanasLIR_StringPoolData)

typedef struct {
    AnanasLIR_StringPoolMap set;
    AnanasLIR_StringPoolData data;
} AnanasLIR_StringPool;

B32 AnanasLIR_StringPoolGet(AnanasLIR_StringPool *pool, U64 id, AnanasString *out);

typedef struct AnanasLIR_Block {
    struct AnanasLIR_Block *parent;
    AnanasLIR_Bytecode bytecode;
    HeliosStringView name;
    AnanasLIR_LocationMap location_map;
} AnanasLIR_Block;

typedef struct {
    HeliosAllocator arena;
    AnanasArena *temp;

    AnanasLIR_StringPool string_pool;

    AnanasLIR_Block *block;
    AnanasLIR_Block *block_pool;

    AnanasLIR_CompiledLambda *lambdas;
    UZ lambdas_count;
    UZ lambdas_capacity;
} AnanasLIR_CompilerContext;

const char *AnanasLIR_OpName(AnanasLIR_Op op);

void AnanasLIR_CompilerContextInit(AnanasLIR_CompilerContext *ctx,
                                   HeliosAllocator arena,
                                   AnanasArena *temp);

typedef struct {
    U8 *bytecode;
    UZ bytecode_count;

    AnanasLIR_StringPool *string_pool;

    AnanasLIR_LocationMap location_map;

    AnanasLIR_CompiledLambda *lambdas;
    UZ lambdas_count;
} AnanasLIR_CompiledModule;

B32 AnanasLIR_CompileProgram(AnanasLIR_CompilerContext *ctx,
                             AnanasValueArray prog,
                             AnanasLIR_CompiledModule *mod);

#endif // ANANAS_LIR_H_
