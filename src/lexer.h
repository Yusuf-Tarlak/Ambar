#ifndef LEXER_H
#define LEXER_H

#include "ambar.h"

typedef enum {
    T_EOF, T_IDENT, T_NUMBER, T_STRING,
    T_LPAREN, T_RPAREN, T_COMMA, T_SEMI, T_STAR,
    T_EQ, T_NEQ, T_LT, T_GT, T_LE, T_GE
} TokType;

typedef struct {
    TokType type;
    char    text[MAX_TEXT + 1]; /* identifier or string payload */
    int64_t num;                /* number payload */
} Token;

typedef struct {
    const char *cur;
    Token       tok;
    char        err[128];
} Lexer;

void lex_init(Lexer *lx, const char *src);
bool lex_next(Lexer *lx); /* fills lx->tok; false + lx->err on lex error */

#endif
