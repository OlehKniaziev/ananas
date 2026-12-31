#include "lir.h"

const char *AnanasLIR_OpName(AnanasLIR_Op op) {
    switch (op) {
#define X(op) case AnanasLIR_Op_##op: return #op;
        ANANAS_LIR_ENUM_OPS
#undef X
            }

    HELIOS_UNREACHABLE();
}

static void StringPoolInit(HeliosAllocator alloc, AnanasLIR_StringPool *pool) {
    AnanasLIR_StringPoolMapInit(&pool->set, alloc, ERMIS_HASHSET_DEFAULT_CAP);
    AnanasLIR_StringPoolDataInit(&pool->data, alloc, pool->set.capacity);
}

#define DEFAULT_BYTECODE_CAPACITY     512
#define DEFAULT_LOCATION_MAP_CAPACITY (DEFAULT_BYTECODE_CAPACITY / 8)

static AnanasLIR_Block *AllocBlock(AnanasLIR_CompilerContext *ctx,
                                                  HeliosStringView name) {
    AnanasLIR_Block *block = HeliosAlloc(ctx->arena, sizeof(*block));

    AnanasLIR_BytecodeInit(&block->bytecode, ctx->arena, DEFAULT_BYTECODE_CAPACITY);
    AnanasLIR_LocationMapInit(&block->location_map, ctx->arena, DEFAULT_LOCATION_MAP_CAPACITY);

    block->name = name;

    return block;
}

static void BeginBlock(AnanasLIR_CompilerContext *ctx,
                       HeliosStringView name) {
    if (ctx->block_pool != NULL) {
        AnanasLIR_Block *block = ctx->block_pool;

        block->bytecode.count = 0;
        AnanasLIR_LocationMapClear(&block->location_map);

        block->name = name;

        ctx->block_pool = block->parent;
        block->parent = ctx->block;
        ctx->block = block;
    } else {
        AnanasLIR_Block *block = AllocBlock(ctx, name);

        block->parent = ctx->block;
        ctx->block = block;
    }
}

static AnanasLIR_Block *CopyBlock(AnanasLIR_CompilerContext *ctx,
                                  AnanasLIR_Block *block) {
    AnanasLIR_Block *copy = HeliosAlloc(ctx->arena, sizeof(*copy));

    memcpy(copy, block, sizeof(*copy));

    copy->bytecode = AnanasLIR_BytecodeCopy(&block->bytecode);
    copy->location_map = AnanasLIR_LocationMapCopy(&block->location_map);

    return copy;
}

static AnanasLIR_Block *EndBlock(AnanasLIR_CompilerContext *ctx) {
    AnanasLIR_Block *block = ctx->block;
    HELIOS_ASSERT(block != NULL);

    ctx->block = block->parent;
    block->parent = ctx->block_pool;
    ctx->block_pool = block;

    return CopyBlock(ctx, block);
}

void AnanasLIR_CompilerContextInit(AnanasLIR_CompilerContext *ctx,
                                   HeliosAllocator arena,
                                   AnanasArena *temp) {
    memset(ctx, 0, sizeof(*ctx));

    ctx->arena = arena;
    ctx->temp = temp;

    StringPoolInit(ctx->arena, &ctx->string_pool);

    BeginBlock(ctx, HELIOS_SV_LIT("<module top-level>"));
}

static void AppendOp(AnanasLIR_CompilerContext *ctx, void *op, UZ op_size, AnanasToken token) {
    HELIOS_ASSERT(ctx->block != NULL);

    AnanasLIR_Bytecode *bytecode = &ctx->block->bytecode;

    B32 inserted = AnanasLIR_LocationMapInsert(&ctx->block->location_map, bytecode->count, token);
    HELIOS_ASSERT(inserted);

    U8 *op_bytes = (U8 *)op;

    for (UZ byte_idx = 0; byte_idx < op_size; ++byte_idx) {
        U8 byte = op_bytes[byte_idx];
        AnanasLIR_BytecodePush(bytecode, byte);
    }
}

#define APPEND_OP(op, where) do {                               \
        AppendOp(ctx, (void *)&(op), sizeof((op)), (where));    \
    } while (0)

#define APPEND_SIMPLE(op, where) do {           \
        AnanasLIR_Op x = AnanasLIR_Op_##op;     \
        APPEND_OP(x, (where));                  \
    } while (0)

static void AddLambda(AnanasLIR_CompilerContext *ctx, AnanasLIR_CompiledLambda lam) {
    if (ctx->lambdas_count >= ctx->lambdas_capacity) {
        UZ new_cap = ERMIS_ARRAY_GROW_FACTOR(ctx->lambdas_capacity);
        ctx->lambdas = HeliosRealloc(ctx->arena,
                                     ctx->lambdas,
                                     sizeof(lam) * ctx->lambdas_count,
                                     sizeof(lam) * new_cap);
        ctx->lambdas_capacity = new_cap;
    }

    ctx->lambdas[ctx->lambdas_count++] = lam;
}

static B32 AnanasLIR_InternedStringEqual(AnanasLIR_InternedString lhs, AnanasLIR_InternedString rhs) {
    return HeliosStringViewEqual(lhs.string, rhs.string);
}

static U64 AnanasLIR_InternedStringHash(AnanasLIR_InternedString s) {
    return AnanasFnv1Hash(s.string);
}

ERMIS_IMPL_HASHSET(AnanasLIR_InternedString, AnanasLIR_StringPoolMap, AnanasLIR_InternedStringEqual, AnanasLIR_InternedStringHash)
ERMIS_IMPL_ARRAY(AnanasString, AnanasLIR_StringPoolData)
ERMIS_IMPL_ARRAY(U8, AnanasLIR_Bytecode)
ERMIS_IMPL_HASHMAP(UZ, AnanasToken, AnanasLIR_LocationMap, ErmisEqFuncUZ, ErmisHashFuncUZ)

static U64 InternOrGetIdOfString(AnanasLIR_CompilerContext *ctx, AnanasString string) {
    AnanasLIR_InternedString key = {.string = string};
    AnanasLIR_InternedString *existing = AnanasLIR_StringPoolMapFindPtr(&ctx->string_pool.set, key);
    if (existing != NULL) {
        return existing->id;
    }

    AnanasLIR_StringPoolDataPush(&ctx->string_pool.data, string);
    key.id = ctx->string_pool.data.count - 1;
    AnanasLIR_StringPoolMapInsert(&ctx->string_pool.set, key);

    return key.id;
}

B32 AnanasLIR_StringPoolGet(AnanasLIR_StringPool *pool, U64 id, AnanasString *out) {
    if (id >= pool->data.count) {
        return 0;
    }

    AnanasString string = AnanasLIR_StringPoolDataAt(&pool->data, id);

    AnanasLIR_InternedString *interned =
        AnanasLIR_StringPoolMapFindPtr(&pool->set,
                                       (AnanasLIR_InternedString){.string = string});

    HELIOS_VERIFY(interned != NULL);
    HELIOS_VERIFY(interned->id == id);

    *out = string;

    return 1;
}

static B32 CompileValue(AnanasLIR_CompilerContext *ctx, AnanasValue value) {
    switch (value.type) {
    case AnanasValueType_Function:
    case AnanasValueType_Macro:
        HELIOS_TODO();
    case AnanasValueType_Bool: {
        AnanasLIR_OpConst cop = {0};
        cop.op = AnanasLIR_Op_Const;
        cop.kind = AnanasLIR_ConstKind_Bool;
        cop.x = value.u.boolean;
        APPEND_OP(cop, value.token);
        return 1;
    }
    case AnanasValueType_Int: {
        AnanasLIR_OpConst cop = {0};
        cop.op = AnanasLIR_Op_Const;
        cop.kind = AnanasLIR_ConstKind_Int;
        cop.x = value.u.integer;
        APPEND_OP(cop, value.token);
        return 1;
    }
    case AnanasValueType_String: {
        AnanasString string = value.u.string;
        U64 string_id = InternOrGetIdOfString(ctx, string);

        AnanasLIR_OpConst cop = {0};
        cop.op = AnanasLIR_Op_Const;
        cop.kind = AnanasLIR_ConstKind_String;
        cop.x = string_id;
        APPEND_OP(cop, value.token);
        return 1;
    }
    case AnanasValueType_Symbol: {
        AnanasLIR_OpLookup lop = {0};
        lop.op = AnanasLIR_Op_Lookup;
        lop.name = value.u.symbol;
        APPEND_OP(lop, value.token);
        return 1;
    }
    case AnanasValueType_List: {
#define COM_BINOP(op) do {                              \
            HELIOS_ASSERT(args != NULL);                \
                                                        \
            AnanasValue lhs = args->car;                \
            if (!CompileValue(ctx, lhs)) return 0;      \
                                                        \
            HELIOS_ASSERT(args->cdr != NULL);           \
            AnanasValue rhs = args->cdr->car;           \
            if (!CompileValue(ctx, rhs)) return 0;      \
                                                        \
            APPEND_SIMPLE(op, value.token);             \
            return 1;                                   \
        } while (0)

        AnanasList *list = value.u.list;
        HELIOS_ASSERT(list != NULL);

        AnanasValue car_cons = list->car;
        HELIOS_ASSERT(car_cons.type == AnanasValueType_Symbol);

        HeliosStringView sym_name = car_cons.u.symbol;

        AnanasList *args = list->cdr;

        if (HeliosStringViewEqualCStr(sym_name, "var")) {
            HELIOS_ASSERT(args != NULL);

            AnanasValue var_name_cons = args->car;
            HELIOS_ASSERT(var_name_cons.type == AnanasValueType_Symbol);

            HeliosStringView var_name = var_name_cons.u.symbol;

            HELIOS_ASSERT(args->cdr != NULL);

            AnanasValue var_value = args->cdr->car;
            if (!CompileValue(ctx, var_value)) return 0;

            AnanasLIR_OpDefine dop = {0};
            dop.op = AnanasLIR_Op_Define;
            dop.name = var_name;
            APPEND_OP(dop, value.token);
            return 1;
        } else if (HeliosStringViewEqualCStr(sym_name, "set")) {
            HELIOS_ASSERT(args != NULL);

            AnanasValue var_name_cons = args->car;
            HELIOS_ASSERT(var_name_cons.type == AnanasValueType_Symbol);

            HeliosStringView var_name = var_name_cons.u.symbol;

            HELIOS_ASSERT(args->cdr != NULL);

            AnanasValue var_value = args->cdr->car;
            if (!CompileValue(ctx, var_value)) return 0;

            AnanasLIR_OpUpdate iop = {0};
            iop.op = AnanasLIR_Op_Update;
            iop.name = var_name;
            APPEND_OP(iop, value.token);

            return 1;
        } else if (HeliosStringViewEqualCStr(sym_name, "do")) {
            while (args != NULL) {
                if (!CompileValue(ctx, args->car)) return 0;
                args = args->cdr;
            }

            return 1;
        } else if (HeliosStringViewEqualCStr(sym_name, "+")) {
            COM_BINOP(Add);
        } else if (HeliosStringViewEqualCStr(sym_name, "-")) {
            COM_BINOP(Sub);
        } else if (HeliosStringViewEqualCStr(sym_name, "*")) {
            COM_BINOP(Mul);
        } else if (HeliosStringViewEqualCStr(sym_name, "rem")) {
            COM_BINOP(Rem);
        } else if (HeliosStringViewEqualCStr(sym_name, "let")) {
            HELIOS_ASSERT(args != NULL);

            AnanasValue bindings_val = args->car;
            HELIOS_ASSERT(bindings_val.type == AnanasValueType_List);

            APPEND_SIMPLE(PushScope, value.token);

            AnanasList *bindings = bindings_val.u.list;
            while (bindings != NULL) {
                AnanasValue pair_val = bindings->car;
                HELIOS_ASSERT(pair_val.type == AnanasValueType_List);

                AnanasList *pair = pair_val.u.list;
                HELIOS_ASSERT(pair != NULL);
                HELIOS_ASSERT(pair->cdr != NULL);

                AnanasValue binding_name_val = pair->car;
                HELIOS_ASSERT(binding_name_val.type == AnanasValueType_Symbol);

                HeliosStringView binding_name = binding_name_val.u.symbol;

                AnanasValue binding_value = pair->cdr->car;
                if (!CompileValue(ctx, binding_value)) return 0;

                AnanasLIR_OpDefine dop = {0};
                dop.op = AnanasLIR_Op_Define;
                dop.name = binding_name;
                APPEND_OP(dop, pair_val.token);

                bindings = bindings->cdr;
            }

            AnanasList *forms = args->cdr;

            while (forms != NULL) {
                if (!CompileValue(ctx, forms->car)) return 0;
                forms = forms->cdr;
            }

            APPEND_SIMPLE(PopScope, value.token);
            return 1;
        } else if (HeliosStringViewEqualCStr(sym_name, "if")) {
            HELIOS_ASSERT(args != NULL);
            HELIOS_ASSERT(args->cdr != NULL);
            HELIOS_ASSERT(args->cdr->cdr != NULL);

            AnanasLIR_Block *block = ctx->block;
            HELIOS_ASSERT(block != NULL);

            AnanasValue cond = args->car;
            if (!CompileValue(ctx, cond)) return 0;

            UZ cond_jump_consq_offset = block->bytecode.count;
            AnanasLIR_OpCondJmp cond_jump_consq = {0};
            cond_jump_consq.op = AnanasLIR_Op_CondJmp;
            APPEND_OP(cond_jump_consq, value.token);

            AnanasValue alt_val = args->cdr->cdr->car;
            if (!CompileValue(ctx, alt_val)) return 0;

            UZ jump_end_offset = block->bytecode.count;
            AnanasLIR_OpJmp jump_end = {0};
            jump_end.op = AnanasLIR_Op_Jmp;
            APPEND_OP(jump_end, value.token);

            AnanasLIR_OpCondJmp *cond_jump_consq_ptr = (AnanasLIR_OpCondJmp *)(block->bytecode.items + cond_jump_consq_offset);
            cond_jump_consq_ptr->ip = block->bytecode.count;

            AnanasValue consq_val = args->cdr->car;
            if (!CompileValue(ctx, consq_val)) return 0;

            AnanasLIR_OpJmp *jump_end_ptr = (AnanasLIR_OpJmp *)(block->bytecode.items + jump_end_offset);
            jump_end_ptr->ip = block->bytecode.count;

            return 1;
        } else if (HeliosStringViewEqualCStr(sym_name, "lambda")) {
            HELIOS_ASSERT(args != NULL);

            BeginBlock(ctx, HELIOS_SV_LIT("<lambda>"));

            AnanasValue params_val = args->car;
            HELIOS_ASSERT(params_val.type == AnanasValueType_List);
            AnanasList *params_list = params_val.u.list;

            AnanasLIR_CompiledLambda lambda = {0};
            HELIOS_ASSERT(AnanasParseParamsFromList(ctx->arena, params_list, &lambda.params, NULL));

            for (SZ i = (SZ)lambda.params.count - 1; i >= 0; --i) {
                HeliosStringView param_name = lambda.params.names[i];
                AnanasLIR_OpDefine dop = {0};
                dop.op = AnanasLIR_Op_Define;
                dop.name = param_name;
                APPEND_OP(dop, value.token);
            }

            AnanasList *body = args->cdr;
            while (body != NULL) {
                if (!CompileValue(ctx, body->car)) return 0;
                body = body->cdr;
            }

            APPEND_SIMPLE(Return, value.token);

            AnanasLIR_Block *lambda_block = EndBlock(ctx);

            lambda.bytecode = lambda_block->bytecode.items;
            lambda.bytecode_count = lambda_block->bytecode.count;
            lambda.location_map = lambda_block->location_map;

            AnanasLIR_OpLoadLambda lop = {0};
            lop.op = AnanasLIR_Op_LoadLambda;
            lop.index = ctx->lambdas_count;
            APPEND_OP(lop, value.token);

            AddLambda(ctx, lambda);

            return 1;
        } else {
            U32 nargs = 0;

            while (args != NULL) {
                if (!CompileValue(ctx, args->car)) return 0;
                ++nargs;
                args = args->cdr;
            }

            AnanasLIR_OpLookup lop = {0};
            lop.op = AnanasLIR_Op_Lookup;
            lop.name = sym_name;
            APPEND_OP(lop, value.token);

            AnanasLIR_OpCall cop = {0};
            cop.op = AnanasLIR_Op_Call;
            cop.args_count = nargs;
            APPEND_OP(cop, value.token);
            return 1;
        }
    }
    }

#undef COM_BINOP

    HELIOS_UNREACHABLE();
}

B32 AnanasLIR_CompileProgram(AnanasLIR_CompilerContext *ctx, AnanasValueArray prog, AnanasLIR_CompiledModule *mod) {
    for (UZ i = 0; i < prog.count; ++i) {
        AnanasValue value = AnanasValueArrayAt(&prog, i);
        if (!CompileValue(ctx, value)) return 0;
    }

    AnanasLIR_Block *module_block = ctx->block;
    HELIOS_ASSERT(module_block != NULL);

    mod->bytecode = module_block->bytecode.items;
    mod->bytecode_count = module_block->bytecode.count;
    mod->lambdas = ctx->lambdas;
    mod->lambdas_count = ctx->lambdas_count;
    mod->string_pool = &ctx->string_pool;
    mod->location_map = module_block->location_map;

    return 1;
}
