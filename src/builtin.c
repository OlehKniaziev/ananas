#include "builtin.h"
#include "print.h"

#define ERR_FMT(fmt, ...) do {                          \
        AnanasErrorContextMessage(ctx->error,           \
                                  ctx->where,           \
                                  fmt,                  \
                                  __VA_ARGS__);         \
    } while (0)

#define ERR(msg) ERR_FMT("%s", msg)

AnanasString AnanasBuiltinReadFile(AnanasBuiltinContext *ctx, AnanasString path) {
    return HeliosReadEntireFile(ctx->alloc, path);
}

AnanasList *AnanasBuiltinCons(AnanasBuiltinContext *ctx, AnanasValue car, AnanasList *cdr) {
    AnanasList *list = HeliosAlloc(ctx->alloc, sizeof(*list));
    list->car = car;
    list->cdr = cdr;
    return list;
}

// NOTE(oleh): This *is* different from the `AnanasListCopy` procedure, as this does not create
// a deep copy, but rather a shallow one.
AnanasList *AnanasBuiltinList(AnanasBuiltinContext *ctx, AnanasList *args) {
    AnanasList *result_list = NULL;
    AnanasList *current_list = result_list;

    while (args != NULL) {
        AnanasList *list = HeliosAlloc(ctx->alloc, sizeof(*list));
        list->car = args->car;
        if (result_list == NULL) {
            result_list = list;
            current_list = list;
        } else {
            current_list->cdr = list;
            current_list = list;
        }

        args = args->cdr;
    }

    return result_list;
}

AnanasValue AnanasBuiltinCar(AnanasBuiltinContext *ctx, AnanasList *list) {
    if (list == NULL) {
        ERR("attempt to call 'car' on an empty list");
        return (AnanasValue){0};
    }

    return list->car;
}

AnanasList *AnanasBuiltinCdr(AnanasBuiltinContext *ctx, AnanasList *list) {
    if (list == NULL) {
        ERR("attempt to call 'car' on an empty list");
        return NULL;
    }

    return list->cdr;
}

AnanasList *AnanasBuiltinStringSplit(AnanasBuiltinContext *ctx, AnanasString string, AnanasString sep) {
    AnanasList *results_list = NULL;
    AnanasList *current_list = results_list;

    UZ substring_start = 0;
    for (SZ i = 0; i < (SZ)string.count - (SZ)sep.count + 1; ) {
        HeliosStringView s = {.data = &string.data[i], .count = sep.count};
        if (!HeliosStringViewEqual(sep, s)) {
            ++i;
            continue;
        }

        HeliosStringView string_part = {.data = &string.data[substring_start], .count = i - substring_start};

        AnanasList *list = HeliosAlloc(ctx->alloc, sizeof(*list));
        list->car.type = AnanasValueType_String;
        list->car.u.string = string_part;

        if (results_list == NULL) {
            results_list = list;
            current_list = list;
        } else {
            current_list->cdr = list;
            current_list = list;
        }

        substring_start = i + s.count;
        i += s.count;
    }

    HeliosStringView last_string_part = {.data = &string.data[substring_start], .count = string.count - substring_start};

    AnanasList *list = HeliosAlloc(ctx->alloc, sizeof(*list));
    list->car.type = AnanasValueType_String;
    list->car.u.string = last_string_part;

    if (results_list == NULL) {
        results_list = list;
    } else {
        current_list->cdr = list;
    }

    return results_list;
}

static AnanasString ConcatImpl(AnanasBuiltinContext *ctx, AnanasList *values, AnanasValueType expected_type) {
    AnanasDString buf = {0};
    AnanasDStringInit(&buf, ctx->alloc, 1024);

    while (values != NULL) {
        AnanasValue arg = values->car;
        if (arg.type != expected_type) {
            ERR_FMT("expected a value of type %s, got %s instead",
                    AnanasTypeName(expected_type),
                    AnanasTypeName(arg.type));
            return (AnanasString){0};
        }

        HeliosStringView sym = arg.u.symbol;
        for (UZ j = 0; j < sym.count; ++j) {
            AnanasDStringPush(&buf, sym.data[j]);
        }

        values = values->cdr;
    }

    return (AnanasString){.data = buf.items, .count = buf.count};
}

AnanasString AnanasBuiltinConcat(AnanasBuiltinContext *ctx, AnanasList *values) {
    return ConcatImpl(ctx, values, AnanasValueType_String);
}

AnanasSymbol AnanasBuiltinConcatSyms(AnanasBuiltinContext *ctx, AnanasList *syms) {
    if (syms == NULL) {
        ERR("call would produce an empty symbol");
        return (AnanasSymbol){0};
    }

    return ConcatImpl(ctx, syms, AnanasValueType_Symbol);
}

AnanasString AnanasBuiltinSubstring(AnanasBuiltinContext *ctx, AnanasString string, AnanasInt start, AnanasInt count) {
    (void) ctx;

    if (start >= (AnanasInt) string.count) {
        return HELIOS_SV_LIT("");
    }

    count = HELIOS_MAX(count, (AnanasInt) string.count - start);

    return (AnanasString){.data = string.data + start, .count = count};
}

AnanasValue AnanasBuiltinPrint(AnanasBuiltinContext *ctx, AnanasValue value) {
    HeliosStringView string = AnanasPrint(ctx->alloc, value);
    printf(HELIOS_SV_FMT "\n", HELIOS_SV_ARG(string));
    return value;
}

AnanasValue AnanasBuiltinPrintString(AnanasBuiltinContext *ctx, AnanasString s) {
    (void) ctx;

    printf(HELIOS_SV_FMT "\n", HELIOS_SV_ARG(s));
    return (AnanasValue){.type = AnanasValueType_String, .u.string = s};
}

AnanasList *AnanasBuiltinRead(AnanasBuiltinContext *ctx, AnanasString source) {
    HeliosString8Stream source_stream = {0};
    HeliosString8StreamInit(&source_stream, source.data, source.count);

    HeliosStringView read_place = HELIOS_SV_LIT("<read>");
    AnanasLexer lexer = {0};
    AnanasLexerInit(&lexer, &source_stream, read_place);

    AnanasReaderTable reader_table = {0};
    AnanasReaderTableInit(&reader_table, ctx->alloc);

    AnanasList *result_list = NULL;
    AnanasList *current_list = result_list;

    AnanasValue read_result = {0};
    while (AnanasReaderNext(&lexer, &reader_table, ctx->alloc, &read_result, ctx->error)) {
        AnanasList *list = HeliosAlloc(ctx->alloc, sizeof(*list));
        list->car = read_result;

        if (result_list == NULL) {
            result_list = list;
            current_list = list;
        } else {
            current_list->cdr = list;
            current_list = list;
        }
    }

    if (ctx->error->failed) return NULL;

    return result_list;
}

AnanasBool AnanasBuiltinEqual(AnanasValue lhs, AnanasValue rhs) {
    if (lhs.type != rhs.type) return 0;

    switch (lhs.type) {
    case AnanasValueType_Int: return lhs.u.integer == rhs.u.integer;
    case AnanasValueType_Bool: return lhs.u.boolean == rhs.u.boolean;
    case AnanasValueType_String: return HeliosStringViewEqual(lhs.u.string, rhs.u.string);
    case AnanasValueType_Function: return lhs.u.function == rhs.u.function;
    case AnanasValueType_Macro: return lhs.u.macro == rhs.u.macro;
    case AnanasValueType_Symbol: return HeliosStringViewEqual(lhs.u.symbol, rhs.u.symbol);
    case AnanasValueType_List: {
        AnanasList *lhs_list = lhs.u.list;
        AnanasList *rhs_list = rhs.u.list;

        while (lhs_list != NULL) {
            if (rhs_list == NULL) return 0;

            AnanasValue lhs_car = lhs_list->car;
            AnanasValue rhs_car = rhs_list->car;
            if (!AnanasBuiltinEqual(lhs_car, rhs_car)) return 0;

            lhs_list = lhs_list->cdr;
            rhs_list = rhs_list->cdr;
        }

        return rhs_list == NULL;
    }
    }

    HELIOS_UNREACHABLE();
}

AnanasSymbol AnanasBuiltinType(AnanasValue value) {
    const char *type_name = AnanasTypeName(value.type);
    return (AnanasSymbol){.data = (U8 *)type_name, .count = strlen(type_name)};
}

AnanasInt AnanasBuiltinPlus (AnanasInt lhs, AnanasInt rhs) { return lhs + rhs; }
AnanasInt AnanasBuiltinMinus(AnanasInt lhs, AnanasInt rhs) { return lhs - rhs; }
AnanasInt AnanasBuiltinStar (AnanasInt lhs, AnanasInt rhs) { return lhs * rhs; }
AnanasInt AnanasBuiltinRem  (AnanasInt lhs, AnanasInt rhs) { return lhs % rhs; }

AnanasValue AnanasBuiltinError(AnanasBuiltinContext *ctx, AnanasString message) {
    ERR_FMT(HELIOS_SV_FMT, HELIOS_SV_ARG(message));
    return ANANAS_FALSE;
}

AnanasString AnanasBuiltinToString(AnanasBuiltinContext *ctx, AnanasValue value) {
    if (value.type == AnanasValueType_String) {
        return value.u.string;
    }

    return AnanasPrint(ctx->alloc, value);
}
