#ifndef PARSER_H
#define PARSER_H

#include "ambar.h"

#define MAX_INSERT_ROWS 16
#define MAX_CONDS       8

typedef enum {
    STMT_NONE = 0,
    STMT_CREATE, STMT_DROP, STMT_INSERT,
    STMT_SELECT, STMT_UPDATE, STMT_DELETE
} StmtType;

typedef enum { OP_EQ, OP_NEQ, OP_LT, OP_GT, OP_LE, OP_GE } CmpOp;

typedef struct {
    bool    is_str;
    int64_t i;
    char    s[MAX_TEXT + 1];
} Value;

typedef struct {
    char  col[MAX_IDENT];
    CmpOp op;
    Value val;
} Cond;

typedef struct {
    StmtType type;
    char     table[MAX_IDENT];

    /* CREATE TABLE */
    uint32_t ncols;
    Column   cols[MAX_COLS];

    /* INSERT */
    uint32_t ntuples;
    uint32_t nvals; /* values per tuple */
    Value    vals[MAX_INSERT_ROWS][MAX_COLS];

    /* SELECT */
    bool     star;
    uint32_t nsel;
    char     sel[MAX_COLS][MAX_IDENT];

    /* UPDATE */
    uint32_t nset;
    char     set_col[MAX_COLS][MAX_IDENT];
    Value    set_val[MAX_COLS];

    /* WHERE (shared by SELECT / UPDATE / DELETE) */
    uint32_t nconds;
    Cond     conds[MAX_CONDS];
} Statement;

/*
 * Parses one statement from `sql`. Returns a pointer just past the parsed
 * statement (so callers can loop over "stmt; stmt; stmt"), or NULL on error
 * with a message in `err`. Empty input yields STMT_NONE.
 */
const char *parse_statement(const char *sql, Statement *st,
                            char *err, size_t errsz);

#endif
