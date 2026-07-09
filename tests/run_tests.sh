#!/usr/bin/env bash
# Ambar test suite. Usage: bash tests/run_tests.sh [path-to-binary]
set -u

BIN="${1:-./ambar}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

pass=0
fail=0

check() { # name expected actual
    if [ "$2" = "$3" ]; then
        pass=$((pass + 1))
        echo "ok   - $1"
    else
        fail=$((fail + 1))
        echo "FAIL - $1"
        echo "  --- expected ---"
        printf '%s\n' "$2" | sed 's/^/  /'
        echo "  --- actual ---"
        printf '%s\n' "$3" | sed 's/^/  /'
    fi
}

run() { # dbfile, sql on stdin; strip CR so Windows builds compare cleanly
    "$BIN" "$TMP/$1" | tr -d '\r'
}

# --- create / insert / select ---------------------------------------------
actual="$(run t1.db <<'EOF'
CREATE TABLE users (id INT, name TEXT(20));
INSERT INTO users VALUES (1, 'ali'), (2, 'veli'), (3, 'ayse');
SELECT * FROM users;
EOF
)"
expected="Table 'users' created.
OK, 3 rows inserted.
 id | name
----+------
  1 | ali
  2 | veli
  3 | ayse
(3 rows)"
check "create + insert + select *" "$expected" "$actual"

# --- projection + WHERE ----------------------------------------------------
actual="$(run t1.db <<'EOF'
SELECT name FROM users WHERE id >= 2;
SELECT id FROM users WHERE name != 'veli' AND id < 3;
EOF
)"
expected=" name
------
 veli
 ayse
(2 rows)
 id
----
  1
(1 row)"
check "projection + WHERE + AND" "$expected" "$actual"

# --- update ----------------------------------------------------------------
actual="$(run t1.db <<'EOF'
UPDATE users SET name = 'mehmet' WHERE id = 1;
SELECT name FROM users WHERE id = 1;
EOF
)"
expected="OK, 1 row updated.
 name
--------
 mehmet
(1 row)"
check "update" "$expected" "$actual"

# --- delete ----------------------------------------------------------------
actual="$(run t1.db <<'EOF'
DELETE FROM users WHERE id = 2;
SELECT id FROM users;
EOF
)"
expected="OK, 1 row deleted.
 id
----
  1
  3
(2 rows)"
check "delete" "$expected" "$actual"

# --- persistence across separate processes ---------------------------------
actual="$(run t1.db <<'EOF'
SELECT * FROM users;
EOF
)"
expected=" id | name
----+--------
  1 | mehmet
  3 | ayse
(2 rows)"
check "persistence (reopen file)" "$expected" "$actual"

# --- errors ------------------------------------------------------------------
actual="$(run t1.db <<'EOF'
SELECT * FROM missing;
INSERT INTO users VALUES (1);
INSERT INTO users VALUES ('x', 'y');
INSERT INTO users VALUES (9, 'this name is far longer than twenty chars');
SELECT * FROM users WHERE id = 'abc';
CREATE TABLE users (a INT);
NOT SQL AT ALL;
EOF
)"
expected="Error: no such table 'missing'
Error: table 'users' expects 2 values, got 1
Error: column 'id' expects an INT value
Error: value too long for column 'name' TEXT(20)
Error: cannot compare INT column 'id' with a string
Error: table 'users' already exists
Error: expected CREATE, DROP, INSERT, SELECT, UPDATE or DELETE"
check "error messages" "$expected" "$actual"

# --- failed multi-row INSERT must insert nothing -----------------------------
actual="$(run t1.db <<'EOF'
INSERT INTO users VALUES (10, 'ok'), (11, 'this one is far longer than twenty chars');
SELECT id FROM users WHERE id >= 10;
EOF
)"
expected="Error: value too long for column 'name' TEXT(20)
 id
----
(0 rows)"
check "atomic multi-row insert" "$expected" "$actual"

# --- multi-page storage (200 rows spill across pages) ------------------------
{
    echo "CREATE TABLE big (id INT, label TEXT(30));"
    for i in $(seq 1 200); do
        echo "INSERT INTO big VALUES ($i, 'row number $i');"
    done
    echo "SELECT label FROM big WHERE id > 198;"
    echo "SELECT id FROM big WHERE label = 'row number 137';"
} > "$TMP/big.sql"
actual="$(run big.db < "$TMP/big.sql" | tail -n 10)"
expected="OK, 1 row inserted.
 label
----------------
 row number 199
 row number 200
(2 rows)
 id
-----
 137
(1 row)"
check "multi-page table (200 rows)" "$expected" "$actual"

# --- drop table + negative numbers + quote escape ----------------------------
actual="$(run t2.db <<'EOF'
CREATE TABLE misc (n INT, s TEXT(10));
INSERT INTO misc VALUES (-5, 'it''s');
SELECT * FROM misc WHERE n <= -5;
DROP TABLE misc;
SELECT * FROM misc;
EOF
)"
expected="Table 'misc' created.
OK, 1 row inserted.
 n  | s
----+------
 -5 | it's
(1 row)
Table 'misc' dropped.
Error: no such table 'misc'"
check "drop + negatives + quote escape" "$expected" "$actual"

echo
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
