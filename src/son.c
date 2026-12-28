#include "son.h"
#include "print.h"

ERMIS_IMPL_ARRAY(AnanasSON_Value *, AnanasSON_ValueArray)

static AnanasSON_Value *NewValue(AnanasSON_CompilerState *cstate,
                               AnanasSON_ValueKind kind,
                               AnanasSON_ValueType type) {
    HeliosAllocator allocator = AnanasArenaToHeliosAllocator(cstate->arena);
    AnanasSON_Value *value = ANANAS_ARENA_STRUCT_ZERO(cstate->arena, AnanasSON_Value);
    value->kind = kind;
    value->type = type;
    AnanasSON_ValueArrayInit(&value->inputs, allocator, 5);
    AnanasSON_ValueArrayInit(&value->outputs, allocator, 5);
    return value;
}

static void AddInput(AnanasSON_Value *value, AnanasSON_Value *input) {
    AnanasSON_ValueArrayPush(&value->inputs, input);
    AnanasSON_ValueArrayPush(&input->outputs, value);
}

static AnanasSON_Value *NewConstantValue(AnanasSON_CompilerState *cstate,
                                         S64 constant) {
    AnanasSON_ValueType value_type = {0};
    value_type.kind = AnanasSON_ValueType_Integer;
    value_type.is_constant = 1;
    value_type.u.const_integer = constant;
    AnanasSON_Value *value = NewValue(cstate, AnanasSON_ValueKind_Const, value_type);

    AddInput(value, cstate->start_value);
    return value;
}

#define TYPE_BOTTOM ((AnanasSON_ValueType) {0})

void AnanasSON_CompilerStateInit(AnanasSON_CompilerState *cstate, AnanasArena *arena) {
    cstate->arena = arena;
    cstate->start_value = NewValue(cstate, AnanasSON_ValueKind_Start, TYPE_BOTTOM);
    cstate->cur_control_value = cstate->start_value;
}

static AnanasSON_ValueType ComputeType(AnanasSON_Value *value) {
#define IBINOP(op) do { \
    AnanasSON_Value *lhs = AnanasSON_ValueArrayAt(&value->inputs, 0); \
    AnanasSON_Value *rhs = AnanasSON_ValueArrayAt(&value->inputs, 1); \
    \
    if (lhs->type.kind == AnanasSON_ValueType_Integer && \
        rhs->type.kind == AnanasSON_ValueType_Integer && \
        lhs->type.is_constant && \
        rhs->type.is_constant) { \
        AnanasSON_ValueType type; \
        type.kind = AnanasSON_ValueType_Integer; \
        type.is_constant = 1; \
        type.u.const_integer = lhs->type.u.const_integer op rhs->type.u.const_integer; \
        return type; \
    } else return (AnanasSON_ValueType) {.kind = AnanasSON_ValueType_Bottom}; \
} while (0)

    switch (value->kind) {
    case AnanasSON_ValueKind_Add: {
        IBINOP(+);
        break;
    }
    case AnanasSON_ValueKind_Sub: {
        IBINOP(-);
        break;
    }
    case AnanasSON_ValueKind_Mul: {
        IBINOP(*);
        break;
    }
    case AnanasSON_ValueKind_Div: {
        IBINOP(/);
        break;
    }
    default: return value->type;
    }
}

static const char *value_kinds_strings[] = {
#define X(t) [AnanasSON_ValueKind_##t] = #t,
    ANANAS_SON_ENUM_VALUE_KINDS
    #undef X
};

static const char *ValueName(AnanasSON_Value *value, HeliosAllocator allocator) {
    const char *prefix = value_kinds_strings[value->kind];

    switch (value->kind) {
    case AnanasSON_ValueKind_Const: {
#define FMT "%s " HELIOS_UZ_FMT
        U32 n = snprintf(NULL, 0, FMT, prefix, value->type.u.const_integer);
        U8 *buf = HeliosAlloc(allocator, n + 1);
        sprintf((char *)buf, FMT, prefix, value->type.u.const_integer);
        #undef FMT

        return (char *)buf;
    }
    case AnanasSON_ValueKind_Lookup:
    case AnanasSON_ValueKind_Define: {
#define FMT "%s " HELIOS_SV_FMT
        U32 n = snprintf(NULL, 0, FMT, prefix, HELIOS_SV_ARG(value->type.u.sym_name));
        U8 *buf = HeliosAlloc(allocator, n + 1);
        sprintf((char *)buf, FMT, prefix, HELIOS_SV_ARG(value->type.u.sym_name));
        #undef FMT

        return (char *)buf;
    }
    default: return prefix;
    }

    HELIOS_UNREACHABLE();
}

static B32 IsControlValue(AnanasSON_Value *value) {
    return value->kind == AnanasSON_ValueKind_Start ||
    value->kind == AnanasSON_ValueKind_Return ||
    value->kind == AnanasSON_ValueKind_Define;
}

static void Kill(AnanasSON_Value *value) {
    if (IsControlValue(value)) return;

    HELIOS_ASSERT(value->outputs.count == 0);

    for (UZ i = 0; i < value->inputs.count; ++i) {
        AnanasSON_Value *input = AnanasSON_ValueArrayAt(&value->inputs, i);

        SZ value_index = -1;
        for (UZ i = 0; i < input->outputs.count; ++i) {
            if (input->outputs.items[i] == value) {
                value_index = i;
                break;
            }
        }

        HELIOS_ASSERT(value_index >= 0);
        AnanasSON_ValueArrayOrderedRemove(&input->outputs, value_index);
        if (input->outputs.count == 0) Kill(input);
    }
}

ERMIS_IMPL_HASHMAP(HeliosStringView, AnanasSON_Value *, AnanasSON_ScopeMap, HeliosStringViewEqual, AnanasFnv1Hash)

static AnanasSON_Value *LookupSymbol(AnanasSON_CompilerState *cstate, HeliosStringView sym) {
    AnanasSON_Scope *scope = cstate->cur_scope;
    while (scope != NULL) {
        AnanasSON_Value *value;
        if (AnanasSON_ScopeMapFind(&scope->map, sym, &value)) return value;
        scope = scope->parent;
    }
    return NULL;
}

static AnanasSON_Value *Peephole(AnanasSON_CompilerState *cstate, AnanasSON_Value *value) {
    AnanasSON_ValueType type = ComputeType(value);
    value->type = type;

    if (value->kind != AnanasSON_ValueKind_Const && value->type.is_constant) {
        HELIOS_ASSERT(value->type.kind == AnanasSON_ValueType_Integer);
        AnanasSON_Value *cvalue = NewConstantValue(cstate, value->type.u.const_integer);
        Kill(value);
        return Peephole(cstate, cvalue);
    }

    if (value->kind == AnanasSON_ValueKind_Lookup) {
        AnanasSON_Value *sym_value = LookupSymbol(cstate, value->type.u.sym_name);
        if (sym_value != NULL) {
            Kill(value);
            return AnanasSON_ValueArrayAt(&sym_value->inputs, 0);
        }
    }

    return value;
}

static void PushScope(AnanasSON_CompilerState *cstate) {
    AnanasSON_Scope *scope = ANANAS_ARENA_STRUCT_ZERO(cstate->arena, AnanasSON_Scope);
    HeliosAllocator allocator = AnanasArenaToHeliosAllocator(cstate->arena);
    AnanasSON_ScopeMapInit(&scope->map, allocator, 37);
    scope->parent = cstate->cur_scope;
    cstate->cur_scope = scope;
}

static void PopScope(AnanasSON_CompilerState *cstate) {
    HELIOS_ASSERT(cstate->cur_scope != NULL);
    cstate->cur_scope = cstate->cur_scope->parent;
}

AnanasSON_Value *AnanasSON_Compile(AnanasSON_CompilerState *cstate, AnanasValue value) {
#define BINOP(k) do { \
AnanasList *args = list->cdr; \
HELIOS_ASSERT(args != NULL); \
HELIOS_ASSERT(args->cdr != NULL); \
\
AnanasValue lhs = args->car; \
AnanasValue rhs = args->cdr->car; \
\
AnanasSON_Value *lhs_value = AnanasSON_Compile(cstate, lhs); \
AnanasSON_Value *rhs_value = AnanasSON_Compile(cstate, rhs); \
\
AnanasSON_Value *value = NewValue(cstate, AnanasSON_ValueKind_##k, TYPE_BOTTOM); \
\
AddInput(value, lhs_value); \
AddInput(value, rhs_value); \
return Peephole(cstate, value); \
    } while (0)

    switch (value.type) {
    case AnanasValueType_Int: return Peephole(cstate, NewConstantValue(cstate, value.u.integer));
    case AnanasValueType_Function:
    case AnanasValueType_Macro:
    case AnanasValueType_Bool:
    case AnanasValueType_String: HELIOS_TODO();
    case AnanasValueType_Symbol: {
        HeliosStringView sym_name = value.u.symbol;
        AnanasSON_ValueType value_type = {0};
        value_type.u.sym_name = sym_name;
        AnanasSON_Value *value = NewValue(cstate, AnanasSON_ValueKind_Lookup, value_type);
        AddInput(value, cstate->cur_control_value);
        return Peephole(cstate, value);
    }
    case AnanasValueType_List: {
        AnanasList *list = value.u.list;
        if (list == NULL) {
            HELIOS_PANIC("cannot compile an empty list");
        }

        AnanasValue car = list->car;
        HELIOS_ASSERT(car.type == AnanasValueType_Symbol);

        HeliosStringView sym = car.u.symbol;
        if (HeliosStringViewEqualCStr(sym, "lambda")) {
            AnanasList *lambda_args_cons = list->cdr;
            HELIOS_ASSERT(lambda_args_cons != NULL);

            AnanasList *lambda_body = lambda_args_cons->cdr;

            HELIOS_ASSERT(lambda_body != NULL);

            PushScope(cstate);

            while (lambda_body->cdr != NULL) {
                AnanasSON_Compile(cstate, lambda_body->car);
                lambda_body = lambda_body->cdr;
            }

            AnanasSON_Value *ret_value_value = AnanasSON_Compile(cstate, lambda_body->car);
            AnanasSON_Value *ret_value = NewValue(cstate, AnanasSON_ValueKind_Return, TYPE_BOTTOM);
            AddInput(ret_value, cstate->cur_control_value);
            AddInput(ret_value, ret_value_value);

            PopScope(cstate);

            return Peephole(cstate, ret_value);
        } else if (HeliosStringViewEqualCStr(sym, "+")) {
            BINOP(Add);
        } else if (HeliosStringViewEqualCStr(sym, "-")) {
            BINOP(Sub);
        } else if (HeliosStringViewEqualCStr(sym, "*")) {
            BINOP(Mul);
        } else if (HeliosStringViewEqualCStr(sym, "/")) {
            BINOP(Div);
        } else if (HeliosStringViewEqualCStr(sym, "var")) {
            AnanasList *args = list->cdr;
            HELIOS_ASSERT(args != NULL);
            HELIOS_ASSERT(args->cdr != NULL);

            AnanasValue var_name_val = args->car;
            HELIOS_ASSERT(var_name_val.type == AnanasValueType_Symbol);
            HeliosStringView var_name = var_name_val.u.symbol;

            AnanasValue var_value_val = args->cdr->car;
            AnanasSON_Value *var_value = AnanasSON_Compile(cstate, var_value_val);

            AnanasSON_ValueType value_type = {0};
            value_type.u.sym_name = var_name;
            AnanasSON_Value *value = NewValue(cstate, AnanasSON_ValueKind_Define, value_type);

            if (!AnanasSON_ScopeMapInsert(&cstate->cur_scope->map, var_name, value)) {
                HELIOS_PANIC_FMT("duplicate var " HELIOS_SV_FMT, HELIOS_SV_ARG(var_name));
            }

            AddInput(value, var_value);

            cstate->cur_control_value = value;
            return Peephole(cstate, value);
        } else {
            HELIOS_PANIC_FMT("cannot compile list with " HELIOS_SV_FMT " as the car", HELIOS_SV_ARG(sym));
        }
    }
    }

    #undef BINOP

    HELIOS_UNREACHABLE();
}

static void FormatValue(AnanasSON_Value *value, HeliosString8 *s) {
    if (value->flags & AnanasSON_ValueFlag_Visited) return;

    const char *color = NULL;
    const char *name = ValueName(value, s->allocator);

    switch (value->kind) {
    case AnanasSON_ValueKind_Define:
    case AnanasSON_ValueKind_Return:
    case AnanasSON_ValueKind_Start: {
        color = "red";
        break;
    }
    case AnanasSON_ValueKind_Lookup:
    case AnanasSON_ValueKind_Add:
    case AnanasSON_ValueKind_Mul:
    case AnanasSON_ValueKind_Sub:
    case AnanasSON_ValueKind_Div:
    case AnanasSON_ValueKind_Const: {
        color = "black";
        break;
    }
    }

    HeliosString8FormatAppend(s, "\"%s\" [color=\"%s\"]; ", name, color);

    for (UZ i = 0; i < value->outputs.count; ++i) {
        AnanasSON_Value *output = AnanasSON_ValueArrayAt(&value->outputs, i);
        const char *output_name = ValueName(output, s->allocator);
        HeliosString8FormatAppend(s, "\"%s\" -> \"%s\"; ", output_name, name);
    }

    for (UZ i = 0; i < value->outputs.count; ++i) {
        AnanasSON_Value *output = AnanasSON_ValueArrayAt(&value->outputs, i);
        FormatValue(output, s);
    }

    value->flags |= AnanasSON_ValueFlag_Visited;
}

void AnanasSON_FormatValueGraphInto(AnanasSON_CompilerState *cstate, HeliosString8 *s) {
    HeliosString8FormatAppend(s, "digraph { graph [dpi=200] [rankdir=\"BT\"]; ");

    FormatValue(cstate->start_value, s);

    HeliosString8FormatAppend(s, "}");
}
