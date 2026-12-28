# API 接口文档

- 基础地址：`http://127.0.0.1:9006`
- 数据格式：请求/响应均为 `JSON`（`Content-Type: application/json`）
- 鉴权：登录成功返回 `token`，后续请求在 header 带 `X-Token: <token>`
- 统一响应结构：`{"code": 0, "msg": "...", "data": ...}`（`code=0` 表示成功）

> 说明：业务错误通过 `code` 字段 + 适当的 HTTP 状态码（400/401/404/405/409/500）共同表达。

---

## 1. 注册

`POST /api/register`

请求：
```json
{ "username": "alice", "password": "123456" }
```
响应：
```json
{ "code": 0, "msg": "register ok" }
```
错误：`400` 参数缺失/过长；`409` 用户名已存在。

---

## 2. 登录

`POST /api/login`

请求：
```json
{ "username": "alice", "password": "123456" }
```
响应：
```json
{ "code": 0, "msg": "ok", "data": { "token": "a1b2...", "username": "alice" } }
```
错误：`401` 用户名或密码错误。

---

## 3. 获取留言列表

`GET /api/notes`（需要 `X-Token`）

响应：
```json
{
  "code": 0,
  "data": [
    { "id": 3, "username": "alice", "content": "hello", "time": "2026-12-21 20:30:00" }
  ]
}
```
错误：`401` 未登录/无效 token。

---

## 4. 发布留言

`POST /api/notes`（需要 `X-Token`）

请求：
```json
{ "content": "这是我的留言" }
```
响应：
```json
{ "code": 0, "msg": "ok" }
```
错误：`400` content 为空；`401` 未登录。

---

## 5. curl 示例

```bash
BASE=http://127.0.0.1:9006

# 注册
curl -s -X POST $BASE/api/register -H 'Content-Type: application/json' \
     -d '{"username":"alice","password":"123456"}'

# 登录（拿 token）
curl -s -X POST $BASE/api/login -H 'Content-Type: application/json' \
     -d '{"username":"alice","password":"123456"}'
# → {"code":0,"msg":"ok","data":{"token":"...","username":"alice"}}

TOKEN=<上一步得到的 token>

# 查留言
curl -s $BASE/api/notes -H "X-Token: $TOKEN"

# 发留言
curl -s -X POST $BASE/api/notes -H 'Content-Type: application/json' \
     -H "X-Token: $TOKEN" -d '{"content":"hello"}'
```

---

## 6. 静态文件

- `GET /` → `/index.html`
- 其他路径 → `web/` 目录下的静态文件（html/css/js/图片等）
- 只支持 GET；限制：路径中不能含 `..`（防路径穿越）
