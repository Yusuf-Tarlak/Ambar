# Ambar

**English** | [Türkçe](README.tr.md)

A small SQL database engine written from scratch in C11. No dependencies,
just the C standard library. "Ambar" is Turkish for granary.

[![CI](https://github.com/Yusuf-Tarlak/Ambar/actions/workflows/ci.yml/badge.svg)](https://github.com/Yusuf-Tarlak/Ambar/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/Yusuf-Tarlak/Ambar)](https://github.com/Yusuf-Tarlak/Ambar/releases/latest)
![Language](https://img.shields.io/badge/language-C11-blue)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey)
[![License](https://img.shields.io/badge/license-MIT-green)](LICENSE)

```
$ ./ambar shop.db
Ambar v0.1.0 - a tiny SQL engine (file: shop.db)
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

The tokenizer, the parser, the executor and the paged single-file storage
format are all implemented by hand. The goal is to understand how databases
like SQLite and PostgreSQL work internally.

## Ambar Studio

The engine is a library with two front-ends: the CLI above, and Ambar
Studio, a native Win32 GUI (also dependency-free) with a table sidebar, a
SQL editor and a result grid. Double-click a table to browse it, press F5
to run a query.

![Ambar Studio](docs/ambar-studio.png)

## Download

Prebuilt Windows binaries are on the
[latest release](https://github.com/Yusuf-Tarlak/Ambar/releases/latest):

- `ambar-studio.exe`: Ambar Studio, the GUI
- `ambar.exe`: the command-line REPL

Both are standalone executables for 64-bit Windows 10/11: no installer and
no runtime to install. They are not code-signed, so Windows SmartScreen may
warn on first launch (More info, then Run anyway). On Linux and macOS,
build from source as described under [Building](#building).

## Features

- Interactive REPL: multi-line statements, `--` comments, aligned result
  tables in the psql style. Also reads SQL from stdin for scripting.
- SQL: `CREATE TABLE`, `DROP TABLE`, multi-row `INSERT`, `SELECT` with
  projection and `WHERE` (`AND` chains; `=`, `!=`, `<`, `>`, `<=`, `>=`),
  `UPDATE`, `DELETE`
- Types: `INT` (64-bit signed) and `TEXT(n)`
- Storage: a single file with 4 KB pages, a table catalog in the header,
  per-table linked page lists, fixed-size row slots
- Dirty pages are flushed after every statement, so data survives restarts
- A multi-row `INSERT` that fails validation inserts nothing
- Meta commands: `.tables`, `.schema`, `.help`, `.exit`

## Building

Any C11 compiler works. With GCC (Linux, macOS, MinGW on Windows):

```
make            # CLI: gcc -std=c11 -O2 src/*.c cli/main.c -o ambar
make test       # runs the test suite
make studio     # Ambar Studio GUI (Windows/MinGW only)
```

On Windows without make, `build.bat` builds both binaries.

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
front-ends: CLI REPL (cli/) and Ambar Studio GUI (gui/)
  parser   (lexer.c, parser.c)   SQL text -> Statement struct
  executor (exec.c)              Statement -> Result (message or grid)
  pager    (storage.c)           page cache over a single file
```

The engine in `src/` never prints anything. `exec_statement()` fills a
`Result` struct (a message, or a grid of cells for `SELECT`) and each
front-end renders it: the CLI as an aligned ASCII table, the GUI as a
ListView.

The database file starts with an 8 KB header that holds the magic number,
the page count and the table catalog (name, columns, first/last page, next
rowid). Data page `N` lives at byte offset `8192 + N * 4096`. Each data
page stores a next-page pointer, a slot count and fixed-size row slots. A
row slot has a deleted flag, a rowid and the column data. `DELETE` only
sets the flag; reclaiming dead space is on the roadmap.

Row sizes are fixed per table (`TEXT(n)` reserves `n+1` bytes), so an
insert appends to the last page and allocates a new page when it is full,
and a scan is a walk down the page list.

## Limitations and roadmap

Every query is currently answered with a full table scan. Planned next
steps, roughly in order:

- B+tree index on rowid, then `PRIMARY KEY` and secondary indexes
- Write-ahead log for crash safety and transactions
- `ORDER BY`, `LIMIT`, aggregate functions (`COUNT`, `SUM`)
- `JOIN`
- `NULL` values
- Free-page list / `VACUUM` (dropped tables currently leave dead pages)
- File locking for concurrent access
- Endianness-independent file format

## Tests

`tests/run_tests.sh` runs the whole pipeline end to end: DDL, DML, error
handling, multi-page tables and persistence across process restarts. CI
runs it on Linux and Windows.

## License

[MIT](LICENSE) (c) 2026 Yusuf Tarlak
