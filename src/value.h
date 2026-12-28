#ifndef ANANAS_VALUE_H_
#define ANANAS_VALUE_H_

#include "astron.h"
#include "common.h"
#include "lexer.h"

typedef enum {
    AnanasValueType_String,
    AnanasValueType_Int,
    AnanasValueType_Bool,
    AnanasValueType_Symbol,
    AnanasValueType_List,
    AnanasValueType_Function,
    AnanasValueType_Macro,
} AnanasValueType;

struct AnanasList;
typedef struct AnanasList AnanasList;

struct AnanasFunction;
typedef struct AnanasFunction AnanasFunction;

struct AnanasMacro;
typedef struct AnanasMacro AnanasMacro;

typedef HeliosStringView AnanasString;
typedef HeliosStringView AnanasSymbol;

typedef S64 AnanasInt;

typedef B8 AnanasBool;

typedef struct {
    AnanasValueType type;
    AnanasToken token;
    union {
        AnanasString string;
        AnanasInt integer;
        AnanasBool boolean;
        AnanasSymbol symbol;
        AnanasList *list;
        AnanasFunction *function;
        AnanasMacro *macro;
    } u;
} AnanasValue;

char *AnanasTypeName(AnanasValueType type);

struct AnanasList {
    AnanasValue car;
    struct AnanasList *cdr;
};

AnanasList *AnanasListCopy(HeliosAllocator arena, AnanasList *list, B32 deep);

struct AnanasEnv;

typedef struct {
    HeliosStringView *names;
    B32 variable;
    UZ count;
} AnanasParams;

B32 AnanasParseParamsFromList(HeliosAllocator,
                              AnanasList *,
                              AnanasParams *,
                              AnanasErrorContext *);

B32 AnanasUnquoteForm(AnanasList *,
                      HeliosAllocator,
                      struct AnanasEnv *,
                      AnanasErrorContext *);

typedef struct {
    AnanasValue *values;
    UZ count;
} AnanasArgs;

static inline AnanasValue AnanasArgAt(AnanasArgs args, UZ idx) {
    HELIOS_VERIFY(args.count > idx);
    return args.values[idx];
}

AnanasValue AnanasListAt(AnanasList *list, UZ idx);

ERMIS_DECL_ARRAY(AnanasValue, AnanasValueArray)

#define ANANAS_DECLARE_NATIVE_FUNCTION(name) B32 name(AnanasList *args, \
                                                      UZ args_count,    \
                                                      AnanasToken where, \
                                                      HeliosAllocator arena, \
                                                      AnanasErrorContext *error_ctx, \
                                                      AnanasValue *result)
#define ANANAS_DEFINE_NATIVE_FUNCTION ANANAS_DECLARE_NATIVE_FUNCTION

#define ANANAS_DECLARE_NATIVE_MACRO ANANAS_DECLARE_NATIVE_FUNCTION
#define ANANAS_DEFINE_NATIVE_MACRO ANANAS_DECLARE_NATIVE_MACRO

#define ANANAS_NATIVE_BAIL_FMT(fmt, ...) do {   \
        AnanasErrorContextMessage(error_ctx,    \
                                  where.row,    \
                                  where.col,    \
                                  fmt,          \
                                  __VA_ARGS__); \
        return 0;                               \
    } while (0)

#define ANANAS_NATIVE_BAIL(msg)  do {           \
        AnanasErrorContextMessage(error_ctx,    \
                                  where.row,    \
                                  where.col,    \
                                  msg);         \
        return 0;                               \
    } while (0)

#define ANANAS_CHECK_ARGS_COUNT(n) do {                                 \
        if (args_count != (n)) {                                        \
            ANANAS_NATIVE_BAIL_FMT("Argument count mismatch: expected %d but got %zu instead", \
                                   (n),                                 \
                                   args_count);                         \
        }                                                               \
    } while (0)

#define ANANAS_CHECK_ARG_TYPE(n, arg_type, name)                        \
    AnanasValue name##_arg = AnanasListAt(args, (n));                   \
    if (name##_arg.type != AnanasValueType_##arg_type) {                \
        ANANAS_NATIVE_BAIL_FMT("Argument type mismatch: expected the '" #name "' argument at position %d to be of type %s but got type %s instead", \
                               (n),                                     \
                               AnanasTypeName(AnanasValueType_##arg_type), \
                               AnanasTypeName(name##_arg.type));        \
    }

#define ANANAS_NATIVE_RETURN(value) do { *result = (value); return 1; } while (0)

typedef B32 (*AnanasNativeFunction)(AnanasList *args,
                                    UZ args_count,
                                    AnanasToken where,
                                    HeliosAllocator allocator,
                                    AnanasErrorContext *error_ctx,
                                    AnanasValue *result);

typedef struct {
    AnanasParams params;
    AnanasList *body;
    struct AnanasEnv *enclosing_env;
} AnanasUserFunction;

struct AnanasFunction {
    B32 is_native;
    union {
        AnanasNativeFunction native;
        AnanasUserFunction user;
    } u;
};

typedef AnanasNativeFunction AnanasNativeMacro;

typedef struct {
    AnanasParams params;
    AnanasList *body;
    struct AnanasEnv *enclosing_env;
} AnanasUserMacro;

struct AnanasMacro {
    B32 is_native;
    union {
        AnanasNativeMacro native;
        AnanasUserMacro user;
    } u;
};

#define ANANAS_BOOL(value) ((AnanasValue) {.type = AnanasValueType_Bool, .u = {.boolean = (value)}})
#define ANANAS_FALSE ANANAS_BOOL(0)
#define ANANAS_TRUE ANANAS_BOOL(1)

UZ AnanasListCount(AnanasList *list);

#endif // ANANAS_VALUE_H_
