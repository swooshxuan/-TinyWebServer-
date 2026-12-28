#ifndef WEBSERVER_H
#define WEBSERVER_H

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <cassert>
#include <sys/epoll.h>

#include "./threadpool/threadpool.h"
#include "./http/http_conn.h"
#include "./timer/lst_timer.h"

const int MAX_FD = 4096;             // 连接数组大小（调小省内存）
const int MAX_EVENT_NUMBER = 10000;
const int TIMESLOT = 5;

class WebServer {
public:
    WebServer();
    ~WebServer();

    void init(int port, int thread_num, int actor_model);
    void thread_pool();
    void eventListen();
    void eventLoop();
    void timer(int connfd, struct sockaddr_in client_address);
    void adjust_timer(util_timer *timer);
    void deal_timer(util_timer *timer, int sockfd);
    bool dealclientdata();
    bool dealwithsignal(bool &timeout, bool &stop_server);
    void dealwithread(int sockfd);
    void dealwithwrite(int sockfd);

public:
    int m_port;
    char *m_root;
    int m_actormodel;
    int m_pipefd[2];
    int m_epollfd;
    http_conn *users;
    threadpool<http_conn> *m_pool;
    int m_thread_num;
    epoll_event events[MAX_EVENT_NUMBER];
    int m_listenfd;
    int m_TRIGMode;              // 1 = ET
    client_data *users_timer;
    Utils utils;
};

#endif
