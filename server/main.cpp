#include "webserver.h"
#include "db/db.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char *argv[]) {
    int port = (argc > 1) ? atoi(argv[1]) : 9006;
    int thread_num = (argc > 2) ? atoi(argv[2]) : 4;
    int actor_model = (argc > 3) ? atoi(argv[3]) : 1;   // 1=Reactor, 0=Proactor

    // MySQL 配置从环境变量读，避免把密码写进代码
    const char *host  = getenv("WEBAPP_DB_HOST"); if (!host) host = "localhost";
    const char *ps    = getenv("WEBAPP_DB_PORT"); int dbport = ps ? atoi(ps) : 3306;
    const char *user  = getenv("WEBAPP_DB_USER");
    const char *pass  = getenv("WEBAPP_DB_PASS");
    const char *dbn   = getenv("WEBAPP_DB_NAME");

    if (!user || !pass || !dbn) {
        fprintf(stderr,
                "请设置环境变量: WEBAPP_DB_USER / WEBAPP_DB_PASS / WEBAPP_DB_NAME\n"
                "示例: WEBAPP_DB_USER=swooshxuan WEBAPP_DB_PASS=xxx WEBAPP_DB_NAME=swooshxuan ./webserver 9006 4 1\n");
        return 1;
    }
    if (!db_init(host, dbport, user, pass, dbn)) {
        fprintf(stderr, "数据库初始化失败，退出\n");
        return 1;
    }

    WebServer server;
    server.init(port, thread_num, actor_model);
    server.thread_pool();
    server.eventListen();
    server.eventLoop();

    db_close();
    return 0;
}
