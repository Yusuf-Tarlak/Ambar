#include "parser.h"
#include "lexer.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    Lexer  lx;
    char  *err;
    size_t errsz;
    bool   ok;
} P;

static void perr(P *p, const char *fmt, ...)
{
    if (!p->ok)
        return; /* keep the first error */
    p->ok = false;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err, p->errsz, fmt, ap);
    va_end(ap);
}

static Token *cur(P *p) { return &p->lx.tok; }

static bool advance(P *p)
{
    if (!lex_next(&p->lx)) {
        perr(p, "%s", p->lx.err);
        return false;
    }
    return true;
}

static bool accept(P *p, TokType tt)
{
    if (p->ok && cur(p)->type == tt) {
        advance(p);
        return true;
    }
    return false;
}

static bool expect(P *p, TokType tt, const char *what)
{
    if (!p->ok)
        return false;
    if (cur(p)->type != tt) {
        perr(p, "expected %s", what);
        return false;
    }
    return advance(p);
}

static bool is_kw(P *p, const char *kw)
{
    return p->ok && cur(p)->type == T_IDENT && sql_ieq(cur(p)->text, kw);
}

static bool accept_kw(P *p, const char *kw)
{
    if (is_kw(p, kw)) {
        advance(p);
        return true;
    }
    return false;
}

static bool expect_kw(P *p, const char *kw)
{
    if (accept_kw(p, kw))
        return p->ok;
    perr(p, "expected %s", kw);
    return false;
}

static bool ident(P *p, char *out /* MAX_IDENT */)
{
    if (!p->ok)
        return false;
    if (cur(p)->type != T_IDENT) {
        perr(p, "expected an identifier");
        return false;
    }
    /* the lexer already caps identifiers at MAX_IDENT-1 chars */
    snprintf(out, MAX_IDENT, "%.*s", MAX_IDENT - 1, cur(p)->text);
    return advance(p);
}

static bool value(P *p, Value *v)
{
    if (!p->ok)
        return false;
    if (cur(p)->type == T_NUMBER) {
        v->is_str = false;
        v->i = cur(p)->num;
        v->s[0] = 0;
        return advance(p);
    }
    if (cur(p)->type == T_STRING) {
        v->is_str = true;
        v->i = 0;
        snprintf(v->s, sizeof v->s, "%s", cur(p)->text);
        return advance(p);
    }
    perr(p, "expected a number or a 'string' value");
    return false;
}

static void parse_where(P *p, Statement *st)
{
    if (!accept_kw(p, "WHERE"))
        return;
    do {
        if (!p->ok)
            return;
        if (st->nconds >= MAX_CONDS) {
            perr(p, "too many WHERE conditions (max %d)", MAX_CONDS);
            return;
        }
        Cond *c = &st->conds[st->nconds];
        if (!ident(p, c->col))
            return;
        switch (cur(p)->type) {
        case T_EQ:  c->op = OP_EQ;  break;
        case T_NEQ: c->op = OP_NEQ; break;
        case T_LT:  c->op = OP_LT;  break;
        case T_GT:  c->op = OP_GT;  break;
        case T_LE:  c->op = OP_LE;  break;
        case T_GE:  c->op = OP_GE;  break;
        default:
            perr(p, "expected a comparison operator (=, !=, <, >, <=, >=)");
            return;
        }
        if (!advance(p))
            return;
        if (!value(p, &c->val))
            return;
        st->nconds++;
    } while (accept_kw(p, "AND"));
}

static void parse_create(P *p, Statement *st)
{
    st->type = STMT_CREATE;
    expect_kw(p, "TABLE");
    ident(p, st->table);
    expect(p, T_LPAREN, "'('");
    do {
        if (!p->ok)
            return;
        if (st->ncols >= MAX_COLS) {
            perr(p, "too many columns (max %d)", MAX_COLS);
            return;
        }
        Column *c = &st->cols[st->ncols];
        if (!ident(p, c->name))
            return;
        if (accept_kw(p, "INT") || accept_kw(p, "INTEGER")) {
            c->type = COL_INT;
            c->text_len = 0;
        } else if (accept_kw(p, "TEXT")) {
            c->type = COL_TEXT;
            c->text_len = 64; /* default when no length is given */
            if (accept(p, T_LPAREN)) {
                if (!p->ok)
                    return;
                if (cur(p)->type != T_NUMBER ||
                    cur(p)->num < 1 || cur(p)->num > MAX_TEXT) {
                    perr(p, "TEXT length must be 1..%d", MAX_TEXT);
                    return;
                }
                c->text_len = (uint32_t)cur(p)->num;
                if (!advance(p))
                    return;
                expect(p, T_RPAREN, "')'");
            }
        } else {
            perr(p, "expected a column type: INT or TEXT(n)");
            return;
        }
        st->ncols++;
    } while (accept(p, T_COMMA));
    expect(p, T_RPAREN, "')'");
}

static void parse_drop(P *p, Statement *st)
{
    st->type = STMT_DROP;
    expect_kw(p, "TABLE");
    ident(p, st->table);
}

static void parse_insert(P *p, Statement *st)
{
    st->type = STMT_INSERT;
    expect_kw(p, "INTO");
    ident(p, st->table);
    expect_kw(p, "VALUES");
    do {
        if (!p->ok)
            return;
        if (st->ntuples >= MAX_INSERT_ROWS) {
            perr(p, "too many rows in one INSERT (max %d)", MAX_INSERT_ROWS);
            return;
        }
        expect(p, T_LPAREN, "'('");
        uint32_t n = 0;
        do {
            if (!p->ok)
                return;
            if (n >= MAX_COLS) {
                perr(p, "too many values (max %d)", MAX_COLS);
                return;
            }
            if (!value(p, &st->vals[st->ntuples][n]))
                return;
            n++;
        } while (accept(p, T_COMMA));
        expect(p, T_RPAREN, "')'");
        if (st->ntuples == 0)
            st->nvals = n;
        else if (n != st->nvals) {
            perr(p, "all rows must have the same number of values");
            return;
        }
        st->ntuples++;
    } while (accept(p, T_COMMA));
}

static void parse_select(P *p, Statement *st)
{
    st->type = STMT_SELECT;
    if (accept(p, T_STAR)) {
        st->star = true;
    } else {
        do {
            if (!p->ok)
                return;
            if (st->nsel >= MAX_COLS) {
                perr(p, "too many columns (max %d)", MAX_COLS);
                return;
            }
            if (!ident(p, st->sel[st->nsel]))
                return;
            st->nsel++;
        } while (accept(p, T_COMMA));
    }
    expect_kw(p, "FROM");
    ident(p, st->table);
    parse_where(p, st);
}

static void parse_update(P *p, Statement *st)
{
    st->type = STMT_UPDATE;
    ident(p, st->table);
    expect_kw(p, "SET");
    do {
        if (!p->ok)
            return;
        if (st->nset >= MAX_COLS) {
            perr(p, "too many SET assignments (max %d)", MAX_COLS);
            return;
        }
        if (!ident(p, st->set_col[st->nset]))
            return;
        expect(p, T_EQ, "'='");
        if (!value(p, &st->set_val[st->nset]))
            return;
        st->nset++;
    } while (accept(p, T_COMMA));
    parse_where(p, st);
}

static void parse_delete(P *p, Statement *st)
{
    st->type = STMT_DELETE;
    expect_kw(p, "FROM");
    ident(p, st->table);
    parse_where(p, st);
}

const char *parse_statement(const char *sql, Statement *st,
                            char *err, size_t errsz)
{
    memset(st, 0, sizeof *st);
    err[0] = 0;

    P p;
    lex_init(&p.lx, sql);
    p.err = err;
    p.errsz = errsz;
    p.ok = true;

    if (!advance(&p))
        return NULL;
    if (cur(&p)->type == T_EOF)
        return p.lx.cur; /* blank input / trailing comment */
    if (accept(&p, T_SEMI))
        return p.ok ? p.lx.cur : NULL; /* empty statement */

    if      (accept_kw(&p, "CREATE")) parse_create(&p, st);
    else if (accept_kw(&p, "DROP"))   parse_drop(&p, st);
    else if (accept_kw(&p, "INSERT")) parse_insert(&p, st);
    else if (accept_kw(&p, "SELECT")) parse_select(&p, st);
    else if (accept_kw(&p, "UPDATE")) parse_update(&p, st);
    else if (accept_kw(&p, "DELETE")) parse_delete(&p, st);
    else
        perr(&p, "expected CREATE, DROP, INSERT, SELECT, UPDATE or DELETE");

    if (p.ok) {
        if (cur(&p)->type == T_SEMI) {
            if (!advance(&p))
                return NULL;
        } else if (cur(&p)->type != T_EOF) {
            perr(&p, "unexpected input after statement");
        }
    }
    return p.ok ? p.lx.cur : NULL;
}
