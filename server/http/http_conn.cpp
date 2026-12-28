#include "http_conn.h"
#include <strings.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <fcntl.h>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <string>
#include <map>
#include <mutex>
#include <random>
#include <vector>

#include "../util/json_util.h"
#include "../db/db.h"

const char *ok_200_title = "OK";
const char *error_400_title = "Bad Request";
const char *error_400_form = "Your request has bad syntax.\n";
const char *error_403_title = "Forbidden";
const char *error_403_form = "You do not have permission to get this file.\n";
const char *error_404_title = "Not Found";
const char *error_404_form = "The requested file was not found.\n";
const char *error_500_title = "Internal Error";
const char *error_500_form = "There was an unusual problem serving the request file.\n";

// ---------- 全局 epoll 辅助 ----------
int setnonblocking(int fd) {
    int old_option = fcntl(fd, F_GETFL);
    int new_option = old_option | O_NONBLOCK;
    fcntl(fd, F_SETFL, new_option);
    return old_option;
}

void addfd(int epollfd, int fd, bool one_shot, int TRIGMode) {
    epoll_event event;
    event.data.fd = fd;
    if (1 == TRIGMode) event.events = EPOLLIN | EPOLLET | EPOLLRDHUP;
    else               event.events = EPOLLIN | EPOLLRDHUP;
    if (one_shot) event.events |= EPOLLONESHOT;
    epoll_ctl(epollfd, EPOLL_CTL_ADD, fd, &event);
    setnonblocking(fd);
}

void removefd(int epollfd, int fd) {
    epoll_ctl(epollfd, EPOLL_CTL_DEL, fd, 0);
    close(fd);
}

void modfd(int epollfd, int fd, int ev, int TRIGMode) {
    epoll_event event;
    event.data.fd = fd;
    if (1 == TRIGMode) event.events = ev | EPOLLET | EPOLLONESHOT | EPOLLRDHUP;
    else               event.events = ev | EPOLLONESHOT | EPOLLRDHUP;
    epoll_ctl(epollfd, EPOLL_CTL_MOD, fd, &event);
}

// ---------- 关闭连接通知（worker → 主线程，经 pipe 唤醒；替代主线程忙等） ----------
static std::mutex g_close_mtx;
static std::vector<int> g_close_queue;
static int g_close_fd = -1;

void close_notify_init(int write_fd) { g_close_fd = write_fd; }

std::vector<int> close_notify_take() {
    std::vector<int> out;
    std::lock_guard<std::mutex> lk(g_close_mtx);
    out.swap(g_close_queue);
    return out;
}

void http_conn::notify_close() {
    {
        std::lock_guard<std::mutex> lk(g_close_mtx);
        g_close_queue.push_back(m_sockfd);
    }
    if (g_close_fd >= 0) {
        char one = 1;
        ssize_t n = ::write(g_close_fd, &one, 1);
        (void)n;
    }
}

// ---------- 登录 token（内存 map：token -> username） ----------
static std::mutex g_tok_mtx;
static std::map<std::string, std::string> g_tokens;

static std::string gen_token() {
    static std::mutex rng_mtx;
    static std::mt19937 rng((unsigned)std::random_device{}());
    std::lock_guard<std::mutex> lk(rng_mtx);
    char buf[33];
    for (int i = 0; i < 16; ++i) snprintf(buf + i * 2, 3, "%02x", (unsigned)(rng() & 0xff));
    buf[32] = '\0';
    return std::string(buf);
}
static std::string token_add(const std::string &user) {
    std::string t = gen_token();
    std::lock_guard<std::mutex> lk(g_tok_mtx);
    g_tokens[t] = user;
    return t;
}
static bool token_lookup(const std::string &t, std::string &user) {
    std::lock_guard<std::mutex> lk(g_tok_mtx);
    std::map<std::string, std::string>::iterator it = g_tokens.find(t);
    if (it == g_tokens.end()) return false;
    user = it->second;
    return true;
}

static const char *status_title(int s) {
    switch (s) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 500: return "Internal Server Error";
    default:  return "OK";
    }
}

int http_conn::m_user_count = 0;
int http_conn::m_epollfd = -1;

void http_conn::close_conn(bool real_close) {
    if (real_close && (m_sockfd != -1)) {
        removefd(m_epollfd, m_sockfd);
        m_sockfd = -1;
        m_user_count--;
    }
}

void http_conn::init(int sockfd, const sockaddr_in &addr, char *root) {
    m_sockfd = sockfd;
    m_address = addr;
    m_TRIGMode = 1;                     // ET
    doc_root = root;
    addfd(m_epollfd, sockfd, true, m_TRIGMode);
    m_user_count++;
    init();
}

void http_conn::init() {
    m_check_state = CHECK_STATE_REQUESTLINE;
    m_linger = false;
    m_method = GET;
    m_url = 0;
    m_version = 0;
    m_host = 0;
    m_token = 0;
    m_string = 0;
    m_content_length = 0;
    m_start_line = 0;
    m_checked_idx = 0;
    m_read_idx = 0;
    m_write_idx = 0;
    m_file_address = 0;
    m_iv_count = 0;
    bytes_to_send = 0;
    bytes_have_send = 0;
    m_state = 0;
    timer_flag = 0;
    improv = 0;
    m_api_body.clear();
    m_ctype = "text/html; charset=utf-8";
    m_api_status = 200;
    memset(m_read_buf, '\0', READ_BUFFER_SIZE);
    memset(m_write_buf, '\0', WRITE_BUFFER_SIZE);
    memset(m_real_file, '\0', FILENAME_LEN);
}

// ---------- 读 ----------
bool http_conn::read_once() {
    if (m_read_idx >= READ_BUFFER_SIZE) return false;
    int bytes_read = 0;

    if (0 == m_TRIGMode) {              // LT
        bytes_read = recv(m_sockfd, m_read_buf + m_read_idx, READ_BUFFER_SIZE - m_read_idx, 0);
        m_read_idx += bytes_read;
        if (bytes_read <= 0) return false;
        return true;
    } else {                            // ET：读到 EAGAIN
        while (true) {
            bytes_read = recv(m_sockfd, m_read_buf + m_read_idx, READ_BUFFER_SIZE - m_read_idx, 0);
            if (bytes_read == -1) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                return false;
            } else if (bytes_read == 0) {
                return false;
            }
            m_read_idx += bytes_read;
        }
        return true;
    }
}

// ---------- 状态机 ----------
http_conn::LINE_STATUS http_conn::parse_line() {
    char temp;
    for (; m_checked_idx < m_read_idx; ++m_checked_idx) {
        temp = m_read_buf[m_checked_idx];
        if (temp == '\r') {
            if ((m_checked_idx + 1) == m_read_idx)
                return LINE_OPEN;
            else if (m_read_buf[m_checked_idx + 1] == '\n') {
                m_read_buf[m_checked_idx++] = '\0';
                m_read_buf[m_checked_idx++] = '\0';
                return LINE_OK;
            }
            return LINE_BAD;
        } else if (temp == '\n') {
            if (m_checked_idx > 1 && m_read_buf[m_checked_idx - 1] == '\r') {
                m_read_buf[m_checked_idx - 1] = '\0';
                m_read_buf[m_checked_idx++] = '\0';
                return LINE_OK;
            }
            return LINE_BAD;
        }
    }
    return LINE_OPEN;
}

http_conn::HTTP_CODE http_conn::parse_request_line(char *text) {
    m_url = strpbrk(text, " \t");
    if (!m_url) return BAD_REQUEST;
    *m_url++ = '\0';

    char *method = text;
    if (strcasecmp(method, "GET") == 0) m_method = GET;
    else if (strcasecmp(method, "POST") == 0) m_method = POST;
    else return BAD_REQUEST;

    m_url += strspn(m_url, " \t");
    m_version = strpbrk(m_url, " \t");
    if (!m_version) return BAD_REQUEST;
    *m_version++ = '\0';
    m_version += strspn(m_version, " \t");

    if (strcasecmp(m_version, "HTTP/1.1") != 0) return BAD_REQUEST;

    if (strncasecmp(m_url, "http://", 7) == 0) {
        m_url += 7;
        m_url = strchr(m_url, '/');
    }
    if (strncasecmp(m_url, "https://", 8) == 0) {
        m_url += 8;
        m_url = strchr(m_url, '/');
    }
    if (!m_url || m_url[0] != '/') return BAD_REQUEST;

    m_check_state = CHECK_STATE_HEADER;
    return NO_REQUEST;
}

http_conn::HTTP_CODE http_conn::parse_headers(char *text) {
    if (text[0] == '\0') {
        if (m_content_length != 0) {
            m_check_state = CHECK_STATE_CONTENT;
            return NO_REQUEST;
        }
        return GET_REQUEST;
    } else if (strncasecmp(text, "Connection:", 11) == 0) {
        text += 11;
        text += strspn(text, " \t");
        if (strcasecmp(text, "keep-alive") == 0) m_linger = true;
    } else if (strncasecmp(text, "Content-length:", 15) == 0) {
        text += 15;
        text += strspn(text, " \t");
        m_content_length = atol(text);
    } else if (strncasecmp(text, "Content-Type:", 13) == 0) {
        // 忽略（本 demo 假定 JSON）
    } else if (strncasecmp(text, "Host:", 5) == 0) {
        text += 5;
        text += strspn(text, " \t");
        m_host = text;
    } else if (strncasecmp(text, "X-Token:", 8) == 0) {
        text += 8;
        text += strspn(text, " \t");
        m_token = text;
    }
    return NO_REQUEST;
}

http_conn::HTTP_CODE http_conn::parse_content(char *text) {
    if (m_read_idx >= (m_content_length + m_checked_idx)) {
        text[m_content_length] = '\0';
        m_string = text;                // 保存 POST body
        return GET_REQUEST;
    }
    return NO_REQUEST;
}

http_conn::HTTP_CODE http_conn::process_read() {
    LINE_STATUS line_status = LINE_OK;
    HTTP_CODE ret = NO_REQUEST;
    char *text = 0;

    while ((m_check_state == CHECK_STATE_CONTENT && line_status == LINE_OK) ||
           ((line_status = parse_line()) == LINE_OK)) {
        text = get_line();
        m_start_line = m_checked_idx;
        switch (m_check_state) {
        case CHECK_STATE_REQUESTLINE:
            ret = parse_request_line(text);
            if (ret == BAD_REQUEST) return BAD_REQUEST;
            break;
        case CHECK_STATE_HEADER:
            ret = parse_headers(text);
            if (ret == BAD_REQUEST) return BAD_REQUEST;
            else if (ret == GET_REQUEST) return do_request();
            break;
        case CHECK_STATE_CONTENT:
            ret = parse_content(text);
            if (ret == GET_REQUEST) return do_request();
            line_status = LINE_OPEN;
            break;
        default:
            return INTERNAL_ERROR;
        }
    }
    return NO_REQUEST;
}

// ---------- /api/* 路由 ----------
http_conn::HTTP_CODE http_conn::handle_api() {
    std::string path(m_url);
    size_t q = path.find('?');
    if (q != std::string::npos) path = path.substr(0, q);

    std::string body = m_string ? std::string(m_string) : std::string();

    if (path == "/api/register") {
        if (m_method != POST) { m_api_status = 405; m_api_body = "{\"code\":405,\"msg\":\"method not allowed\"}"; return API_RESPONSE; }
        std::string u, p;
        if (!json_get_string(body, "username", u) || !json_get_string(body, "password", p) || u.empty() || p.empty()) {
            m_api_status = 400; m_api_body = "{\"code\":400,\"msg\":\"username/password required\"}"; return API_RESPONSE;
        }
        if (u.size() > 60 || p.size() > 100) {
            m_api_status = 400; m_api_body = "{\"code\":400,\"msg\":\"username/password too long\"}"; return API_RESPONSE;
        }
        if (db_register(u, p)) {
            m_api_status = 200; m_api_body = "{\"code\":0,\"msg\":\"register ok\"}";
        } else {
            m_api_status = 409; m_api_body = "{\"code\":1,\"msg\":\"username exists or register failed\"}";
        }
        return API_RESPONSE;
    }

    if (path == "/api/login") {
        if (m_method != POST) { m_api_status = 405; m_api_body = "{\"code\":405,\"msg\":\"method not allowed\"}"; return API_RESPONSE; }
        std::string u, p;
        if (!json_get_string(body, "username", u) || !json_get_string(body, "password", p) || u.empty() || p.empty()) {
            m_api_status = 400; m_api_body = "{\"code\":400,\"msg\":\"username/password required\"}"; return API_RESPONSE;
        }
        if (db_login(u, p)) {
            std::string t = token_add(u);
            m_api_status = 200;
            m_api_body = "{\"code\":0,\"msg\":\"ok\",\"data\":{\"token\":\"" + t +
                         "\",\"username\":\"" + json_escape(u) + "\"}}";
        } else {
            m_api_status = 401; m_api_body = "{\"code\":1,\"msg\":\"wrong username or password\"}";
        }
        return API_RESPONSE;
    }

    if (path == "/api/notes") {
        std::string user;
        if (!m_token || !token_lookup(std::string(m_token), user)) {
            m_api_status = 401; m_api_body = "{\"code\":401,\"msg\":\"please login\"}";
            return API_RESPONSE;
        }
        if (m_method == GET) {
            m_api_status = 200;
            m_api_body = "{\"code\":0,\"data\":" + db_list_notes() + "}";
            return API_RESPONSE;
        }
        if (m_method == POST) {
            std::string content;
            if (!json_get_string(body, "content", content) || content.empty()) {
                m_api_status = 400; m_api_body = "{\"code\":400,\"msg\":\"content required\"}";
                return API_RESPONSE;
            }
            if (db_add_note(user, content)) {
                m_api_status = 200; m_api_body = "{\"code\":0,\"msg\":\"ok\"}";
            } else {
                m_api_status = 500; m_api_body = "{\"code\":500,\"msg\":\"db error\"}";
            }
            return API_RESPONSE;
        }
        m_api_status = 405; m_api_body = "{\"code\":405,\"msg\":\"method not allowed\"}";
        return API_RESPONSE;
    }

    m_api_status = 404; m_api_body = "{\"code\":404,\"msg\":\"api not found\"}";
    return API_RESPONSE;
}

http_conn::HTTP_CODE http_conn::do_request() {
    if (strncmp(m_url, "/api/", 5) == 0) {
        return handle_api();
    }

    // 静态文件：只支持 GET
    if (m_method != GET) return BAD_REQUEST;
    if (strstr(m_url, "..") != NULL) return BAD_REQUEST;   // 防路径穿越

    const char *path = m_url;
    if (strcmp(path, "/") == 0) path = "/index.html";

    strcpy(m_real_file, doc_root);
    int len = strlen(doc_root);
    if (len + (int)strlen(path) >= FILENAME_LEN) return BAD_REQUEST;
    strncpy(m_real_file + len, path, FILENAME_LEN - len - 1);

    if (stat(m_real_file, &m_file_stat) < 0) return NO_RESOURCE;
    if (!(m_file_stat.st_mode & S_IROTH)) return FORBIDDEN_REQUEST;
    if (S_ISDIR(m_file_stat.st_mode)) return BAD_REQUEST;

    // 按扩展名选 Content-Type
    const char *dot = strrchr(path, '.');
    if (dot) {
        if (strcasecmp(dot, ".html") == 0 || strcasecmp(dot, ".htm") == 0) m_ctype = "text/html; charset=utf-8";
        else if (strcasecmp(dot, ".css") == 0) m_ctype = "text/css; charset=utf-8";
        else if (strcasecmp(dot, ".js") == 0) m_ctype = "application/javascript; charset=utf-8";
        else if (strcasecmp(dot, ".json") == 0) m_ctype = "application/json; charset=utf-8";
        else if (strcasecmp(dot, ".png") == 0) m_ctype = "image/png";
        else if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) m_ctype = "image/jpeg";
        else if (strcasecmp(dot, ".svg") == 0) m_ctype = "image/svg+xml";
        else if (strcasecmp(dot, ".ico") == 0) m_ctype = "image/x-icon";
        else if (strcasecmp(dot, ".txt") == 0) m_ctype = "text/plain; charset=utf-8";
        else m_ctype = "application/octet-stream";
    }

    if (m_file_stat.st_size == 0) { m_file_address = 0; return FILE_REQUEST; }

    int fd = open(m_real_file, O_RDONLY);
    if (fd < 0) return NO_RESOURCE;
    m_file_address = (char *)mmap(0, m_file_stat.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m_file_address == MAP_FAILED) { m_file_address = 0; return INTERNAL_ERROR; }
    return FILE_REQUEST;
}

void http_conn::unmap() {
    if (m_file_address) {
        munmap(m_file_address, m_file_stat.st_size);
        m_file_address = 0;
    }
}

// ---------- 发送 ----------
bool http_conn::write() {
    int temp = 0;
    if (bytes_to_send == 0) {
        modfd(m_epollfd, m_sockfd, EPOLLIN, m_TRIGMode);
        init();
        return true;
    }
    while (1) {
        temp = writev(m_sockfd, m_iv, m_iv_count);
        if (temp < 0) {
            if (errno == EAGAIN) {
                modfd(m_epollfd, m_sockfd, EPOLLOUT, m_TRIGMode);
                return true;
            }
            unmap();
            return false;
        }
        bytes_have_send += temp;
        bytes_to_send -= temp;
        if ((size_t)bytes_have_send >= m_iv[0].iov_len) {
            m_iv[0].iov_len = 0;
            m_iv[1].iov_base = m_file_address + (bytes_have_send - m_write_idx);
            m_iv[1].iov_len = bytes_to_send;
        } else {
            m_iv[0].iov_base = m_write_buf + bytes_have_send;
            m_iv[0].iov_len = m_iv[0].iov_len - bytes_have_send;
        }
        if (bytes_to_send <= 0) {
            unmap();
            modfd(m_epollfd, m_sockfd, EPOLLIN, m_TRIGMode);
            if (m_linger) {
                init();
                return true;
            } else {
                return false;
            }
        }
    }
}

// ---------- 响应构造 ----------
bool http_conn::add_response(const char *format, ...) {
    if (m_write_idx >= WRITE_BUFFER_SIZE) return false;
    va_list arg_list;
    va_start(arg_list, format);
    int len = vsnprintf(m_write_buf + m_write_idx,
                        WRITE_BUFFER_SIZE - 1 - m_write_idx, format, arg_list);
    if (len >= (WRITE_BUFFER_SIZE - 1 - m_write_idx)) {
        va_end(arg_list);
        return false;
    }
    m_write_idx += len;
    va_end(arg_list);
    return true;
}

bool http_conn::add_status_line(int status, const char *title) {
    return add_response("%s %d %s\r\n", "HTTP/1.1", status, title);
}
bool http_conn::add_headers(int content_length) {
    return add_content_length(content_length) && add_linger() && add_blank_line();
}
bool http_conn::add_content_type() {
    return add_response("Content-Type:%s\r\n", "text/html; charset=utf-8");
}
bool http_conn::add_content_type_json() {
    return add_response("Content-Type:%s\r\n", "application/json; charset=utf-8");
}
bool http_conn::add_content_type_file() {
    return add_response("Content-Type:%s\r\n", m_ctype.c_str());
}
bool http_conn::add_content_length(int content_length) {
    return add_response("Content-Length:%d\r\n", content_length);
}
bool http_conn::add_linger() {
    return add_response("Connection:%s\r\n", (m_linger == true) ? "keep-alive" : "close");
}
bool http_conn::add_blank_line() {
    return add_response("%s", "\r\n");
}
bool http_conn::add_content(const char *content) {
    return add_response("%s", content);
}

bool http_conn::process_write(HTTP_CODE ret) {
    switch (ret) {
    case INTERNAL_ERROR:
        add_status_line(500, error_500_title);
        add_content_type();
        add_headers(strlen(error_500_form));
        if (!add_content(error_500_form)) return false;
        break;
    case BAD_REQUEST:
        add_status_line(400, error_400_title);
        add_content_type();
        add_headers(strlen(error_400_form));
        if (!add_content(error_400_form)) return false;
        break;
    case NO_RESOURCE:
        add_status_line(404, error_404_title);
        add_content_type();
        add_headers(strlen(error_404_form));
        if (!add_content(error_404_form)) return false;
        break;
    case FORBIDDEN_REQUEST:
        add_status_line(403, error_403_title);
        add_content_type();
        add_headers(strlen(error_403_form));
        if (!add_content(error_403_form)) return false;
        break;
    case API_RESPONSE:
        add_status_line(m_api_status, status_title(m_api_status));
        add_content_type_json();
        add_headers((int)m_api_body.size());
        if (!add_content(m_api_body.c_str())) return false;
        break;
    case FILE_REQUEST:
        add_status_line(200, ok_200_title);
        add_content_type_file();
        if (m_file_stat.st_size != 0) {
            add_headers(m_file_stat.st_size);
            m_iv[0].iov_base = m_write_buf;
            m_iv[0].iov_len = m_write_idx;
            m_iv[1].iov_base = m_file_address;
            m_iv[1].iov_len = m_file_stat.st_size;
            m_iv_count = 2;
            bytes_to_send = m_write_idx + m_file_stat.st_size;
            return true;
        } else {
            const char *ok_string = "<html><body></body></html>";
            add_headers(strlen(ok_string));
            if (!add_content(ok_string)) return false;
        }
        break;
    default:
        return false;
    }
    m_iv[0].iov_base = m_write_buf;
    m_iv[0].iov_len = m_write_idx;
    m_iv_count = 1;
    bytes_to_send = m_write_idx;
    return true;
}

void http_conn::process() {
    HTTP_CODE read_ret = process_read();
    if (read_ret == NO_REQUEST) {
        modfd(m_epollfd, m_sockfd, EPOLLIN, m_TRIGMode);
        return;
    }
    bool write_ret = process_write(read_ret);
    if (!write_ret) {
        close_conn();
        return;
    }
    modfd(m_epollfd, m_sockfd, EPOLLOUT, m_TRIGMode);
}
