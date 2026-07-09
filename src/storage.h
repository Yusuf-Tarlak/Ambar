#ifndef STORAGE_H
#define STORAGE_H

#include "ambar.h"

#include <stdio.h>

/*
 * Single-file database. The file starts with a HEADER_SIZE region holding
 * DbHeader (magic, page count, table catalog). Data page N lives at file
 * offset HEADER_SIZE + N * PAGE_SIZE. Pages are cached in memory and
 * written back by db_flush().
 */
typedef struct {
    FILE     *f;
    DbHeader  hdr;
    bool      hdr_dirty;
    uint8_t **pages; /* lazily loaded page cache, indexed by page number */
    bool     *dirty;
    uint32_t  cache_cap;
} Db;

Db       *db_open(const char *path, char *err, size_t errsz);
void      db_close(Db *db);
uint8_t  *db_page(Db *db, uint32_t idx);     /* NULL on error */
uint32_t  db_alloc_page(Db *db);             /* PAGE_NONE on error */
bool      db_flush(Db *db, char *err, size_t errsz);
TableDef *db_find_table(Db *db, const char *name);

#endif
