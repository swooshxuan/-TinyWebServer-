#!/bin/bash
# 构建 Web 项目（从项目根目录执行）
set -e
cd "$(dirname "$0")"

g++ -std=c++11 -O2 -Wall -pthread \
    server/main.cpp \
    server/webserver.cpp \
    server/http/http_conn.cpp \
    server/timer/lst_timer.cpp \
    server/db/db.cpp \
    -lmysqlclient -lcrypto \
    -o webserver

echo "build ok -> ./webserver"
echo "run:  WEBAPP_DB_USER=<user> WEBAPP_DB_PASS=<pass> WEBAPP_DB_NAME=<db> ./webserver 9006 4 1"
