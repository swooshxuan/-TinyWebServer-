#include<stdio.h>
#include<stdlib.h>
#include<unistd.h>
#include<sys/wait.h>
#include<signal.h>
#include<errno.h>


static void on_sigchild(int sig){
    (void)sig;
    int saved = errno;
    pid_t pid;
    int status;
    while((pid = waitpid(-1, &status, WNOHANG)) > 0){
        if(WIFEXITED(status)){
            printf("[parent] reaped %d,exit code = %d\n", pid, WEXITSTATUS(status));
        
        }else if(WIFSIGNALED(status)){
            printf("[parent] child %d,killed by signal = %d\n", pid,  WTERMSIG(status));
        }

    }
    errno = saved;
}
  int main(void) {
      struct sigaction sa = {0};
      sa.sa_handler = on_sigchild;
      sigemptyset(&sa.sa_mask);
      sa.sa_flags = SA_RESTART | SA_NOCLDSTOP;
      if (sigaction(SIGCHLD, &sa, NULL) == -1) { perror("sigaction"); return 1; }

      for (int i = 0; i < 2; i++) {
          pid_t pid = fork();
          if (pid < 0) { perror("fork"); return 1; }
          if (pid == 0) {
              printf("[child %d] pid=%d ppid=%d\n", i, getpid(), getppid());
              sleep(i + 1);
              printf("[child %d] exit code=%d\n", i, 10 + i);
              _exit(10 + i);          /* 注意：用 _exit，不用 exit */
          }
          printf("[parent] forked child pid=%d\n", pid);
      }

      for (int i = 0; i < 5; i++) {
          printf("[parent] working... %d\n", i);
          sleep(1);
      }
      return 0;
  }