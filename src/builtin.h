#ifndef ANANAS_BUILTIN_H_
#define ANANAS_BUILTIN_H_

#include "value.h"

typedef struct {
    AnanasToken where;
    HeliosAllocator alloc;
    AnanasErrorContext *error;
} AnanasBuiltinContext;

AnanasString AnanasBuiltinReadFile(AnanasBuiltinContext *ctx, AnanasString path);

AnanasList *AnanasBuiltinCons(AnanasBuiltinContext *ctx, AnanasValue car, AnanasList *cdr);
AnanasList *AnanasBuiltinList(AnanasBuiltinContext *ctx, AnanasList *args);
AnanasValue AnanasBuiltinCar (AnanasBuiltinContext *ctx, AnanasList *list);
AnanasList *AnanasBuiltinCdr (AnanasBuiltinContext *ctx, AnanasList *list);

AnanasList *AnanasBuiltinStringSplit(AnanasBuiltinContext *ctx, AnanasString s, AnanasString sep);
AnanasString AnanasBuiltinConcat    (AnanasBuiltinContext *ctx, AnanasList *strings);
AnanasSymbol AnanasBuiltinConcatSyms(AnanasBuiltinContext *ctx, AnanasList *syms);
AnanasString AnanasBuiltinSubstring (AnanasBuiltinContext *ctx, AnanasString s, AnanasInt start, AnanasInt end);

AnanasValue AnanasBuiltinPrint      (AnanasBuiltinContext *ctx, AnanasValue val);
AnanasValue AnanasBuiltinPrintString(AnanasBuiltinContext *ctx, AnanasString s);

AnanasList *AnanasBuiltinRead(AnanasBuiltinContext *ctx, AnanasString s);

AnanasBool AnanasBuiltinEqual(AnanasValue lhs, AnanasValue rhs);

AnanasString AnanasBuiltinType(AnanasValue value);

AnanasInt AnanasBuiltinPlus(AnanasInt lhs, AnanasInt rhs);
AnanasInt AnanasBuiltinMinus(AnanasInt lhs, AnanasInt rhs);
AnanasInt AnanasBuiltinStar(AnanasInt lhs, AnanasInt rhs);
AnanasInt AnanasBuiltinRem(AnanasInt lhs, AnanasInt rhs);

AnanasValue AnanasBuiltinError(AnanasBuiltinContext *ctx, AnanasString msg);

AnanasString AnanasBuiltinToString(AnanasBuiltinContext *ctx, AnanasValue value);

#endif // ANANAS_BUILTIN_H_
