# Ambar

A tiny SQL database engine written from scratch in C11 — no dependencies, no
libraries, just the C standard library. *Ambar* is Turkish for "granary /
storehouse".

[![CI](https://github.com/Yusuf-Tarlak/Ambar/actions/workflows/ci.yml/badge.svg)](https://github.com/Yusuf-Tarlak/Ambar/actions/workflows/ci.yml)

```
$ ./ambar shop.db
Ambar v0.1.0 — a tiny SQL engine (file: shop.db)
Type .help for help, .exit to quit.
ambar> CREATE TABLE products (id INT, name TEXT(30), price INT);
Table 'products' created.
ambar> INSERT INTO products VALUES (1, 'keyboard', 450), (2, 'mouse', 250);
OK, 2 rows inserted.
ambar> SELECT name, price FROM products WHERE price < 300;
 name  | price
-------+-------
 mouse |   250
(1 row)
```

Everything — the SQL tokenizer, the recursive-descent parser, the executor
and the paged single-file storage format — is implemented by hand. The goal
is to understand how databases like SQLite and PostgreSQL actually work
under the hood, one layer at a time.

## Features

- **Interactive REPL** with multi-line statements, `--` comments and
  psql-style aligned result tables; also reads SQL from stdin for scripting
- **SQL**: `CREATE TABLE`, `DROP TABLE`, `INSERT` (multi-row),
  `SELECT` (projection + `WHERE` with `AND` chains and `=`, `!=`, `<`, `>`,
  `<=`, `>=`), `UPDATE`, `DELETE`
- **Types**: `INT` (64-bit signed) and `TEXT(n)`
- **Single-file storage**: 4 KB pages, a table catalog in the file header,
  and per-table linked page lists with fixed-size row slots
- **Durability**: dirty pages are flushed after every statement; reopen the
  file and your data is still there
- **Atomic inserts**: a multi-row `INSERT` that fails validation inserts
  nothing
- Meta commands: `.tables`, `.schema`, `.help`, `.exit`

## Building

Any C11 compiler works. With GCC (Linux, macOS, MinGW on Windows):

```
make            # or: gcc -std=c11 -O2 -Wall -Wextra src/*.c -o ambar
make test       # runs the test suite
```

On Windows without make, run `build.bat`.

## Usage

```
ambar [database-file]     # default: ambar.db
```

The file is created on first use. Pipe SQL in for scripting:

```
$ ./ambar shop.db < seed.sql
```

## How it works

```
 REPL (main.c)
   └─ parser (lexer.c + parser.c)   SQL text → Statement struct
        └─ executor (exec.c)        walks/mutates table pages
             └─ pager (storage.c)   page cache over a single file
```

The database file starts with an 8 KB header holding the magic number, the
page count and the table catalog (name, columns, first/last page, next
rowid). Data page `N` lives at byte offset `8192 + N * 4096`. Each data
page stores a *next page* pointer, a slot count, and fixed-size row slots;
each row slot has a deleted flag, a rowid, and the column data. `DELETE`
just sets the flag — reclaiming dead space is on the roadmap.

Because row sizes are fixed per table (`TEXT(n)` reserves `n+1` bytes),
inserting is "append to the last page, allocate a new one when full", and
scanning is a simple walk down the page list.

## Limitations & roadmap

This is v0.1 — a full table scan answers every query, and that's the point:
each of these is the next thing to learn and build.

- [ ] B+tree index on rowid, then `PRIMARY KEY` / secondary indexes
- [ ] Write-ahead log (WAL) for crash safety and real transactions
- [ ] `ORDER BY`, `LIMIT`, aggregate functions (`COUNT`, `SUM`, ...)
- [ ] `JOIN`
- [ ] `NULL` values
- [ ] Free-page list / `VACUUM` (dropped tables currently leave dead pages)
- [ ] Endianness-independent on-disk format

## Tests

`tests/run_tests.sh` exercises the whole pipeline end-to-end — DDL, DML,
error handling, multi-page tables and persistence across process restarts —
and runs on Linux and Windows in CI.

## License

MIT
