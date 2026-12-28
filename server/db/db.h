#ifndef DB_H
#define DB_H

#include <string>

// 数据库层（MySQL + 单连接 + 互斥保护；demo 够用）
bool db_init(const std::string &host, int port, const std::string &user,
             const std::string &pass, const std::string &dbname);
void db_close();

bool db_register(const std::string &username, const std::string &password);
bool db_login(const std::string &username, const std::string &password);
std::string db_list_notes();   // 返回 JSON 数组字符串
bool db_add_note(const std::string &username, const std::string &content);

#endif
