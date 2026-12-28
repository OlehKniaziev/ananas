#include "value.h"

ERMIS_IMPL_ARRAY(AnanasValue, AnanasValueArray)

ERMIS_DECL_ARRAY(HeliosStringView, AnanasParamsArray)
ERMIS_IMPL_ARRAY(HeliosStringView, AnanasParamsArray)

B32 AnanasParseParamsFromList(HeliosAllocator arena_allocator,
                              AnanasList *params_list,
                              AnanasParams *out_params,
                              AnanasErrorContext *error_ctx) {
    AnanasParamsArray params_array;
    AnanasParamsArrayInit(&params_array, arena_allocator, 16);

    out_params->variable = 0;

    while (params_list != NULL) {
        AnanasValue param_value = params_list->car;
        if (param_value.type != AnanasValueType_Symbol) {
            AnanasErrorContextMessage(error_ctx, param_value.token.row, param_value.token.col, "expected a symbol as a parameter name");
            return 0;
        }

        HeliosStringView param = param_value.u.symbol;

        if (HeliosStringViewEqualCStr(param, ".")) {
            if (params_list->cdr == NULL) {
                AnanasErrorContextMessage(error_ctx,
                                          param_value.token.row,
                                          param_value.token.col,
                                          "expected a param name after '.'");
                return 0;
            }

            if (params_list->cdr->cdr != NULL) {
                AnanasErrorContextMessage(error_ctx,
                                          param_value.token.row,
                                          param_value.token.col,
                                          "expected only one parameter name after '.'");
                return 0;
            }

            param_value = params_list->cdr->car;
            if (param_value.type != AnanasValueType_Symbol) {
                AnanasErrorContextMessage(error_ctx,
                                          param_value.token.row,
                                          param_value.token.col,
                                          "expected a symbol as a parameter name");
                return 0;
            }

            param = param_value.u.symbol;
            AnanasParamsArrayPush(&params_array, param);
            out_params->variable = 1;
            break;
        }

        AnanasParamsArrayPush(&params_array, param);

        params_list = params_list->cdr;
    }

    out_params->names = params_array.items;
    out_params->count = params_array.count;

    return 1;
}

B32 AnanasEval(AnanasValue, HeliosAllocator, struct AnanasEnv *, AnanasValue *, AnanasErrorContext *);

B32 AnanasUnquoteForm(AnanasList *args,
                      HeliosAllocator arena,
                      struct AnanasEnv *env,
                      AnanasErrorContext *error_ctx) {
    while (args != NULL) {
        AnanasValue arg = args->car;
        AnanasList *current_args = args;
        args = args->cdr;

        if (arg.type != AnanasValueType_List) continue;

        AnanasList *arg_list = arg.u.list;
        if (arg_list == NULL) continue;
        if (!AnanasUnquoteForm(arg_list, arena, env, error_ctx)) return 0;

        AnanasValue car = arg_list->car;
        if (car.type != AnanasValueType_Symbol) continue;

        HeliosStringView car_symbol = car.u.symbol;
        if (HeliosStringViewEqualCStr(car_symbol, "unquote")) {
            AnanasList *unquote_args = arg_list->cdr;
            if (unquote_args == NULL) {
                AnanasErrorContextMessage(error_ctx, car.token.row, car.token.col, "no argument passed to 'unquote' form");
                return 0;
            }

            if (unquote_args->cdr != NULL) {
                AnanasErrorContextMessage(error_ctx, car.token.row, car.token.col, "'unquote' expects exactly 1 argument");
                return 0;
            }

            AnanasValue unquote_arg = unquote_args->car;
            if (unquote_arg.type == AnanasValueType_List) {
                unquote_arg.u.list = AnanasListCopy(arena, unquote_arg.u.list, 1);
            }
            if (!AnanasEval(unquote_arg, arena, env, &current_args->car, error_ctx)) return 0;
        } else if (HeliosStringViewEqualCStr(car_symbol, "unquote-splice")) {
            AnanasList *unquote_args = arg_list->cdr;
            if (unquote_args == NULL) {
                AnanasErrorContextMessage(error_ctx, car.token.row, car.token.col, "no argument passed to 'unquote-splice' form");
                return 0;
            }

            if (unquote_args->cdr != NULL) {
                AnanasErrorContextMessage(error_ctx, car.token.row, car.token.col, "'unquote-splice' expects exactly 1 argument");
                return 0;
            }

            AnanasValue unquote_arg = unquote_args->car;
            AnanasValue unquoted_form;
            if (!AnanasEval(unquote_arg, arena, env, &unquoted_form, error_ctx)) return 0;

            if (unquoted_form.type != AnanasValueType_List || unquoted_form.u.list == NULL) {
                current_args->car = unquoted_form;
            } else {
                AnanasList *unquoted_list = AnanasListCopy(arena, unquoted_form.u.list, 1);
                if (unquoted_list != NULL) {
                    AnanasList *current_unquoted_list = unquoted_list;
                    while (current_unquoted_list->cdr != NULL) {
                        current_unquoted_list = current_unquoted_list->cdr;
                    }

                    current_unquoted_list->cdr = args;

                    current_args->car = unquoted_list->car;
                    current_args->cdr = unquoted_list->cdr;
                }
            }
        }
    }

    return 1;
}

AnanasList *AnanasListCopy(HeliosAllocator arena, AnanasList *list, B32 deep) {
    AnanasList *out_list = NULL;
    AnanasList *current_out_list = out_list;

    while (list != NULL) {
        AnanasList *l = HeliosAlloc(arena, sizeof(*l));

        if (deep && list->car.type == AnanasValueType_List) {
            AnanasList *list_to_copy = list->car.u.list;
            l->car.type = AnanasValueType_List;
            l->car.u.list = AnanasListCopy(arena, list_to_copy, deep);
        } else {
            l->car = list->car;
        }

        if (out_list == NULL) {
            out_list = l;
            current_out_list = l;
        } else {
            current_out_list->cdr = l;
            current_out_list = l;
        }

        list = list->cdr;
    }

    return out_list;
}

UZ AnanasListCount(AnanasList *list) {
    UZ count = 0;

    while (list) {
        count += 1;
        list = list->cdr;
    }

    return count;
}

AnanasValue AnanasListAt(AnanasList *list, UZ idx) {
    UZ cur = 0;

    while (list != NULL) {
        if (idx == cur) {
            return list->car;
        }

        cur += 1;

        list = list->cdr;
    }

    HELIOS_PANIC_FMT("index %zu is out of range for a list of length %zu", idx, cur);
}

char *AnanasTypeName(AnanasValueType type) {
    switch (type) {
    case AnanasValueType_Int:      return "int";
    case AnanasValueType_String:   return "string";
    case AnanasValueType_Bool:     return "bool";
    case AnanasValueType_Function: return "function";
    case AnanasValueType_Macro:    return "macro";
    case AnanasValueType_List:     return "list";
    case AnanasValueType_Symbol:   return "symbol";
    }

    HELIOS_UNREACHABLE();
}
