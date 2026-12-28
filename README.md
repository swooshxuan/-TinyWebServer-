# Web — C++ 高并发 Web 服务器 + 留言板

基于 TinyWebServer 架构精简重写的项目：**epoll(ET)+EPOLLONESHOT + 线程池(半同步/半反应堆) + HTTP/1.1 状态机 + mmap/writev + 定时器(alarm+自管道+升序链表)**，并扩展了 **JSON REST API + MySQL 存储 + 前端页面**。

## 目录结构

```
Web/
├── server/                  C++ 后端
│   ├── lock/locker.h        sem / locker / cond 封装
│   ├── threadpool/threadpool.h  模板线程池（list<T*> + locker + sem）
│   ├── http/http_conn.h/.cpp    HTTP 状态机 + /api/* 路由 + JSON
│   ├── timer/lst_timer.h/.cpp   升序链表定时器 + alarm/SIGALRM + 自管道
│   ├── db/db.h/.cpp             MySQL 层（用户/留言、SHA256 加盐）
│   ├── util/json_util.h         极简 JSON 处理
│   ├── webserver.h/.cpp         eventLoop / 分派 / Reactor-Proactor
│   └── main.cpp                 入口（读 DB 环境变量 + 初始化）
├── web/                     前端（由服务器同源托管）
│   ├── index.html
│   ├── app.js
│   └── style.css
├── docs/api.md              接口契约
├── build.sh                 编译脚本
└── README.md
```

## 构建

依赖：`g++`、`libmysqlclient-dev`、`libssl-dev`（OpenSSL）。

```bash
cd ~/lab/Web
bash build.sh
```

## 运行

数据库配置用**环境变量**传入（不要把密码写进代码/提交）：

```bash
cd ~/lab/Web
WEBAPP_DB_USER=你的用户 WEBAPP_DB_PASS=你的密码 WEBAPP_DB_NAME=你的库 \
    ./webserver 9006 4 1
# 参数：<端口> <线程数> <actor_model: 1=Reactor, 0=Proactor>
```

启动时会自动在库里建表 `app_users`、`app_notes`（`CREATE TABLE IF NOT EXISTS`）。

浏览器打开：<http://127.0.0.1:9006/>

## 功能

- 静态文件托管（`web/`，按扩展名设置 Content-Type）
- API（详见 `docs/api.md`）：
  - `POST /api/register` 注册
  - `POST /api/login` 登录 → 返回 token
  - `GET  /api/notes` 留言列表（`X-Token`）
  - `POST /api/notes` 发布留言（`X-Token`）
- 安全：密码 **SHA256 + 随机盐** 存库；SQL 用 `mysql_real_escape_string` 转义；静态路径禁止 `..` 穿越；token 用随机 hex。
- 并发：epoll ET + EPOLLONESHOT + `modfd`；线程池 worker 处理；`Connection: keep-alive` 支持；空闲连接 15s 超时回收（3×TIMESLOT）。



