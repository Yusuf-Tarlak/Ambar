#include "storage.h"

#include <stdlib.h>
#include <string.h>

#define DB_MAGIC "AMBARDB1"

static bool ensure_cap(Db *db, uint32_t need)
{
    if (need <= db->cache_cap)
        return true;
    uint32_t cap = db->cache_cap ? db->cache_cap : 8;
    while (cap < need)
        cap *= 2;
    uint8_t **np = realloc(db->pages, cap * sizeof *np);
    if (!np)
        return false;
    db->pages = np;
    bool *nd = realloc(db->dirty, cap * sizeof *nd);
    if (!nd)
        return false;
    db->dirty = nd;
    memset(db->pages + db->cache_cap, 0,
           (cap - db->cache_cap) * sizeof *db->pages);
    memset(db->dirty + db->cache_cap, 0,
           (cap - db->cache_cap) * sizeof *db->dirty);
    db->cache_cap = cap;
    return true;
}

Db *db_open(const char *path, char *err, size_t errsz)
{
    Db *db = calloc(1, sizeof *db);
    if (!db) {
        snprintf(err, errsz, "out of memory");
        return NULL;
    }

    bool fresh = false;
    db->f = fopen(path, "r+b");
    if (db->f) {
        fseek(db->f, 0, SEEK_END);
        long size = ftell(db->f);
        fseek(db->f, 0, SEEK_SET);
        if (size == 0) {
            fresh = true;
        } else if (fread(&db->hdr, sizeof db->hdr, 1, db->f) != 1 ||
                   memcmp(db->hdr.magic, DB_MAGIC, 8) != 0 ||
                   db->hdr.page_size != PAGE_SIZE) {
            snprintf(err, errsz, "'%s' is not a valid ambar database", path);
            fclose(db->f);
            free(db);
            return NULL;
        }
    } else {
        db->f = fopen(path, "w+b");
        if (!db->f) {
            snprintf(err, errsz, "cannot open '%s'", path);
            free(db);
            return NULL;
        }
        fresh = true;
    }

    if (fresh) {
        memset(&db->hdr, 0, sizeof db->hdr);
        memcpy(db->hdr.magic, DB_MAGIC, 8);
        db->hdr.page_size = PAGE_SIZE;
        db->hdr_dirty = true;
    }

    if (!ensure_cap(db, db->hdr.num_pages > 8 ? db->hdr.num_pages : 8)) {
        snprintf(err, errsz, "out of memory");
        fclose(db->f);
        free(db);
        return NULL;
    }
    return db;
}

void db_close(Db *db)
{
    if (!db)
        return;
    char err[64];
    db_flush(db, err, sizeof err); /* best effort */
    for (uint32_t i = 0; i < db->cache_cap; i++)
        free(db->pages[i]);
    free(db->pages);
    free(db->dirty);
    fclose(db->f);
    free(db);
}

uint8_t *db_page(Db *db, uint32_t idx)
{
    if (idx >= db->hdr.num_pages || !ensure_cap(db, idx + 1))
        return NULL;
    if (!db->pages[idx]) {
        uint8_t *pg = calloc(1, PAGE_SIZE);
        if (!pg)
            return NULL;
        if (fseek(db->f, (long)HEADER_SIZE + (long)idx * PAGE_SIZE,
                  SEEK_SET) == 0) {
            /* a short read means the page was never flushed; keep zeros */
            size_t n = fread(pg, PAGE_SIZE, 1, db->f);
            (void)n;
        }
        db->pages[idx] = pg;
    }
    return db->pages[idx];
}

uint32_t db_alloc_page(Db *db)
{
    uint32_t idx = db->hdr.num_pages;
    if (!ensure_cap(db, idx + 1))
        return PAGE_NONE;
    uint8_t *pg = calloc(1, PAGE_SIZE);
    if (!pg)
        return PAGE_NONE;
    uint32_t none = PAGE_NONE;
    memcpy(pg, &none, 4); /* next-page pointer */
    db->pages[idx] = pg;
    db->dirty[idx] = true;
    db->hdr.num_pages = idx + 1;
    db->hdr_dirty = true;
    return idx;
}

bool db_flush(Db *db, char *err, size_t errsz)
{
    if (db->hdr_dirty) {
        uint8_t buf[HEADER_SIZE] = {0};
        memcpy(buf, &db->hdr, sizeof db->hdr);
        if (fseek(db->f, 0, SEEK_SET) != 0 ||
            fwrite(buf, HEADER_SIZE, 1, db->f) != 1) {
            snprintf(err, errsz, "failed to write database header");
            return false;
        }
        db->hdr_dirty = false;
    }
    for (uint32_t i = 0; i < db->hdr.num_pages && i < db->cache_cap; i++) {
        if (!db->dirty[i])
            continue;
        if (fseek(db->f, (long)HEADER_SIZE + (long)i * PAGE_SIZE,
                  SEEK_SET) != 0 ||
            fwrite(db->pages[i], PAGE_SIZE, 1, db->f) != 1) {
            snprintf(err, errsz, "failed to write page %u", i);
            return false;
        }
        db->dirty[i] = false;
    }
    fflush(db->f);
    return true;
}

TableDef *db_find_table(Db *db, const char *name)
{
    for (uint32_t i = 0; i < db->hdr.num_tables; i++)
        if (sql_ieq(db->hdr.tables[i].name, name))
            return &db->hdr.tables[i];
    return NULL;
}
