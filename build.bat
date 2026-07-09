@echo off
gcc -std=c11 -O2 -Wall -Wextra src\lexer.c src\parser.c src\storage.c src\exec.c src\main.c -o ambar.exe
if %errorlevel% equ 0 echo Built ambar.exe
