#!/bin/bash
# 编译并运行单元测试
set -e
cd "$(dirname "$0")/.."

echo "== 编译 sqlite3 =="
gcc -c sqlite3.c -o tests/sqlite3_test.o -O1

echo "== 编译测试程序 =="
g++ -std=c++17 -O1 -I. \
    -o tests/test_runner \
    tests/test_main.cpp \
    RecordUtils.cpp \
    Storage.cpp \
    Logger.cpp \
    WinVTakeover.cpp \
    tests/sqlite3_test.o \
    -lgdiplus -lgdi32 -luser32 -ladvapi32 -lole32 -luuid -lshell32 \
    -static-libgcc -static-libstdc++

echo "== 运行测试 =="
./tests/test_runner
