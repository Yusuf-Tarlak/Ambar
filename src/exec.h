#ifndef EXEC_H
#define EXEC_H

#include "parser.h"
#include "storage.h"

/*
 * Outcome of one statement. Non-SELECT statements produce only `msg`
 * ("OK, 3 rows inserted."); SELECT sets is_table and fills the grid:
 * `cells` holds nrows*ncols heap-allocated strings in row-major order.
 * Front-ends (CLI, GUI) decide how to render it.
 */
typedef struct {
    bool     is_table;
    char     msg[256]; /* acknowledgement, or error text when exec fails */
    uint32_t ncols;
    Column   cols[MAX_COLS]; /* column names + types (for alignment) */
    uint32_t nrows;
    char   **cells;
} Result;

/* Executes one parsed statement. Returns false with the error in res->msg.
 * The caller must result_free(res) in either case. */
bool exec_statement(Db *db, Statement *st, Result *res);
void result_free(Result *res);

#endif
