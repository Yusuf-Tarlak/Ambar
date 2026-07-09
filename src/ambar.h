#ifndef AMBAR_H
#define AMBAR_H

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AMBAR_VERSION "0.1.0"

#define PAGE_SIZE    4096
#define HEADER_PAGES 2
#define HEADER_SIZE  (PAGE_SIZE * HEADER_PAGES)
#define MAX_TABLES   16
#define MAX_COLS     8
#define MAX_IDENT    32
#define MAX_TEXT     255
#define PAGE_NONE    0xFFFFFFFFu

typedef enum { COL_INT, COL_TEXT } ColType;

typedef struct {
    char     name[MAX_IDENT];
    uint32_t type;     /* ColType */
    uint32_t text_len; /* declared max length for COL_TEXT */
} Column;

typedef struct {
    char     name[MAX_IDENT];
    uint32_t ncols;
    uint32_t first_page;
    uint32_t last_page;
    uint32_t row_size;
    uint64_t next_rowid;
    Column   cols[MAX_COLS];
} TableDef;

typedef struct {
    char     magic[8];
    uint32_t page_size;
    uint32_t num_pages; /* data pages, not counting the header region */
    uint32_t num_tables;
    uint32_t reserved;
    TableDef tables[MAX_TABLES];
} DbHeader;

/* case-insensitive string equality, used for keywords and identifiers */
static inline bool sql_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        a++;
        b++;
    }
    return *a == *b;
}

#endif
