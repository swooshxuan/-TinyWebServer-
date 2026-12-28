  #define _GNU_SOURCE
  #include <stdio.h>
  #include <stdlib.h>
  #include <string.h>
  #include <unistd.h>
  #include <fcntl.h>
  #include <time.h>
  #include <errno.h>


typedef struct{
    unsigned long long user, nice, system, idle, iowait,irq, softirq, steal;
    unsigned long long total;

}cpu_stat_t;

static int read_cpu_stat(cpu_stat_t *s){
    int fd = open("/proc/stat",O_RDONLY);
    if(fd < 0){
        return -1;
    }

    char buf[4096];
    ssize_t n = read(fd,buf,sizeof(buf) -1);
    int saved = errno;
    close(fd);
    if(n <= 0){
        errno = saved;
        return -1;
    }
    buf[n] = '\0';
    char* nl = strchr(buf,'\n');
    if(nl) *nl = '\0';
    fprintf(stderr, "[dbg] line=[%s]\n", buf);
          int cnt = sscanf(buf,
          "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
          &s->user, &s->nice, &s->system, &s->idle,
          &s->iowait, &s->irq, &s->softirq, &s->steal);
    if(cnt < 4) {errno = EINVAL; return -1;};      
          s->total = s->user + s->nice + s->system + s->idle +
                 s->iowait + s->irq + s->softirq + s->steal;
      return 0;
}
  static double pct(unsigned long long part, unsigned long long total) {
      return total ? 100.0 * (double)part / (double)total : 0.0;
  }

int main(int argc, char const *argv[])
{
    cpu_stat_t a={0},b={0};
    if(read_cpu_stat(&a) != 0){
        perror("read /proc/stat");
        return 1;
    }
    struct timespec req = {.tv_nsec =0, .tv_sec = 1};
        while (nanosleep(&req, &req) == -1 && errno == EINTR) {
          /* 被信号打断就继续睡剩下的时间 */
      }
    if (read_cpu_stat(&b) != 0) { perror("read /proc/stat"); return 1; }

    unsigned long long dt = b.total -a.total;
    printf("a.total=%llu\n", a.total);
  printf("b.total=%llu\n", b.total);
  printf("dt=%llu\n", dt);
    if (dt == 0) { fprintf(stderr, "no cpu ticks\n"); return 1; }
    unsigned long long du    = b.user    - a.user;
    unsigned long long dn    = b.nice    - a.nice;
    unsigned long long ds    = b.system  - a.system;
    unsigned long long didle = b.idle    - a.idle;
    unsigned long long diow  = b.iowait  - a.iowait;
      double usage = 100.0 * (double)(dt - didle - diow) / (double)dt;

      printf("CPU usage : %6.2f%%\n", usage);
      printf("  user    : %6.2f%%\n", pct(du, dt));
      printf("  nice    : %6.2f%%\n", pct(dn, dt));
      printf("  system  : %6.2f%%\n", pct(ds, dt));
      printf("  iowait  : %6.2f%%\n", pct(diow, dt));
      printf("  idle    : %6.2f%%\n", pct(didle, dt));

    return 0;
}
