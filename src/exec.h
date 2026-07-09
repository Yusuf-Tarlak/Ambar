#ifndef EXEC_H
#define EXEC_H

#include "parser.h"
#include "storage.h"

/* Executes one parsed statement, printing results/acknowledgements to
 * stdout. Returns false with a message in `err` on failure. */
bool exec_statement(Db *db, Statement *st, char *err, size_t errsz);

#endif
