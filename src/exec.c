#include "exec.h"

#include <inttypes.h>
#include <stdarg.h>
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

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

void result_free(Result *res)
{
    if (res->cells) {
        for (uint32_t i = 0; i < res->nrows * res->ncols; i++)
            free(res->cells[i]);
        free(res->cells);
    }
    memset(res, 0, sizeof *res);
}

static bool fail(Result *res, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(res->msg, sizeof res->msg, fmt, ap);
    va_end(ap);
    return false;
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
                        uint8_t *row, Result *res)
{
    const Column *c = &t->cols[ci];
    uint8_t *dst = row + col_offset(t, ci);
    if (c->type == COL_INT) {
        if (v->is_str)
            return fail(res, "column '%s' expects an INT value", c->name);
        int64_t x = v->i;
        memcpy(dst, &x, 8);
    } else {
        if (!v->is_str)
            return fail(res, "column '%s' expects a TEXT value", c->name);
        size_t len = strlen(v->s);
        if (len > c->text_len)
            return fail(res, "value too long for column '%s' TEXT(%u)",
                        c->name, c->text_len);
        memset(dst, 0, c->text_len + 1);
        memcpy(dst, v->s, len);
    }
    return true;
}

/* Maps WHERE condition columns to indices and type-checks the literals. */
static bool resolve_where(const TableDef *t, const Statement *st,
                          int *cidx, Result *res)
{
    for (uint32_t i = 0; i < st->nconds; i++) {
        const Cond *cd = &st->conds[i];
        int ci = find_col(t, cd->col);
        if (ci < 0)
            return fail(res, "no such column '%s'", cd->col);
        if (t->cols[ci].type == COL_INT && cd->val.is_str)
            return fail(res, "cannot compare INT column '%s' with a string",
                        cd->col);
        if (t->cols[ci].type == COL_TEXT && !cd->val.is_str)
            return fail(res, "cannot compare TEXT column '%s' with a number",
                        cd->col);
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

static bool exec_create(Db *db, Statement *st, Result *res)
{
    if (db_find_table(db, st->table))
        return fail(res, "table '%s' already exists", st->table);
    if (db->hdr.num_tables >= MAX_TABLES)
        return fail(res, "too many tables (max %d)", MAX_TABLES);
    for (uint32_t i = 0; i < st->ncols; i++)
        for (uint32_t j = 0; j < i; j++)
            if (sql_ieq(st->cols[i].name, st->cols[j].name))
                return fail(res, "duplicate column '%s'", st->cols[i].name);

    uint32_t rs = ROW_HDR;
    for (uint32_t i = 0; i < st->ncols; i++)
        rs += (uint32_t)col_size(&st->cols[i]);
    if (rs > PAGE_SIZE - PAGE_HDR)
        return fail(res, "row too large (%u bytes, max %u)",
                    rs, (unsigned)(PAGE_SIZE - PAGE_HDR));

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

    snprintf(res->msg, sizeof res->msg, "Table '%s' created.", t->name);
    return true;
}

static bool exec_drop(Db *db, Statement *st, Result *res)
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
        snprintf(res->msg, sizeof res->msg, "Table '%s' dropped.", st->table);
        return true;
    }
    return fail(res, "no such table '%s'", st->table);
}

static bool exec_insert(Db *db, Statement *st, Result *res)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t)
        return fail(res, "no such table '%s'", st->table);
    if (st->nvals != t->ncols)
        return fail(res, "table '%s' expects %u values, got %u",
                    t->name, t->ncols, st->nvals);

    /* validate every tuple before touching any page, so a failed INSERT
     * inserts nothing at all */
    uint8_t *rows = malloc((size_t)st->ntuples * t->row_size);
    if (!rows)
        return fail(res, "out of memory");
    for (uint32_t r = 0; r < st->ntuples; r++) {
        uint8_t *rb = rows + (size_t)r * t->row_size;
        memset(rb, 0, t->row_size);
        for (uint32_t c = 0; c < t->ncols; c++)
            if (!store_value(t, c, &st->vals[r][c], rb, res)) {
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
                free(rows);
                return fail(res, "out of memory");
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

    snprintf(res->msg, sizeof res->msg, "OK, %u row%s inserted.",
             st->ntuples, st->ntuples == 1 ? "" : "s");
    return true;
}

static bool exec_select(Db *db, Statement *st, Result *res)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t)
        return fail(res, "no such table '%s'", st->table);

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
            if (pidx[i] < 0)
                return fail(res, "no such column '%s'", st->sel[i]);
        }
    }

    int cidx[MAX_CONDS];
    if (!resolve_where(t, st, cidx, res))
        return false;

    res->is_table = true;
    res->ncols = np;
    for (uint32_t j = 0; j < np; j++)
        res->cols[j] = t->cols[pidx[j]];

    uint32_t cap = 0;
    char buf[MAX_TEXT + 32];
    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        if (!pg)
            return fail(res, "I/O error reading page %u", pgno);
        uint32_t n = rd32(pg + 4);
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *row = pg + PAGE_HDR + (size_t)i * t->row_size;
            if (row[0] || !row_matches(t, row, st, cidx))
                continue;
            if (res->nrows >= cap) {
                cap = cap ? cap * 2 : 64;
                char **nc = realloc(res->cells,
                                    (size_t)cap * np * sizeof *nc);
                if (!nc)
                    return fail(res, "out of memory");
                res->cells = nc;
            }
            for (uint32_t j = 0; j < np; j++) {
                fmt_value(t, (uint32_t)pidx[j], row, buf, sizeof buf);
                char *cell = xstrdup(buf);
                if (!cell)
                    return fail(res, "out of memory");
                res->cells[(size_t)res->nrows * np + j] = cell;
            }
            res->nrows++;
        }
        pgno = rd32(pg);
    }
    return true;
}

static bool exec_update(Db *db, Statement *st, Result *res)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t)
        return fail(res, "no such table '%s'", st->table);

    /* validate assignments up front against a scratch row */
    int sidx[MAX_COLS];
    uint8_t scratch[PAGE_SIZE];
    for (uint32_t i = 0; i < st->nset; i++) {
        sidx[i] = find_col(t, st->set_col[i]);
        if (sidx[i] < 0)
            return fail(res, "no such column '%s'", st->set_col[i]);
        if (!store_value(t, (uint32_t)sidx[i], &st->set_val[i], scratch, res))
            return false;
    }

    int cidx[MAX_CONDS];
    if (!resolve_where(t, st, cidx, res))
        return false;

    uint64_t count = 0;
    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        if (!pg)
            return fail(res, "I/O error reading page %u", pgno);
        uint32_t n = rd32(pg + 4);
        for (uint32_t i = 0; i < n; i++) {
            uint8_t *row = pg + PAGE_HDR + (size_t)i * t->row_size;
            if (row[0] || !row_matches(t, row, st, cidx))
                continue;
            for (uint32_t s = 0; s < st->nset; s++)
                store_value(t, (uint32_t)sidx[s], &st->set_val[s], row,
                            res); /* already validated */
            db->dirty[pgno] = true;
            count++;
        }
        pgno = rd32(pg);
    }

    snprintf(res->msg, sizeof res->msg, "OK, %" PRIu64 " row%s updated.",
             count, count == 1 ? "" : "s");
    return true;
}

static bool exec_delete(Db *db, Statement *st, Result *res)
{
    TableDef *t = db_find_table(db, st->table);
    if (!t)
        return fail(res, "no such table '%s'", st->table);

    int cidx[MAX_CONDS];
    if (!resolve_where(t, st, cidx, res))
        return false;

    uint64_t count = 0;
    for (uint32_t pgno = t->first_page; pgno != PAGE_NONE;) {
        uint8_t *pg = db_page(db, pgno);
        if (!pg)
            return fail(res, "I/O error reading page %u", pgno);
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

    snprintf(res->msg, sizeof res->msg, "OK, %" PRIu64 " row%s deleted.",
             count, count == 1 ? "" : "s");
    return true;
}

bool exec_statement(Db *db, Statement *st, Result *res)
{
    memset(res, 0, sizeof *res);
    switch (st->type) {
    case STMT_CREATE: return exec_create(db, st, res);
    case STMT_DROP:   return exec_drop(db, st, res);
    case STMT_INSERT: return exec_insert(db, st, res);
    case STMT_SELECT: return exec_select(db, st, res);
    case STMT_UPDATE: return exec_update(db, st, res);
    case STMT_DELETE: return exec_delete(db, st, res);
    default:          return true; /* STMT_NONE */
    }
}
