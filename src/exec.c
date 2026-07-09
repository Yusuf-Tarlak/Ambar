#include "exec.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Data page layout:  [0..3] next page number   [4..7] row slot count
 *                    then fixed-size row slots.
 * Row slot layout:   [0] deleted flag  [1..7] reserved  [8..15] rowid
 *                    then column data: INT = 8 bytes little int64,
 *                    TEXT(n) = n+1 bytes NUL-terminated.
 */
#define PAGE_HDR 8
#define ROW_HDR  16

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void     wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static size_t col_size(const Column *c)
{
    return c->type == COL_INT ? 8 : (size_t)c->text_len + 1;
}

static size_t col_offset(const TableDef *t, uint32_t idx)
{
    size_t off = ROW_HDR;
    for (uint32_t i = 0; i < idx; i++)
        off += col_size(&t->cols[i]);
    return off;
}

static uint32_t rows_per_page(const TableDef *t)
{
    return (PAGE_SIZE - PAGE_HDR) / t->row_size;
}

static int find_col(const TableDef *t, const char *name)
{
    for (uint32_t i = 0; i < t->ncols; i++)
        if (sql_ieq(t->cols[i].name, name))
            return (int)i;
    return -1;
}

static void fmt_value(const TableDef *t, uint32_t ci, const uint8_t *row,
                      char *buf, size_t bufsz)
{
    const Column *c = &t->cols[ci];
    const uint8_t *src = row + col_offset(t, ci);
    if (c->type == COL_INT) {
        int64_t x;
        memcpy(&x, src, 8);
        snprintf(buf, bufsz, "%" PRId64, x);
    } else {
        snprintf(buf, bufsz, "%s", (const char *)src);
    }
}

/* Validates a literal against the column type and writes it into `row`. */
static bool store_value(const TableDef *t, uint32_t ci, const Value *v,
                        uint8_t *row, char *err, size_t errsz)
{
    const Column *c = &t->cols[ci];
    uint8_t *dst = row + col_offset(t, ci);
    if (c->type == COL_INT) {
        if (v->is_str) {
            snprintf(err, errsz, "column '%s' expects an INT value", c->name);
            return false;
        }
        int64_t x = v->i;
        memcpy(dst, &x, 8);
    } else {
        if (!v->is_str) {
            snprintf(err, errsz, "column '%s' expects a TEXT value", c->name);
            return false;
        }
        size_t len = strlen(v->s);
        if (len > c->text_len) {
            snprintf(err, errsz, "value too long for column '%s' TEXT(%u)",
                     c->name, c->text_len);
            return false;
        }
        memset(dst, 0, c->text_len + 1);
        memcpy(dst, v->s, len);
    }
    return true;
}

/* Maps WHERE condition columns to indices and type-checks the literals. */
static bool resolve_where(const TableDef *t, const Statement *st,
                          int *cidx, char *err, size_t errsz)
{
    for (uint32_t i = 0; i < st->nconds; i++) {
        const Cond *cd = &st->conds[i];
        int ci = find_col(t, cd->col);
        if (ci < 0) {
            snprintf(err, errsz, "no such column '%s'", cd->col);
            return false;
        }
        if (t->cols[ci].type == COL_INT && cd->val.is_str) {
            snprintf(err, errsz,
                     "cannot compare INT column '%s' with a string", cd->col);
            return false;
        }
        if (t->cols[ci].type == COL_TEXT && !cd->val.is_str) {
            snprintf(err, errsz,
                     "cannot compare TEXT column '%s' with a number", cd->col);
            return false;
        }
        cidx[i] = ci;
    }
    return true;
}

static bool row_matches(const TableDef *t, const uint8_t *row,
                        const Statement *st, const int *cidx)
{
    for (uint32_t i = 0; i < st->nconds; i++) {
        const Cond *cd = &st->conds[i];
        const Column *c = &t->cols[cidx[i]];
        const uint8_t *src = row + col_offset(t, (uint32_t)cidx[i]);
        int cmp;
        if (c->type == COL_INT) {
            int64_t x;
            memcpy(&x, src, 8);
            cmp = (x < cd->val.i) ? -1 : (x > cd->val.i) ? 1 : 0;
        } else {
            int r = strcmp((const char *)src, cd->val.s);
            cmp = (r < 0) ? -1 : (r > 0) ? 1 : 0;
        }
        bool hit;
        switch (cd->op) {
        case OP_EQ:  hit = cmp == 0; break;
        case OP_NEQ: hit = cmp != 0; break;
        case OP_LT:  hit = cmp <  0; break;
        case OP_GT:  hit = cmp >  0; break;
        case OP_LE:  hit = cmp <= 0; break;
        default:     hit = cmp >= 0; break; /* OP_GE */
        }
        if (!hit)
            return false;
    }
    return true;
}

static bool exec_create(Db *db, Statement *st, char *err, size_t errsz)
{
    if (db_find_table(db, st->table)) {
        snprintf(err, errsz, "table '%s' already exists", st->table);
        return false;
    }
    if (db->hdr.num_tables >= MAX_TABLES) {
        snprintf(err, errsz, "too many tables (max %d)", MAX_TABLES);
        return false;
    }
    for (uint32_t i = 0; i < st->ncols; i++)
        for (uint32_t j = 0; j < i; j++)
            if (sql_ieq(st->cols[i].name, st->cols[j].name)) {
                snprintf(err, errsz, "duplicate column '%s'",
                         st->cols[i].name);
                return false;
            }

    uint32_t rs = ROW_HDR;
    for (uint32_t i = 0; i < st->ncols; i++)
        rs += (uint32_t)col_size(&st->cols[i]);
    if (rs > PAGE_SIZE - PAGE_HDR) {
        snprintf(err, errsz, "row too large (%u bytes, max %u)",
                 rs, (unsigned)(PAGE_SIZE - PAGE_HDR));
        return false;
    }

    TableDef *t = &db->hdr.tables[db->hdr.num_tables];
    memset(t, 0, sizeof *t);
    snprintf(t->name, sizeof t->name, "%s", st->table);
    t->ncols = st->ncols;
    memcpy(t->cols, st->cols, sizeof t->cols);
    t->row_size = rs;
    t->first_page = PAGE_NONE;
    t->last_page = PAGE_NONE;
    t->next_rowid = 1;
    db->hdr.num_tables++;
    db->hdr_dirty = true;

    printf("Table '%s' created.\n", t->name);
    return true;
}

static bool exec_drop(Db *db, Statement *st, char *err, size_t errsz)
{
    for (uint32_t i = 0; i < db->hdr.num_tables; i++) {
        if (!sql_ieq(db->hdr.tables[i].name, st->table))
            continue;
        /* the table's pages stay in the file as dead space for now;
         * reclaiming them (vacuum / free list) is on the roadmap */
        memmove(&db->hdr.tables[i], &db->hdr.tables[i + 1],
                (db->hdr.num_tables - i - 1) * sizeof(TableDef));
        db->hdr.num_tables--;
        db->hdr_dirty = true;
        printf("Table '%s' dropped.\n", st->table);
        return true;
    }
    snprintf(err, errsz, "no such table '%s'", st->table);
    return false;
}

static bool exec_insert(Db *db, Statement *st, char *err, size_t errsz)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t) {
        snprintf(err, errsz, "no such table '%s'", st->table);
        return false;
    }
    if (st->nvals != t->ncols) {
        snprintf(err, errsz, "table '%s' expects %u values, got %u",
                 t->name, t->ncols, st->nvals);
        return false;
    }

    /* validate every tuple before touching any page, so a failed INSERT
     * inserts nothing at all */
    uint8_t *rows = malloc((size_t)st->ntuples * t->row_size);
    if (!rows) {
        snprintf(err, errsz, "out of memory");
        return false;
    }
    for (uint32_t r = 0; r < st->ntuples; r++) {
        uint8_t *rb = rows + (size_t)r * t->row_size;
        memset(rb, 0, t->row_size);
        for (uint32_t c = 0; c < t->ncols; c++)
            if (!store_value(t, c, &st->vals[r][c], rb, err, errsz)) {
                free(rows);
                return false;
            }
    }

    uint32_t rpp = rows_per_page(t);
    for (uint32_t r = 0; r < st->ntuples; r++) {
        uint8_t *rb = rows + (size_t)r * t->row_size;
        memcpy(rb + 8, &t->next_rowid, 8);

        uint32_t pgno = t->last_page;
        uint8_t *pg = (pgno == PAGE_NONE) ? NULL : db_page(db, pgno);
        if (!pg || rd32(pg + 4) >= rpp) {
            uint32_t np = db_alloc_page(db);
            if (np == PAGE_NONE) {
                snprintf(err, errsz, "out of memory");
                free(rows);
                return false;
            }
            if (pg) {
                wr32(pg, np);
                db->dirty[pgno] = true;
            } else {
                t->first_page = np;
            }
            t->last_page = np;
            pgno = np;
            pg = db_page(db, pgno);
        }
        uint32_t n = rd32(pg + 4);
        memcpy(pg + PAGE_HDR + (size_t)n * t->row_size, rb, t->row_size);
        wr32(pg + 4, n + 1);
        db->dirty[pgno] = true;
        t->next_rowid++;
        db->hdr_dirty = true;
    }
    free(rows);

    printf("OK, %u row%s inserted.\n", st->ntuples,
           st->ntuples == 1 ? "" : "s");
    return true;
}

/* strips trailing spaces from the assembled line and prints it */
static void put_line(char *line, size_t len)
{
    while (len > 0 && line[len - 1] == ' ')
        len--;
    line[len] = 0;
    puts(line);
}

static bool exec_select(Db *db, Statement *st, char *err, size_t errsz)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t) {
        snprintf(err, errsz, "no such table '%s'", st->table);
        return false;
    }

    int pidx[MAX_COLS];
    uint32_t np;
    if (st->star) {
        np = t->ncols;
        for (uint32_t i = 0; i < np; i++)
            pidx[i] = (int)i;
    } else {
        np = st->nsel;
        for (uint32_t i = 0; i < np; i++) {
            pidx[i] = find_col(t, st->sel[i]);
            if (pidx[i] < 0) {
                snprintf(err, errsz, "no such column '%s'", st->sel[i]);
                return false;
            }
        }
    }

    int cidx[MAX_CONDS];
    if (!resolve_where(t, st, cidx, err, errsz))
        return false;

    /* pass 1: column widths and match count */
    size_t width[MAX_COLS];
    for (uint32_t j = 0; j < np; j++)
        width[j] = strlen(t->cols[pidx[j]].name);
    uint64_t nmatch = 0;
    char buf[MAX_TEXT + 32];
    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        if (!pg) {
            snprintf(err, errsz, "I/O error reading page %u", pgno);
            return false;
        }
        uint32_t n = rd32(pg + 4);
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *row = pg + PAGE_HDR + (size_t)i * t->row_size;
            if (row[0] || !row_matches(t, row, st, cidx))
                continue;
            nmatch++;
            for (uint32_t j = 0; j < np; j++) {
                fmt_value(t, (uint32_t)pidx[j], row, buf, sizeof buf);
                size_t l = strlen(buf);
                if (l > width[j])
                    width[j] = l;
            }
        }
        pgno = rd32(pg);
    }

    /* pass 2: print header, separator, rows */
    char line[MAX_COLS * (MAX_TEXT + 4) + 8];
    size_t pos = 0;
    for (uint32_t j = 0; j < np; j++) {
        if (j)
            line[pos++] = '|';
        pos += (size_t)snprintf(line + pos, sizeof line - pos, " %-*s ",
                                (int)width[j], t->cols[pidx[j]].name);
    }
    put_line(line, pos);

    pos = 0;
    for (uint32_t j = 0; j < np; j++) {
        if (j)
            line[pos++] = '+';
        memset(line + pos, '-', width[j] + 2);
        pos += width[j] + 2;
    }
    put_line(line, pos);

    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        uint32_t n = rd32(pg + 4);
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *row = pg + PAGE_HDR + (size_t)i * t->row_size;
            if (row[0] || !row_matches(t, row, st, cidx))
                continue;
            pos = 0;
            for (uint32_t j = 0; j < np; j++) {
                if (j)
                    line[pos++] = '|';
                fmt_value(t, (uint32_t)pidx[j], row, buf, sizeof buf);
                bool right = t->cols[pidx[j]].type == COL_INT;
                pos += (size_t)snprintf(line + pos, sizeof line - pos,
                                        right ? " %*s " : " %-*s ",
                                        (int)width[j], buf);
            }
            put_line(line, pos);
        }
        pgno = rd32(pg);
    }

    printf("(%" PRIu64 " row%s)\n", nmatch, nmatch == 1 ? "" : "s");
    return true;
}

static bool exec_update(Db *db, Statement *st, char *err, size_t errsz)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t) {
        snprintf(err, errsz, "no such table '%s'", st->table);
        return false;
    }

    /* validate assignments up front against a scratch row */
    int sidx[MAX_COLS];
    uint8_t scratch[PAGE_SIZE];
    for (uint32_t i = 0; i < st->nset; i++) {
        sidx[i] = find_col(t, st->set_col[i]);
        if (sidx[i] < 0) {
            snprintf(err, errsz, "no such column '%s'", st->set_col[i]);
            return false;
        }
        if (!store_value(t, (uint32_t)sidx[i], &st->set_val[i], scratch,
                         err, errsz))
            return false;
    }

    int cidx[MAX_CONDS];
    if (!resolve_where(t, st, cidx, err, errsz))
        return false;

    uint64_t count = 0;
    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        if (!pg) {
            snprintf(err, errsz, "I/O error reading page %u", pgno);
            return false;
        }
        uint32_t n = rd32(pg + 4);
        for (uint32_t i = 0; i < n; i++) {
            uint8_t *row = pg + PAGE_HDR + (size_t)i * t->row_size;
            if (row[0] || !row_matches(t, row, st, cidx))
                continue;
            for (uint32_t s = 0; s < st->nset; s++)
                store_value(t, (uint32_t)sidx[s], &st->set_val[s], row,
                            err, errsz); /* already validated */
            db->dirty[pgno] = true;
            count++;
        }
        pgno = rd32(pg);
    }

    printf("OK, %" PRIu64 " row%s updated.\n", count, count == 1 ? "" : "s");
    return true;
}

static bool exec_delete(Db *db, Statement *st, char *err, size_t errsz)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t) {
        snprintf(err, errsz, "no such table '%s'", st->table);
        return false;
    }

    int cidx[MAX_CONDS];
    if (!resolve_where(t, st, cidx, err, errsz))
        return false;

    uint64_t count = 0;
    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        if (!pg) {
            snprintf(err, errsz, "I/O error reading page %u", pgno);
            return false;
        }
        uint32_t n = rd32(pg + 4);
        for (uint32_t i = 0; i < n; i++) {
            uint8_t *row = pg + PAGE_HDR + (size_t)i * t->row_size;
            if (row[0] || !row_matches(t, row, st, cidx))
                continue;
            row[0] = 1;
            db->dirty[pgno] = true;
            count++;
        }
        pgno = rd32(pg);
    }

    printf("OK, %" PRIu64 " row%s deleted.\n", count, count == 1 ? "" : "s");
    return true;
}

bool exec_statement(Db *db, Statement *st, char *err, size_t errsz)
{
    switch (st->type) {
    case STMT_CREATE: return exec_create(db, st, err, errsz);
    case STMT_DROP:   return exec_drop(db, st, err, errsz);
    case STMT_INSERT: return exec_insert(db, st, err, errsz);
    case STMT_SELECT: return exec_select(db, st, err, errsz);
    case STMT_UPDATE: return exec_update(db, st, err, errsz);
    case STMT_DELETE: return exec_delete(db, st, err, errsz);
    default:          return true; /* STMT_NONE */
    }
}
