#include "db.h"
#include <mysql/mysql.h>
#include <openssl/sha.h>
#include <mutex>
#include <random>
#include <cstdio>
#include <cstring>
#include <string>
#include "../util/json_util.h"

static MYSQL *g_conn = NULL;
static std::mutex g_db_mtx;

// SHA-256(hex)
static std::string sha256_hex(const std::string &s) {
    unsigned char h[SHA256_DIGEST_LENGTH];
    SHA256((const unsigned char *)s.data(), s.size(), h);
    char buf[SHA256_DIGEST_LENGTH * 2 + 1];
    for (int i = 0; i < SHA256_DIGEST_LENGTH; ++i)
        snprintf(buf + i * 2, 3, "%02x", h[i]);
    buf[SHA256_DIGEST_LENGTH * 2] = '\0';
    return std::string(buf);
}

static std::string make_salt() {
    static std::mutex rng_mtx;
    static std::mt19937 rng((unsigned)std::random_device{}());
    std::lock_guard<std::mutex> lk(rng_mtx);
    char buf[33];
    for (int i = 0; i < 16; ++i)
        snprintf(buf + i * 2, 3, "%02x", (unsigned)(rng() & 0xff));
    buf[32] = '\0';
    return std::string(buf);
}

static std::string esc(MYSQL *c, const std::string &s) {
    std::string buf(s.size() * 2 + 1, '\0');
    unsigned long n = mysql_real_escape_string(c, &buf[0], s.c_str(), (unsigned long)s.size());
    buf.resize(n);
    return buf;
}

bool db_init(const std::string &host, int port, const std::string &user,
             const std::string &pass, const std::string &dbname) {
    std::lock_guard<std::mutex> lk(g_db_mtx);
    if (g_conn) { mysql_close(g_conn); g_conn = NULL; }

    g_conn = mysql_init(NULL);
    if (!g_conn) { fprintf(stderr, "[db] mysql_init failed\n"); return false; }

    if (!mysql_real_connect(g_conn, host.c_str(), user.c_str(), pass.c_str(),
                            dbname.c_str(), (unsigned)port, NULL, 0)) {
        fprintf(stderr, "[db] connect failed: %s\n", mysql_error(g_conn));
        mysql_close(g_conn);
        g_conn = NULL;
        return false;
    }
    mysql_set_character_set(g_conn, "utf8mb4");

    const char *t1 =
        "CREATE TABLE IF NOT EXISTS app_users ("
        " id INT AUTO_INCREMENT PRIMARY KEY,"
        " username VARCHAR(64) NOT NULL UNIQUE,"
        " password VARCHAR(160) NOT NULL"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";
    const char *t2 =
        "CREATE TABLE IF NOT EXISTS app_notes ("
        " id INT AUTO_INCREMENT PRIMARY KEY,"
        " username VARCHAR(64) NOT NULL,"
        " content TEXT NOT NULL,"
        " created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

    if (mysql_query(g_conn, t1) != 0 || mysql_query(g_conn, t2) != 0) {
        fprintf(stderr, "[db] create table failed: %s\n", mysql_error(g_conn));
        return false;
    }
    return true;
}

void db_close() {
    std::lock_guard<std::mutex> lk(g_db_mtx);
    if (g_conn) { mysql_close(g_conn); g_conn = NULL; }
}

bool db_register(const std::string &username, const std::string &password) {
    std::lock_guard<std::mutex> lk(g_db_mtx);
    if (!g_conn) return false;
    std::string salt = make_salt();
    std::string stored = salt + "$" + sha256_hex(salt + password);
    std::string sql = "INSERT INTO app_users(username,password) VALUES('" +
                      esc(g_conn, username) + "','" + esc(g_conn, stored) + "')";
    return mysql_query(g_conn, sql.c_str()) == 0;
}

bool db_login(const std::string &username, const std::string &password) {
    std::lock_guard<std::mutex> lk(g_db_mtx);
    if (!g_conn) return false;
    std::string sql = "SELECT password FROM app_users WHERE username='" +
                      esc(g_conn, username) + "' LIMIT 1";
    if (mysql_query(g_conn, sql.c_str()) != 0) return false;
    MYSQL_RES *res = mysql_store_result(g_conn);
    if (!res) return false;
    bool ok = false;
    MYSQL_ROW row = mysql_fetch_row(res);
    if (row && row[0]) {
        std::string stored = row[0];
        size_t d = stored.find('$');
        if (d != std::string::npos) {
            std::string salt = stored.substr(0, d);
            std::string hash = stored.substr(d + 1);
            ok = (sha256_hex(salt + password) == hash);
        }
    }
    mysql_free_result(res);
    return ok;
}

std::string db_list_notes() {
    std::lock_guard<std::mutex> lk(g_db_mtx);
    if (!g_conn) return "[]";
    const char *sql =
        "SELECT id, username, content,"
        " DATE_FORMAT(created_at,'%Y-%m-%d %H:%i:%s')"
        " FROM app_notes ORDER BY id DESC LIMIT 100";
    if (mysql_query(g_conn, sql) != 0) return "[]";
    MYSQL_RES *res = mysql_store_result(g_conn);
    if (!res) return "[]";
    std::string out = "[";
    bool first = true;
    int nf = (int)mysql_num_fields(res);
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res))) {
        if (!first) out += ",";
        first = false;
        std::string id = row[0] ? row[0] : "0";
        std::string u  = row[1] ? row[1] : "";
        std::string c  = row[2] ? row[2] : "";
        std::string t  = (nf > 3 && row[3]) ? row[3] : "";
        out += "{\"id\":" + id +
               ",\"username\":\"" + json_escape(u) +
               "\",\"content\":\"" + json_escape(c) +
               "\",\"time\":\"" + json_escape(t) + "\"}";
    }
    mysql_free_result(res);
    out += "]";
    return out;
}

bool db_add_note(const std::string &username, const std::string &content) {
    std::lock_guard<std::mutex> lk(g_db_mtx);
    if (!g_conn) return false;
    std::string sql = "INSERT INTO app_notes(username,content) VALUES('" +
                      esc(g_conn, username) + "','" + esc(g_conn, content) + "')";
    return mysql_query(g_conn, sql.c_str()) == 0;
}
