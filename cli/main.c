/* expose fileno()/isatty() under strict -std=c11 on POSIX systems */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "../src/exec.h"
#include "../src/parser.h"
#include "../src/storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#define IS_TTY() _isatty(_fileno(stdin))
#else
#include <unistd.h>
#define IS_TTY() isatty(fileno(stdin))
#endif

/* true when the buffer ends with a top-level ';' (outside strings/comments) */
static bool input_complete(const char *s)
{
    bool in_str = false;
    char last = 0;
    for (const char *p = s; *p; p++) {
        if (in_str) {
            if (*p == '\'') {
                if (p[1] == '\'')
                    p++;
                else
                    in_str = false;
            }
            continue;
        }
        if (*p == '\'') {
            in_str = true;
            last = '\'';
            continue;
        }
        if (p[0] == '-' && p[1] == '-') {
            while (*p && *p != '\n')
                p++;
            if (!*p)
                break;
            continue;
        }
        if (!isspace((unsigned char)*p))
            last = *p;
    }
    return !in_str && last == ';';
}

/* strips trailing spaces from the assembled line and prints it */
static void put_line(char *line, size_t len)
{
    while (len > 0 && line[len - 1] == ' ')
        len--;
    line[len] = 0;
    puts(line);
}

/* renders a Result as a psql-style aligned table (or a plain message) */
static void print_result(const Result *r)
{
    if (!r->is_table) {
        puts(r->msg);
        return;
    }

    size_t width[MAX_COLS];
    for (uint32_t j = 0; j < r->ncols; j++)
        width[j] = strlen(r->cols[j].name);
    for (uint32_t i = 0; i < r->nrows; i++)
        for (uint32_t j = 0; j < r->ncols; j++) {
            size_t l = strlen(r->cells[(size_t)i * r->ncols + j]);
            if (l > width[j])
                width[j] = l;
        }

    char line[MAX_COLS * (MAX_TEXT + 4) + 8];
    size_t pos = 0;
    for (uint32_t j = 0; j < r->ncols; j++) {
        if (j)
            line[pos++] = '|';
        pos += (size_t)snprintf(line + pos, sizeof line - pos, " %-*s ",
                                (int)width[j], r->cols[j].name);
    }
    put_line(line, pos);

    pos = 0;
    for (uint32_t j = 0; j < r->ncols; j++) {
        if (j)
            line[pos++] = '+';
        memset(line + pos, '-', width[j] + 2);
        pos += width[j] + 2;
    }
    put_line(line, pos);

    for (uint32_t i = 0; i < r->nrows; i++) {
        pos = 0;
        for (uint32_t j = 0; j < r->ncols; j++) {
            if (j)
                line[pos++] = '|';
            bool right = r->cols[j].type == COL_INT;
            pos += (size_t)snprintf(line + pos, sizeof line - pos,
                                    right ? " %*s " : " %-*s ",
                                    (int)width[j],
                                    r->cells[(size_t)i * r->ncols + j]);
        }
        put_line(line, pos);
    }

    printf("(%u row%s)\n", r->nrows, r->nrows == 1 ? "" : "s");
}

static void run_sql(Db *db, const char *sql)
{
    char err[256];
    Statement *st = malloc(sizeof *st);
    if (!st) {
        printf("Error: out of memory\n");
        return;
    }
    const char *p = sql;
    for (;;) {
        while (*p && isspace((unsigned char)*p))
            p++;
        if (!*p)
            break;
        const char *rest = parse_statement(p, st, err, sizeof err);
        if (!rest) {
            printf("Error: %s\n", err);
            break;
        }
        if (st->type != STMT_NONE) {
            Result res;
            if (!exec_statement(db, st, &res))
                printf("Error: %s\n", res.msg);
            else if (!db_flush(db, err, sizeof err))
                printf("Error: %s\n", err);
            else
                print_result(&res);
            result_free(&res);
        }
        p = rest;
    }
    free(st);
}

static void print_schema(const TableDef *t)
{
    printf("CREATE TABLE %s (\n", t->name);
    for (uint32_t i = 0; i < t->ncols; i++) {
        const Column *c = &t->cols[i];
        if (c->type == COL_INT)
            printf("  %s INT", c->name);
        else
            printf("  %s TEXT(%u)", c->name, c->text_len);
        printf(i + 1 < t->ncols ? ",\n" : "\n");
    }
    printf(");\n");
}

/* returns true when the REPL should exit */
static bool do_meta(Db *db, char *cmd)
{
    char *arg = cmd;
    while (*arg && !isspace((unsigned char)*arg))
        arg++;
    if (*arg) {
        *arg++ = 0;
        while (isspace((unsigned char)*arg))
            arg++;
    }

    if (sql_ieq(cmd, ".exit") || sql_ieq(cmd, ".quit"))
        return true;

    if (sql_ieq(cmd, ".help")) {
        printf("Meta commands:\n"
               "  .tables          list tables\n"
               "  .schema [name]   show table definitions\n"
               "  .help            this message\n"
               "  .exit            quit\n"
               "SQL (end each statement with ';'):\n"
               "  CREATE TABLE t (id INT, name TEXT(32));\n"
               "  INSERT INTO t VALUES (1, 'ali'), (2, 'veli');\n"
               "  SELECT * FROM t WHERE id >= 2 AND name != 'x';\n"
               "  UPDATE t SET name = 'can' WHERE id = 1;\n"
               "  DELETE FROM t WHERE id = 2;\n"
               "  DROP TABLE t;\n");
        return false;
    }

    if (sql_ieq(cmd, ".tables")) {
        if (db->hdr.num_tables == 0)
            printf("(no tables)\n");
        for (uint32_t i = 0; i < db->hdr.num_tables; i++)
            printf("%s\n", db->hdr.tables[i].name);
        return false;
    }

    if (sql_ieq(cmd, ".schema")) {
        if (*arg) {
            TableDef *t = db_find_table(db, arg);
            if (t)
                print_schema(t);
            else
                printf("Error: no such table '%s'\n", arg);
        } else {
            for (uint32_t i = 0; i < db->hdr.num_tables; i++)
                print_schema(&db->hdr.tables[i]);
        }
        return false;
    }

    printf("Unknown command '%s'. Type .help for help.\n", cmd);
    return false;
}

static char *acc_append(char *acc, size_t *used, size_t *cap, const char *s)
{
    size_t n = strlen(s);
    if (*used + n + 1 > *cap) {
        size_t nc = *cap ? *cap * 2 : 1024;
        while (nc < *used + n + 1)
            nc *= 2;
        char *na = realloc(acc, nc);
        if (!na)
            return acc; /* keep old buffer; line is dropped */
        acc = na;
        *cap = nc;
    }
    memcpy(acc + *used, s, n + 1);
    *used += n;
    return acc;
}

int main(int argc, char **argv)
{
    const char *path = "ambar.db";
    if (argc > 1) {
        if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
            printf("usage: ambar [database-file]\n"
                   "Opens (or creates) the database file and starts a SQL "
                   "REPL.\nDefault file: ambar.db\n");
            return 0;
        }
        path = argv[1];
    }

    char err[256];
    Db *db = db_open(path, err, sizeof err);
    if (!db) {
        fprintf(stderr, "Error: %s\n", err);
        return 1;
    }

    bool tty = IS_TTY() != 0;
    if (tty)
        printf("Ambar v%s - a tiny SQL engine (file: %s)\n"
               "Type .help for help, .exit to quit.\n",
               AMBAR_VERSION, path);

    char line[4096];
    char *acc = NULL;
    size_t used = 0, cap = 0;

    for (;;) {
        if (tty) {
            printf(used ? "  ...> " : "ambar> ");
            fflush(stdout);
        }
        if (!fgets(line, sizeof line, stdin))
            break;

        if (used == 0) {
            char *t = line;
            while (*t && isspace((unsigned char)*t))
                t++;
            if (*t == 0)
                continue;
            if (*t == '.') {
                size_t n = strlen(t);
                while (n > 0 && isspace((unsigned char)t[n - 1]))
                    t[--n] = 0;
                if (do_meta(db, t))
                    break;
                continue;
            }
        }

        acc = acc_append(acc, &used, &cap, line);
        if (input_complete(acc)) {
            run_sql(db, acc);
            used = 0;
        }
    }

    if (used > 0)
        run_sql(db, acc); /* trailing statement without ';' at EOF */

    free(acc);
    db_close(db);
    return 0;
}
