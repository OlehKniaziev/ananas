#include "vm.h"
#include "builtin.h"

ERMIS_IMPL_HASHMAP(HeliosStringView, AnanasVM_Value, AnanasVM_EnvMap, HeliosStringViewEqual, AnanasFnv1Hash)
ERMIS_IMPL_ARRAY(AnanasGC_Entity *, AnanasVM_EntityArray)

static void RunStateInit(AnanasVM_RunState *rs,
                         AnanasVM_RunState *parent,
                         U8 *bytecode,
                         UZ bytecode_count,
                         AnanasLIR_CompiledModule *mod,
                         AnanasLIR_LocationMap *lm) {
    rs->parent = parent;
    rs->mod = mod;
    rs->bytecode = bytecode;
    rs->bytecode_count = bytecode_count;
    rs->ip = 0;
    rs->location_map = lm;
}

#define IS_INT(x) ((x) & 1)
#define TO_INT(x) ((SZ)(x) >> 1)
#define FROM_INT(x) ((AnanasVM_Value)(((UZ)(SZ)(x) << 1) | 1))
#define INT(x) ({ \
    AnanasVM_Value _x = (x); \
    HELIOS_VERIFY(IS_INT(_x)); \
    TO_INT(_x); \
})

#define VM_FALSE ((AnanasVM_Value)0x2)
#define VM_TRUE  ((AnanasVM_Value)0x6)
#define IS_BOOL(x) (((x) == VM_FALSE) || ((x) == VM_TRUE))
#define TO_BOOL(x) ((AnanasBool)((x) == VM_TRUE))
#define FROM_BOOL(x) ({ \
    AnanasVM_Value _res = VM_FALSE; \
    if (x) { \
        _res = VM_TRUE; \
    } \
    _res; \
})

#define VM_NIL ((AnanasVM_Value)0x4)
#define IS_NIL(x) ((x) == VM_NIL)

#define IS_ENTITY(x) ((((x) & 7) == 0) && ((x) != 0))
#define TO_ENTITY(x) ((AnanasGC_Entity *)(x))
#define FROM_ENTITY(x) ({                                       \
            AnanasGC_Entity *_e = (x);                          \
            HELIOS_ASSERT(IS_ENTITY((AnanasVM_Value)_e));       \
            (AnanasVM_Value)_e;                                 \
        })
#define ENTITY(x) ({ \
    AnanasVM_Value _x = (x); \
    HELIOS_VERIFY(IS_ENTITY(_x)); \
    TO_ENTITY(_x); \
})

typedef B32 (*NativeLambda)(AnanasVM *, AnanasVM_RunState *, UZ);

typedef struct {
    B32 is_native;
    union {
        AnanasLIR_CompiledLambda *bytecode;
        NativeLambda native;
    } u;
} LambdaEntity;

typedef struct {
    UZ count;
    U8 data[];
} StringEntity;

typedef struct {
    AnanasVM_Value car;
    AnanasVM_Value cdr;
} ListEntity;

enum {
    LAMBDA_DESCRIPTOR,
    STRING_DESCRIPTOR,
    SYMBOL_DESCRIPTOR,
    LIST_DESCRIPTOR,
};

static void Retain(AnanasVM_Value value) {
    if (IS_ENTITY(value)) {
        AnanasGC_Entity *e = TO_ENTITY(value);
        ++e->rc;
    }
}

static void Release(AnanasVM *vm, AnanasVM_Value value) {
    while (IS_ENTITY(value)) {
        AnanasGC_Entity *e = TO_ENTITY(value);

        HELIOS_VERIFY(e->rc > 0);

        if (e->rc > 1) {
            --e->rc;
            return;
        }

        if (e->descriptor == LIST_DESCRIPTOR) {
            ListEntity *cell = (ListEntity *)e->data;
            AnanasVM_Value car = cell->car;
            AnanasVM_Value cdr = cell->cdr;
            AnanasGC_FreeEntity(vm->allocator, e);
            Release(vm, car);
            value = cdr;
        } else {
            AnanasGC_FreeEntity(vm->allocator, e);
            return;
        }
    }
}

static AnanasVM_Value Pop(AnanasVM *vm) {
    HELIOS_VERIFY(vm->sp > 0);
    --vm->sp;
    AnanasVM_Value value = vm->stack[vm->sp];
    return value;
}

static void Push(AnanasVM *vm, AnanasVM_Value value) {
    HELIOS_VERIFY(vm->sp < ANANAS_VM_STACK_MAX);
    vm->stack[vm->sp] = value;
    ++vm->sp;
    Retain(value);
}

static B32 ValueToBool(AnanasVM_Value val) {
    if (IS_INT(val)) return TO_INT(val) != 0;
    if (IS_BOOL(val)) return TO_BOOL(val);
    return 1;
}

static AnanasValueType VMValueType(AnanasVM_Value val) {
    if (IS_INT(val)) return AnanasValueType_Int;
    if (IS_BOOL(val)) return AnanasValueType_Bool;
    if (IS_NIL(val)) return AnanasValueType_List;

    AnanasGC_Entity *e = ENTITY(val);
    switch (e->descriptor) {
    case LAMBDA_DESCRIPTOR: return AnanasValueType_Function;
    case STRING_DESCRIPTOR: return AnanasValueType_String;
    case SYMBOL_DESCRIPTOR: return AnanasValueType_Symbol;
    case LIST_DESCRIPTOR:   return AnanasValueType_List;
    }

    HELIOS_UNREACHABLE();
}

static HeliosStringView VMValueToStringView(AnanasVM_Value val) {
    AnanasGC_Entity *e = ENTITY(val);
    HELIOS_VERIFY(e->descriptor == STRING_DESCRIPTOR || e->descriptor == SYMBOL_DESCRIPTOR);
    StringEntity *s = (StringEntity *)e->data;
    return (HeliosStringView){.data = s->data, .count = s->count};
}

static AnanasVM_Value MakeStringLikeEntity(AnanasVM *vm,
                                           HeliosStringView sv,
                                           AnanasGC_EntityDescriptor descriptor) {
    UZ alloc_size = sizeof(StringEntity) + sv.count + 1;
    AnanasGC_Entity *e = AnanasGC_AllocEntity(vm->allocator, alloc_size, descriptor);
    StringEntity *s = (StringEntity *)e->data;
    s->count = sv.count;
    memcpy(s->data, sv.data, sv.count);
    return FROM_ENTITY(e);
}

static AnanasVM_Value MakeStringEntity(AnanasVM *vm, HeliosStringView sv) {
    return MakeStringLikeEntity(vm, sv, STRING_DESCRIPTOR);
}

static AnanasVM_Value MakeSymbolEntity(AnanasVM *vm, HeliosStringView sv) {
    return MakeStringLikeEntity(vm, sv, SYMBOL_DESCRIPTOR);
}

static AnanasValue VMValueToAnanasValue(HeliosAllocator alloc, AnanasVM_Value val);

static AnanasList *VMListToAnanasList(HeliosAllocator alloc, AnanasVM_Value val) {
    AnanasList *head = NULL;
    AnanasList *tail = NULL;

    while (!IS_NIL(val)) {
        AnanasGC_Entity *e = ENTITY(val);
        HELIOS_VERIFY(e->descriptor == LIST_DESCRIPTOR);
        ListEntity *cell = (ListEntity *)e->data;

        AnanasList *node = HeliosAlloc(alloc, sizeof(*node));
        node->car = VMValueToAnanasValue(alloc, cell->car);

        if (head == NULL) {
            head = node;
            tail = node;
        } else {
            tail->cdr = node;
            tail = node;
        }

        val = cell->cdr;
    }

    return head;
}

static AnanasList *VMArgsToAnanasList(HeliosAllocator alloc, AnanasVM_Value *args, UZ nargs) {
    AnanasList *head = NULL;
    AnanasList *tail = NULL;

    for (UZ i = 0; i < nargs; ++i) {
        AnanasList *node = HeliosAlloc(alloc, sizeof(*node));
        AnanasVM_Value arg = args[i];
        node->car = VMValueToAnanasValue(alloc, arg);

        if (head == NULL) {
            head = node;
            tail = node;
        } else {
            tail->cdr = node;
            tail = node;
        }
    }

    return head;
}

static AnanasValue VMValueToAnanasValue(HeliosAllocator alloc, AnanasVM_Value val) {
    if (IS_INT(val)) {
        return (AnanasValue){.type = AnanasValueType_Int, .u.integer = TO_INT(val)};
    }
    if (IS_BOOL(val)) {
        return (AnanasValue){.type = AnanasValueType_Bool, .u.boolean = TO_BOOL(val)};
    }
    if (IS_NIL(val)) {
        return (AnanasValue){.type = AnanasValueType_List, .u.list = NULL};
    }

    AnanasGC_Entity *e = ENTITY(val);
    switch (e->descriptor) {
    case STRING_DESCRIPTOR: {
        StringEntity *s = (StringEntity *)e->data;
        return (AnanasValue){
            .type = AnanasValueType_String,
            .u.string = {.data = s->data, .count = s->count},
        };
    }
    case SYMBOL_DESCRIPTOR: {
        StringEntity *s = (StringEntity *)e->data;
        return (AnanasValue){
            .type = AnanasValueType_Symbol,
            .u.symbol = {.data = s->data, .count = s->count},
        };
    }
    case LIST_DESCRIPTOR: {
        AnanasList *list = VMListToAnanasList(alloc, val);
        return (AnanasValue){
            .type = AnanasValueType_List,
            .u.list = list,
        };
    }
    case LAMBDA_DESCRIPTOR: {
        return (AnanasValue){
            .type = AnanasValueType_Function,
            .u.function = (AnanasFunction *)e,
        };
    }
    }

    HELIOS_UNREACHABLE();
}

static AnanasVM_Value AnanasValueToVMValue(AnanasVM *vm, AnanasValue val);

static AnanasVM_Value AnanasListToVMValue(AnanasVM *vm, AnanasList *list) {
    if (list == NULL) return VM_NIL;

    AnanasGC_Entity *head = NULL;
    ListEntity *tail = NULL;

    while (list != NULL) {
        AnanasVM_Value car = AnanasValueToVMValue(vm, list->car);

        AnanasGC_Entity *node = AnanasGC_AllocEntity(vm->allocator, sizeof(ListEntity), LIST_DESCRIPTOR);
        ListEntity *cell = (ListEntity *)node->data;
        cell->car = car;
        cell->cdr = VM_NIL;
        Retain(car);

        if (head == NULL) {
            head = node;
            tail = cell;
        } else {
            AnanasVM_Value node_val = FROM_ENTITY(node);
            tail->cdr = node_val;
            Retain(node_val);
            tail = cell;
        }

        list = list->cdr;
    }

    return FROM_ENTITY(head);
}

static AnanasVM_Value AnanasValueToVMValue(AnanasVM *vm, AnanasValue val) {
    switch (val.type) {
    case AnanasValueType_Int:      return FROM_INT(val.u.integer);
    case AnanasValueType_Bool:     return FROM_BOOL(val.u.boolean);
    case AnanasValueType_String:   return MakeStringEntity(vm, val.u.string);
    case AnanasValueType_Symbol:   return MakeSymbolEntity(vm, val.u.symbol);
    case AnanasValueType_List:     return AnanasListToVMValue(vm, val.u.list);
    case AnanasValueType_Function: return FROM_ENTITY((AnanasGC_Entity *)val.u.function);
    case AnanasValueType_Macro:    HELIOS_UNREACHABLE();
    }

    HELIOS_UNREACHABLE();
}

static void PopArgs(AnanasVM *vm, UZ nargs, HeliosAllocator scratch, AnanasVM_Value **out_args) {
    if (nargs == 0) {
        *out_args = NULL;
        return;
    }

    HELIOS_VERIFY(vm->sp >= nargs);
    vm->sp -= nargs;

    UZ bytes = sizeof(AnanasVM_Value) * nargs;
    AnanasVM_Value *args = HeliosAlloc(scratch, bytes);
    AnanasVM_Value *src = vm->stack + vm->sp;
    memcpy(args, src, bytes);
    *out_args = args;
}

static void ReleaseArgs(AnanasVM *vm, AnanasVM_Value *args, UZ nargs) {
    for (UZ i = 0; i < nargs; ++i) {
        AnanasVM_Value arg = args[i];
        Release(vm, arg);
    }
}

#define DEFAULT_ENV_SIZE 53

static AnanasVM_Env *AllocEnv(AnanasVM *vm) {
    if (vm->env_pool == NULL) {
        AnanasVM_Env *env = HeliosAlloc(vm->allocator, sizeof(AnanasVM_Env));
        env->parent = NULL;
        AnanasVM_EnvMapInit(&env->map, vm->allocator, DEFAULT_ENV_SIZE);
        return env;
    }

    AnanasVM_Env *env = vm->env_pool;
    AnanasVM_EnvMapClear(&env->map);
    vm->env_pool = env->parent;
    env->parent = NULL;
    return env;
}

static void ReturnEnv(AnanasVM *vm, AnanasVM_Env *env) {
    ERMIS_HASHMAP_FOREACH(&env->map, key, value, {
        (void) key;
        Release(vm, value);
    })

    env->parent = vm->env_pool;
    vm->env_pool = env;
}

static AnanasToken ExecutionToken(AnanasVM_RunState *rs) {
    AnanasToken token = {0};
    B32 found = AnanasLIR_LocationMapFind(rs->location_map, rs->ip, &token);
    HELIOS_VERIFY(found);
    return token;
}

#define VM_DEFINE_BUILTIN(name) static B32 VM_##name(AnanasVM *vm, AnanasVM_RunState *rs, UZ nargs)

#define VM_BUILTIN_BEGIN()                                      \
    UZ _saved_scratch_offset = vm->scratch.offset;              \
    HeliosAllocator _scratch = AnanasArenaToHeliosAllocator(&vm->scratch); \
    AnanasVM_Value *_args = NULL;                               \
    PopArgs(vm, nargs, _scratch, &_args)

#define VM_BUILTIN_CLEANUP() do {                               \
        ReleaseArgs(vm, _args, nargs);                          \
        vm->scratch.offset = _saved_scratch_offset;             \
    } while (0)

#define VM_BUILTIN_BAIL_FMT(fmt, ...) do {                      \
        AnanasToken _error_token = ExecutionToken(rs);                  \
        AnanasErrorContextMessage(&vm->error, _error_token, fmt, __VA_ARGS__); \
        VM_BUILTIN_CLEANUP();                                   \
        return 0;                                               \
    } while (0)

#define VM_CHECK_ARGS_COUNT(n) do {                             \
        if (nargs != (n)) {                                     \
            VM_BUILTIN_BAIL_FMT("Argument count mismatch: expected %d but got %zu instead", \
                                (n),                            \
                                nargs);                         \
        }                                                       \
    } while (0)

#define VM_CHECK_ARG_TYPE(n, arg_type, name)                    \
    AnanasVM_Value name##_arg = _args[(n)];                     \
    AnanasValueType name##_type = VMValueType(name##_arg);      \
    if (name##_type != AnanasValueType_##arg_type) {            \
        char *_expected_name = AnanasTypeName(AnanasValueType_##arg_type); \
        char *_actual_name = AnanasTypeName(name##_type);       \
        VM_BUILTIN_BAIL_FMT("Argument type mismatch: expected the '" #name "' argument at position %d to be of type %s but got type %s instead", \
                            (n),                                \
                            _expected_name,                     \
                            _actual_name);                      \
    }

#define VM_BUILTIN_CTX() ({                                             \
            AnanasToken where = ExecutionToken(rs);                   \
            (AnanasBuiltinContext){.where = where, .alloc = _scratch, .error = &vm->error}; \
        })

#define VM_CALL_BUILTIN(res, fn, ...) do {                      \
        AnanasBuiltinContext _ctx = VM_BUILTIN_CTX();           \
        res = AnanasBuiltin##fn(&_ctx, __VA_ARGS__);            \
        if (_ctx.error->failed) {                               \
            VM_BUILTIN_CLEANUP();                               \
            return 0;                                           \
        }                                                       \
    } while (0)

#define VM_BUILTIN_RETURN(value) do {                           \
        Push(vm, (value));                                      \
        VM_BUILTIN_CLEANUP();                                   \
        return 1;                                               \
    } while (0)

VM_DEFINE_BUILTIN(AnanasDoCons) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);
    VM_CHECK_ARG_TYPE(1, List, cdr);

    AnanasVM_Value car_arg = _args[0];
    AnanasValue car = VMValueToAnanasValue(_scratch, car_arg);
    AnanasList *cdr = VMListToAnanasList(_scratch, cdr_arg);

    AnanasList *list = NULL;
    VM_CALL_BUILTIN(list, Cons, car, cdr);

    AnanasVM_Value ret_val = AnanasListToVMValue(vm, list);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoList) {
    VM_BUILTIN_BEGIN();

    AnanasList *args = VMArgsToAnanasList(_scratch, _args, nargs);

    AnanasList *list = NULL;
    VM_CALL_BUILTIN(list, List, args);

    AnanasVM_Value ret_val = AnanasListToVMValue(vm, list);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoCar) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);
    VM_CHECK_ARG_TYPE(0, List, list);

    AnanasList *list = VMListToAnanasList(_scratch, list_arg);

    AnanasValue car = {0};
    VM_CALL_BUILTIN(car, Car, list);

    AnanasVM_Value ret_val = AnanasValueToVMValue(vm, car);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoCdr) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);
    VM_CHECK_ARG_TYPE(0, List, list);

    AnanasList *list = VMListToAnanasList(_scratch, list_arg);

    AnanasList *cdr = NULL;
    VM_CALL_BUILTIN(cdr, Cdr, list);

    AnanasVM_Value ret_val = AnanasListToVMValue(vm, cdr);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoReadFile) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);
    VM_CHECK_ARG_TYPE(0, String, file_name);

    HeliosStringView file_name = VMValueToStringView(file_name_arg);

    AnanasString contents = {0};
    VM_CALL_BUILTIN(contents, ReadFile, file_name);

    AnanasVM_Value ret_val = MakeStringEntity(vm, contents);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoStringSplit) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);
    VM_CHECK_ARG_TYPE(0, String, string);
    VM_CHECK_ARG_TYPE(1, String, separator);

    HeliosStringView string = VMValueToStringView(string_arg);
    HeliosStringView separator = VMValueToStringView(separator_arg);

    AnanasList *parts = NULL;
    VM_CALL_BUILTIN(parts, StringSplit, string, separator);

    AnanasVM_Value ret_val = AnanasListToVMValue(vm, parts);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoConcat) {
    VM_BUILTIN_BEGIN();

    AnanasList *args = VMArgsToAnanasList(_scratch, _args, nargs);

    AnanasString str = {0};
    VM_CALL_BUILTIN(str, Concat, args);

    AnanasVM_Value ret_val = MakeStringEntity(vm, str);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoConcatSyms) {
    VM_BUILTIN_BEGIN();

    AnanasList *args = VMArgsToAnanasList(_scratch, _args, nargs);

    AnanasSymbol sym = {0};
    VM_CALL_BUILTIN(sym, ConcatSyms, args);

    AnanasVM_Value ret_val = MakeSymbolEntity(vm, sym);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoSubstring) {
    VM_BUILTIN_BEGIN();
    if (nargs < 2 || nargs > 3) {
        VM_BUILTIN_BAIL_FMT("expected 2 or 3 arguments, got %zu instead", nargs);
    }

    VM_CHECK_ARG_TYPE(0, String, string);
    VM_CHECK_ARG_TYPE(1, Int, start);

    HeliosStringView string = VMValueToStringView(string_arg);
    AnanasInt start = TO_INT(start_arg);
    AnanasInt count = (AnanasInt)string.count - start;

    if (nargs == 3) {
        VM_CHECK_ARG_TYPE(2, Int, count);
        count = TO_INT(count_arg);
    }

    AnanasString substring = {0};
    VM_CALL_BUILTIN(substring, Substring, string, start, count);

    AnanasVM_Value ret_val = MakeStringEntity(vm, substring);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoPrint) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);

    AnanasVM_Value value_arg = _args[0];
    AnanasValue value = VMValueToAnanasValue(_scratch, value_arg);

    AnanasValue ret = {0};
    VM_CALL_BUILTIN(ret, Print, value);

    AnanasVM_Value ret_val = AnanasValueToVMValue(vm, ret);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoPrintString) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);
    VM_CHECK_ARG_TYPE(0, String, s);

    AnanasString s = VMValueToStringView(s_arg);

    AnanasValue ret = {0};
    VM_CALL_BUILTIN(ret, PrintString, s);

    AnanasVM_Value ret_val = AnanasValueToVMValue(vm, ret);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoRead) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);
    VM_CHECK_ARG_TYPE(0, String, source);

    HeliosStringView source = VMValueToStringView(source_arg);

    AnanasList *forms = NULL;
    VM_CALL_BUILTIN(forms, Read, source);

    AnanasVM_Value ret_val = AnanasListToVMValue(vm, forms);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoEqual) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);

    AnanasVM_Value lhs_arg = _args[0];
    AnanasVM_Value rhs_arg = _args[1];
    AnanasValue lhs = VMValueToAnanasValue(_scratch, lhs_arg);
    AnanasValue rhs = VMValueToAnanasValue(_scratch, rhs_arg);

    AnanasBool equal = AnanasBuiltinEqual(lhs, rhs);

    AnanasVM_Value ret_val = FROM_BOOL(equal);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoType) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);

    AnanasVM_Value arg_val = _args[0];
    AnanasValue arg = VMValueToAnanasValue(_scratch, arg_val);
    AnanasSymbol type = AnanasBuiltinType(arg);

    AnanasVM_Value ret_val = MakeSymbolEntity(vm, type);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoPlus) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);
    VM_CHECK_ARG_TYPE(0, Int, lhs);
    VM_CHECK_ARG_TYPE(1, Int, rhs);

    S64 lhs = TO_INT(lhs_arg);
    S64 rhs = TO_INT(rhs_arg);
    S64 result = AnanasBuiltinPlus(lhs, rhs);

    AnanasVM_Value ret_val = FROM_INT(result);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoMinus) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);
    VM_CHECK_ARG_TYPE(0, Int, lhs);
    VM_CHECK_ARG_TYPE(1, Int, rhs);

    S64 lhs = TO_INT(lhs_arg);
    S64 rhs = TO_INT(rhs_arg);
    S64 result = AnanasBuiltinMinus(lhs, rhs);

    AnanasVM_Value ret_val = FROM_INT(result);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoStar) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);
    VM_CHECK_ARG_TYPE(0, Int, lhs);
    VM_CHECK_ARG_TYPE(1, Int, rhs);

    S64 lhs = TO_INT(lhs_arg);
    S64 rhs = TO_INT(rhs_arg);
    S64 result = AnanasBuiltinStar(lhs, rhs);

    AnanasVM_Value ret_val = FROM_INT(result);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoRem) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(2);
    VM_CHECK_ARG_TYPE(0, Int, lhs);
    VM_CHECK_ARG_TYPE(1, Int, rhs);

    S64 lhs = TO_INT(lhs_arg);
    S64 rhs = TO_INT(rhs_arg);
    S64 result = AnanasBuiltinRem(lhs, rhs);

    AnanasVM_Value ret_val = FROM_INT(result);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoToString) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);

    AnanasVM_Value arg_val = _args[0];
    AnanasValue arg = VMValueToAnanasValue(_scratch, arg_val);

    AnanasString s = {0};
    VM_CALL_BUILTIN(s, ToString, arg);

    AnanasVM_Value ret_val = MakeStringEntity(vm, s);
    VM_BUILTIN_RETURN(ret_val);
}

VM_DEFINE_BUILTIN(AnanasDoError) {
    VM_BUILTIN_BEGIN();
    VM_CHECK_ARGS_COUNT(1);
    VM_CHECK_ARG_TYPE(0, String, msg);

    HeliosStringView msg = VMValueToStringView(msg_arg);

    AnanasValue ret = {0};
    VM_CALL_BUILTIN(ret, Error, msg);

    AnanasVM_Value ret_val = AnanasValueToVMValue(vm, ret);
    VM_BUILTIN_RETURN(ret_val);
}

static AnanasVM_RunState *AllocRunState(AnanasVM *vm,
                                        AnanasVM_RunState *parent,
                                        U8 *bytecode,
                                        UZ bytecode_count,
                                        AnanasLIR_CompiledModule *mod,
                                        AnanasLIR_LocationMap *lm) {
    if (vm->rs_pool == NULL) {
        AnanasVM_RunState *rs = HeliosAlloc(vm->allocator, sizeof(AnanasVM_RunState));
        RunStateInit(rs, parent, bytecode, bytecode_count, mod, lm);
        return rs;
    }

    AnanasVM_RunState *rs = vm->rs_pool;
    vm->rs_pool = rs->parent;
    RunStateInit(rs, parent, bytecode, bytecode_count, mod, lm);
    return rs;
}

static void ReturnRunState(AnanasVM *vm, AnanasVM_RunState *rs) {
    rs->parent = vm->rs_pool;
    vm->rs_pool = rs;
}

static B32 EnvInsert(AnanasVM_Env *env, HeliosStringView name, AnanasVM_Value value) {
    if (IS_ENTITY(value)) {
        AnanasGC_Entity *e = TO_ENTITY(value);
        ++e->rc;
    }

    return AnanasVM_EnvMapInsert(&env->map, name, value);
}

B32 EnvLookup(AnanasVM_Env *env, HeliosStringView name, AnanasVM_Value *value) {
    while (env != NULL) {
        B32 found = AnanasVM_EnvMapFind(&env->map, name, value);
        if (found) return 1;
        env = env->parent;
    }

    return 0;
}

static B32 Run(AnanasVM *vm, AnanasVM_RunState *rs) {
    while (rs->ip < rs->bytecode_count) {
        U8 *op_ptr = rs->bytecode + rs->ip;
        AnanasLIR_Op *op = (AnanasLIR_Op *)op_ptr;
        switch (*op) {
        case AnanasLIR_Op_Add: {
            AnanasVM_Value rhs_val = Pop(vm);
            SZ rhs = INT(rhs_val);
            AnanasVM_Value lhs_val = Pop(vm);
            SZ lhs = INT(lhs_val);
            SZ result = lhs + rhs;
            AnanasVM_Value result_val = FROM_INT(result);
            Push(vm, result_val);
            rs->ip += sizeof(*op);
            break;
        }
        case AnanasLIR_Op_Sub: {
            AnanasVM_Value rhs_val = Pop(vm);
            SZ rhs = INT(rhs_val);
            AnanasVM_Value lhs_val = Pop(vm);
            SZ lhs = INT(lhs_val);
            SZ result = lhs - rhs;
            AnanasVM_Value result_val = FROM_INT(result);
            Push(vm, result_val);
            rs->ip += sizeof(*op);
            break;
        }
        case AnanasLIR_Op_Mul: {
            AnanasVM_Value rhs_val = Pop(vm);
            SZ rhs = INT(rhs_val);
            AnanasVM_Value lhs_val = Pop(vm);
            SZ lhs = INT(lhs_val);
            SZ result = lhs * rhs;
            AnanasVM_Value result_val = FROM_INT(result);
            Push(vm, result_val);
            rs->ip += sizeof(*op);
            break;
        }
        case AnanasLIR_Op_Rem: {
            AnanasVM_Value rhs_val = Pop(vm);
            SZ rhs = INT(rhs_val);
            AnanasVM_Value lhs_val = Pop(vm);
            SZ lhs = INT(lhs_val);
            SZ result = lhs % rhs;
            AnanasVM_Value result_val = FROM_INT(result);
            Push(vm, result_val);
            rs->ip += sizeof(*op);
            break;
        }
        case AnanasLIR_Op_Const: {
            AnanasLIR_OpConst *cop = (AnanasLIR_OpConst *)op;

            AnanasVM_Value const_val = 0;

            switch (cop->kind) {
            case AnanasLIR_ConstKind_Int: {
                const_val = FROM_INT(cop->x);
            } break;
            case AnanasLIR_ConstKind_Bool: {
                const_val = FROM_BOOL(cop->x);
            } break;
            case AnanasLIR_ConstKind_String: {
                AnanasString string = {0};
                B32 found = AnanasLIR_StringPoolGet(rs->mod->string_pool, cop->x, &string);
                HELIOS_ASSERT(found);

                const_val = MakeStringEntity(vm, string);
            } break;
            }

            Push(vm, const_val);

            rs->ip += sizeof(*cop);
            break;
        }
        case AnanasLIR_Op_Define: {
            AnanasLIR_OpDefine *dop = (AnanasLIR_OpDefine *)op;
            AnanasVM_Value value = Pop(vm);
            EnvInsert(vm->env, dop->name, value);
            Release(vm, value);
            rs->ip += sizeof(*dop);
            break;
        }
        case AnanasLIR_Op_Lookup: {
            AnanasLIR_OpLookup *lop = (AnanasLIR_OpLookup *)op;
            AnanasVM_Value value;
            B32 found = EnvLookup(vm->env, lop->name, &value);
            HELIOS_VERIFY(found);
            Push(vm, value);
            rs->ip += sizeof(*lop);
            break;
        }
        case AnanasLIR_Op_Update: {
            AnanasLIR_OpUpdate *uop = (AnanasLIR_OpUpdate *)op;
            AnanasVM_Value value = Pop(vm);
            B32 inserted = EnvInsert(vm->env, uop->name, value);
            HELIOS_VERIFY(!inserted);
            Release(vm, value);
            rs->ip += sizeof(*uop);
            break;
        }
        case AnanasLIR_Op_Jmp: {
            AnanasLIR_OpJmp *jop = (AnanasLIR_OpJmp *)op;
            rs->ip = jop->ip;
            break;
        }
        case AnanasLIR_Op_CondJmp: {
            AnanasLIR_OpCondJmp *jop = (AnanasLIR_OpCondJmp *)op;
            AnanasVM_Value cond_value = Pop(vm);
            B32 cond = ValueToBool(cond_value);
            if (cond) {
                rs->ip = jop->ip;
            } else {
                rs->ip += sizeof(*jop);
            }
            Release(vm, cond_value);
            break;
        }
        case AnanasLIR_Op_PushScope: {
            AnanasVM_Env *env = AllocEnv(vm);
            env->parent = vm->env;
            vm->env = env;
            rs->ip += sizeof(*op);
            break;
        }
        case AnanasLIR_Op_PopScope: {
            HELIOS_VERIFY(vm->env != NULL);
            AnanasVM_Env *env = vm->env;
            vm->env = vm->env->parent;
            ReturnEnv(vm, env);
            rs->ip += sizeof(*op);
            break;
        }
        case AnanasLIR_Op_LoadLambda: {
            AnanasLIR_OpLoadLambda *lop = (AnanasLIR_OpLoadLambda *)op;

            HELIOS_VERIFY(lop->index < rs->mod->lambdas_count);

            LambdaEntity lam = {0};
            lam.is_native = 0;
            lam.u.bytecode = &rs->mod->lambdas[lop->index];

            AnanasGC_Entity *e = AnanasGC_AllocEntity(vm->allocator,
                                                      sizeof(lam),
                                                      LAMBDA_DESCRIPTOR);
            memcpy(e->data, &lam, sizeof(lam));
            AnanasVM_Value lam_val = FROM_ENTITY(e);
            Push(vm, lam_val);

            rs->ip += sizeof(*lop);
            break;
        }
        case AnanasLIR_Op_Return: {
            // TODO(oleh): Push false if the callee did not push anything.
            HELIOS_VERIFY(rs->parent != NULL);
            AnanasVM_RunState *prev_rs = rs;
            rs = prev_rs->parent;
            ReturnRunState(vm, prev_rs);
            break;
        }
        case AnanasLIR_Op_Call: {
            AnanasLIR_OpCall *cop = (AnanasLIR_OpCall *)op;

            AnanasVM_Value lam_value = Pop(vm);
            AnanasGC_Entity *lam_e = ENTITY(lam_value);
            HELIOS_VERIFY(lam_e->descriptor == LAMBDA_DESCRIPTOR);

            rs->ip += sizeof(*cop);

            LambdaEntity *lam_ptr = (LambdaEntity *)lam_e->data;
            LambdaEntity lam = *lam_ptr;
            Release(vm, lam_value);

            if (!lam.is_native) {
                AnanasLIR_CompiledLambda *blam = lam.u.bytecode;
                AnanasVM_RunState *new_rs = AllocRunState(vm, rs, blam->bytecode, blam->bytecode_count, rs->mod, &blam->location_map);
                rs = new_rs;
            } else {
                NativeLambda native = lam.u.native;
                B32 ok = native(vm, rs, cop->args_count);
                if (!ok) return 0;
            }

            break;
        }
        }
    }

    return 1;
}

B32 AnanasVM_ExecModule(AnanasVM *vm, AnanasLIR_CompiledModule *mod) {
    AnanasVM_RunState rs = {0};
    RunStateInit(&rs, NULL, mod->bytecode, mod->bytecode_count, mod, &mod->location_map);
    return Run(vm, &rs);
}

static void EnvInitRoot(AnanasVM_Env *env, HeliosAllocator allocator) {
    env->parent = NULL;
    AnanasVM_EnvMapInit(&env->map, allocator, DEFAULT_ENV_SIZE * 5);

    HeliosStringView true_name = HELIOS_SV_LIT("true");
    EnvInsert(env, true_name, VM_TRUE);
    HeliosStringView false_name = HELIOS_SV_LIT("false");
    EnvInsert(env, false_name, VM_FALSE);

#define X(name, func) do {                                              \
        LambdaEntity lam_e = {0};                                       \
        lam_e.is_native = 1;                                            \
        lam_e.u.native = VM_##func;                                     \
        AnanasGC_Entity *e = AnanasGC_AllocEntity(allocator, sizeof(lam_e), LAMBDA_DESCRIPTOR); \
        memcpy(e->data, &lam_e, sizeof(lam_e));                         \
        AnanasVM_Value lam_val = FROM_ENTITY(e);                        \
        HeliosStringView builtin_name = HELIOS_SV_LIT(name);            \
        EnvInsert(env, builtin_name, lam_val);                          \
    } while (0);
    ANANAS_ENUM_BUILTIN_HANDLERS
#undef X
}

void AnanasVM_Init(AnanasVM *vm, HeliosAllocator allocator) {
    vm->allocator = allocator;

    UZ stack_size = sizeof(*vm->stack) * ANANAS_VM_STACK_MAX;
    vm->stack = HeliosAlloc(allocator, stack_size);
    vm->sp = 0;

    vm->env_pool = NULL;
    vm->env = HeliosAlloc(allocator, sizeof(*vm->env));
    EnvInitRoot(vm->env, allocator);

    vm->rs_pool = NULL;

    AnanasArenaInit(&vm->scratch, 16 * 1024 * 1024);
    memset(vm->error_buf, 0, sizeof(vm->error_buf));
    AnanasErrorContextInit(&vm->error, vm->error_buf, sizeof(vm->error_buf));
}
