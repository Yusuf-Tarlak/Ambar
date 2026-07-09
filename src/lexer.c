#include "lexer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void lex_init(Lexer *lx, const char *src)
{
    lx->cur = src;
    lx->err[0] = 0;
    memset(&lx->tok, 0, sizeof lx->tok);
}

bool lex_next(Lexer *lx)
{
    const char *p = lx->cur;

    for (;;) {
        while (*p && isspace((unsigned char)*p))
            p++;
        if (p[0] == '-' && p[1] == '-') { /* -- comment until end of line */
            while (*p && *p != '\n')
                p++;
            continue;
        }
        break;
    }

    Token *t = &lx->tok;
    t->text[0] = 0;
    t->num = 0;

    if (!*p) {
        t->type = T_EOF;
        lx->cur = p;
        return true;
    }

    switch (*p) {
    case '(': t->type = T_LPAREN; lx->cur = p + 1; return true;
    case ')': t->type = T_RPAREN; lx->cur = p + 1; return true;
    case ',': t->type = T_COMMA;  lx->cur = p + 1; return true;
    case ';': t->type = T_SEMI;   lx->cur = p + 1; return true;
    case '*': t->type = T_STAR;   lx->cur = p + 1; return true;
    case '=': t->type = T_EQ;     lx->cur = p + 1; return true;
    case '!':
        if (p[1] == '=') { t->type = T_NEQ; lx->cur = p + 2; return true; }
        snprintf(lx->err, sizeof lx->err, "unexpected character '!'");
        return false;
    case '<':
        if (p[1] == '=') { t->type = T_LE;  lx->cur = p + 2; return true; }
        if (p[1] == '>') { t->type = T_NEQ; lx->cur = p + 2; return true; }
        t->type = T_LT; lx->cur = p + 1; return true;
    case '>':
        if (p[1] == '=') { t->type = T_GE; lx->cur = p + 2; return true; }
        t->type = T_GT; lx->cur = p + 1; return true;
    case '\'': {
        size_t n = 0;
        p++;
        for (;;) {
            if (!*p) {
                snprintf(lx->err, sizeof lx->err, "unterminated string literal");
                return false;
            }
            if (*p == '\'') {
                if (p[1] == '\'') { /* '' escapes a single quote */
                    if (n >= MAX_TEXT) goto too_long;
                    t->text[n++] = '\'';
                    p += 2;
                    continue;
                }
                p++;
                break;
            }
            if (n >= MAX_TEXT) {
            too_long:
                snprintf(lx->err, sizeof lx->err,
                         "string literal too long (max %d)", MAX_TEXT);
                return false;
            }
            t->text[n++] = *p++;
        }
        t->text[n] = 0;
        t->type = T_STRING;
        lx->cur = p;
        return true;
    }
    }

    if (isdigit((unsigned char)*p) ||
        (*p == '-' && isdigit((unsigned char)p[1]))) {
        char *end;
        t->num = strtoll(p, &end, 10);
        t->type = T_NUMBER;
        lx->cur = end;
        return true;
    }

    if (isalpha((unsigned char)*p) || *p == '_') {
        size_t n = 0;
        while (isalnum((unsigned char)*p) || *p == '_') {
            if (n >= MAX_IDENT - 1) {
                snprintf(lx->err, sizeof lx->err,
                         "identifier too long (max %d)", MAX_IDENT - 1);
                return false;
            }
            t->text[n++] = *p++;
        }
        t->text[n] = 0;
        t->type = T_IDENT;
        lx->cur = p;
        return true;
    }

    snprintf(lx->err, sizeof lx->err, "unexpected character '%c'", *p);
    return false;
}
