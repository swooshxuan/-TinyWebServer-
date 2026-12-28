#include "webserver.h"
#include <cstring>

WebServer::WebServer() {
    users = new http_conn[MAX_FD];
    users_timer = new client_data[MAX_FD];

    // 静态文件根目录 = 当前目录 + "/web"（从项目根 ~/lab/Web 启动）
    char server_path[200];
    if (getcwd(server_path, 200) == NULL) server_path[0] = '\0';
    const char *suffix = "/web";
    m_root = (char *)malloc(strlen(server_path) + strlen(suffix) + 1);
    strcpy(m_root, server_path);
    strcat(m_root, suffix);

    m_pool = NULL;
    m_epollfd = -1;
    m_listenfd = -1;
    m_pipefd[0] = m_pipefd[1] = -1;
}

WebServer::~WebServer() {
    if (m_epollfd != -1) close(m_epollfd);
    if (m_listenfd != -1) close(m_listenfd);
    if (m_pipefd[0] != -1) close(m_pipefd[0]);
    if (m_pipefd[1] != -1) close(m_pipefd[1]);
    delete[] users;
    delete[] users_timer;
    delete m_pool;
}

void WebServer::init(int port, int thread_num, int actor_model) {
    m_port = port;
    m_thread_num = thread_num;
    m_actormodel = actor_model;
}

void WebServer::thread_pool() {
    m_pool = new threadpool<http_conn>(m_actormodel, m_thread_num);
}

void WebServer::eventListen() {
    m_listenfd = socket(PF_INET, SOCK_STREAM, 0);
    assert(m_listenfd >= 0);

    int flag = 1;
    setsockopt(m_listenfd, SOL_SOCKET, SO_REUSEADDR, &flag, sizeof(flag));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(m_port);

    if (bind(m_listenfd, (sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind");
        exit(1);
    }
    if (listen(m_listenfd, 5) < 0) {
        perror("listen");
        exit(1);
    }

    utils.init(TIMESLOT);
    m_TRIGMode = 1;                      // ET
    m_epollfd = epoll_create1(0);
    assert(m_epollfd != -1);

    utils.addfd(m_epollfd, m_listenfd, false, m_TRIGMode);
    http_conn::m_epollfd = m_epollfd;

    int ret = socketpair(PF_UNIX, SOCK_STREAM, 0, m_pipefd);
    assert(ret != -1);
    utils.setnonblocking(m_pipefd[1]);
    utils.addfd(m_epollfd, m_pipefd[0], false, 0);

    utils.addsig(SIGPIPE, SIG_IGN);
    utils.addsig(SIGALRM, utils.sig_handler, false);
    utils.addsig(SIGTERM, utils.sig_handler, false);
    alarm(TIMESLOT);

    Utils::u_pipefd = m_pipefd;
    Utils::u_epollfd = m_epollfd;
}

bool WebServer::dealclientdata() {
    struct sockaddr_in client_address;
    socklen_t client_addrlength = sizeof(client_address);
    while (true) {
        int connfd = accept(m_listenfd, (sockaddr *)&client_address, &client_addrlength);
        if (connfd < 0) break;           // EAGAIN
        if (http_conn::m_user_count >= MAX_FD) {
            close(connfd);
            continue;
        }
        timer(connfd, client_address);
    }
    return true;
}

void WebServer::timer(int connfd, struct sockaddr_in client_address) {
    users[connfd].init(connfd, client_address, m_root);
    users_timer[connfd].address = client_address;
    users_timer[connfd].sockfd = connfd;

    util_timer *timer = new util_timer;
    timer->user_data = &users_timer[connfd];
    timer->cb_func = cb_func;
    time_t cur = time(NULL);
    timer->expire = cur + 3 * TIMESLOT;
    users_timer[connfd].timer = timer;
    utils.m_timer_lst.add_timer(timer);
}

void WebServer::adjust_timer(util_timer *timer) {
    time_t cur = time(NULL);
    timer->expire = cur + 3 * TIMESLOT;
    utils.m_timer_lst.adjust_timer(timer);
}

void WebServer::deal_timer(util_timer *timer, int sockfd) {
    if (timer) {
        timer->cb_func(&users_timer[sockfd]);
        utils.m_timer_lst.del_timer(timer);
        users_timer[sockfd].timer = NULL;
    }
}

bool WebServer::dealwithsignal(bool &timeout, bool &stop_server) {
    int ret = 0;
    char signals[1024];
    ret = recv(m_pipefd[0], signals, sizeof(signals), 0);
    if (ret == -1) return false;
    else if (ret == 0) return false;
    else {
        for (int i = 0; i < ret; ++i) {
            switch (signals[i]) {
            case SIGALRM: timeout = true; break;
            case SIGTERM: stop_server = true; break;
            }
        }
    }
    return true;
}

void WebServer::dealwithread(int sockfd) {
    util_timer *timer = users_timer[sockfd].timer;

    if (1 == m_actormodel) {                        // Reactor
        if (timer) adjust_timer(timer);
        m_pool->append(users + sockfd, 0);
        while (true) {
            if (1 == users[sockfd].improv) {
                if (1 == users[sockfd].timer_flag) {
                    deal_timer(timer, sockfd);
                    users[sockfd].timer_flag = 0;
                }
                users[sockfd].improv = 0;
                break;
            }
        }
    } else {                                        // 模拟 Proactor
        if (users[sockfd].read_once()) {
            m_pool->append_p(users + sockfd);
            if (timer) adjust_timer(timer);
        } else {
            deal_timer(timer, sockfd);
        }
    }
}

void WebServer::dealwithwrite(int sockfd) {
    util_timer *timer = users_timer[sockfd].timer;

    if (1 == m_actormodel) {                        // Reactor
        if (timer) adjust_timer(timer);
        m_pool->append(users + sockfd, 1);
        while (true) {
            if (1 == users[sockfd].improv) {
                if (1 == users[sockfd].timer_flag) {
                    deal_timer(timer, sockfd);
                    users[sockfd].timer_flag = 0;
                }
                users[sockfd].improv = 0;
                break;
            }
        }
    } else {                                        // 模拟 Proactor
        if (users[sockfd].write()) {
            if (timer) adjust_timer(timer);
        } else {
            deal_timer(timer, sockfd);
        }
    }
}

void WebServer::eventLoop() {
    bool timeout = false;
    bool stop_server = false;

    while (!stop_server) {
        int number = epoll_wait(m_epollfd, events, MAX_EVENT_NUMBER, -1);
        if (number < 0 && errno != EINTR) break;

        for (int i = 0; i < number; i++) {
            int sockfd = events[i].data.fd;

            if (sockfd == m_listenfd) {
                dealclientdata();
            } else if (events[i].events & (EPOLLRDHUP | EPOLLHUP | EPOLLERR)) {
                util_timer *timer = users_timer[sockfd].timer;
                if (timer) deal_timer(timer, sockfd);
            } else if ((sockfd == m_pipefd[0]) && (events[i].events & EPOLLIN)) {
                dealwithsignal(timeout, stop_server);
            } else if (events[i].events & EPOLLIN) {
                dealwithread(sockfd);
            } else if (events[i].events & EPOLLOUT) {
                dealwithwrite(sockfd);
            }
        }
        if (timeout) {
            utils.timer_handler();
            timeout = false;
        }
    }
}
