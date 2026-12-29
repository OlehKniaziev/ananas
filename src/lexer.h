#ifndef ANANAS_LEXER_H_
#define ANANAS_LEXER_H_

#include "astron.h"

#define ANANAS_ENUM_TOKEN_TYPES \
    X(LeftParen) \
    X(RightParen) \
    X(Int) \
    X(String) \
    X(UnclosedString) \
    X(Illegal) \
    X(Symbol) \
    X(ReaderMacro)

typedef enum {
#define X(t) AnanasTokenType_##t,
ANANAS_ENUM_TOKEN_TYPES
#undef X
} AnanasTokenType;

typedef struct {
    AnanasTokenType type;
    HeliosStringView value;
    HeliosStringView place;
    U32 row;
    U32 col;
} AnanasToken;

typedef struct {
    HeliosString8Stream *contents;
    HeliosStringView place;
    U32 row;
    U32 col;
} AnanasLexer;

void AnanasLexerInit(AnanasLexer *lexer, HeliosString8Stream *contents, HeliosStringView place);

B32 AnanasLexerNext(AnanasLexer *lexer, HeliosAllocator allocator, AnanasToken *token);

#endif // ANANAS_LEXER_H_
