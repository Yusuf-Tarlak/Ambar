@echo off
gcc -std=c11 -O2 -Wall -Wextra src\lexer.c src\parser.c src\storage.c src\exec.c cli\main.c -o ambar.exe
if %errorlevel% neq 0 exit /b 1
echo Built ambar.exe

windres gui\ambar.rc -O coff -o gui\ambar_res.o
gcc -std=c11 -O2 -Wall -Wextra src\lexer.c src\parser.c src\storage.c src\exec.c gui\main.c gui\ambar_res.o -o ambar-studio.exe -lcomctl32 -lcomdlg32 -lgdi32 -mwindows
if %errorlevel% neq 0 exit /b 1
echo Built ambar-studio.exe
