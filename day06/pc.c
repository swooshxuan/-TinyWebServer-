 #include <stdio.h>
  #include <stdlib.h>
  #include <pthread.h>
  #include <unistd.h>

  #define QSIZE   8       /* 队列容量 */
  #define NPROD   2       /* 生产者数量 */
  #define NCONS   2       /* 消费者数量 */
  #define PER_P   10      /* 每个生产者生产 10 个 */

  typedef struct {
      int buf[QSIZE];
      int head, tail, count;
      int done;                       /* 所有生产者已完成 */
      pthread_mutex_t mtx;
      pthread_cond_t  not_empty;      /* 队列非空 */
      pthread_cond_t  not_full;       /* 队列未满 */
  } queue_t;

  static queue_t q;

  static void queue_init(queue_t *q) {
      q->head = q->tail = q->count = 0;
      q->done = 0;
      pthread_mutex_init(&q->mtx, NULL);
      pthread_cond_init(&q->not_empty, NULL);
      pthread_cond_init(&q->not_full, NULL);
  }

  static void queue_destroy(queue_t *q) {
      pthread_mutex_destroy(&q->mtx);
      pthread_cond_destroy(&q->not_empty);
      pthread_cond_destroy(&q->not_full);
  }

  static void queue_push(queue_t *q, int v) {
      pthread_mutex_lock(&q->mtx);
      while (q->count == QSIZE) {
          pthread_cond_wait(&q->not_full, &q->mtx);
      }
      q->buf[q->tail] = v;
      q->tail = (q->tail + 1) % QSIZE;
      q->count++;
      pthread_cond_signal(&q->not_empty);
      pthread_mutex_unlock(&q->mtx);
  }

  static int queue_pop(queue_t *q, int *out) {
      pthread_mutex_lock(&q->mtx);
      while (q->count == 0 && !q->done) {
          pthread_cond_wait(&q->not_empty, &q->mtx);
      }
      if (q->count == 0 && q->done) {
          pthread_mutex_unlock(&q->mtx);
          return 0;
      }
      *out = q->buf[q->head];
      q->head = (q->head + 1) % QSIZE;
      q->count--;
      pthread_cond_signal(&q->not_full);
      pthread_mutex_unlock(&q->mtx);
      return 1;
  }

  static void *producer(void *arg) {
      long id = (long)arg;
      for (int i = 0; i < PER_P; i++) {
          int item = (int)(id * 100 + i);
          queue_push(&q, item);
          printf("[P%ld] produce %d\n", id, item);
          usleep(20000);
      }
      return NULL;
  }

  static void *consumer(void *arg) {
      long id = (long)arg;
      int item;
      while (queue_pop(&q, &item)) {
          printf("[C%ld] consume %d\n", id, item);
          usleep(30000);
      }
      printf("[C%ld] exit\n", id);
      return NULL;
  }

  int main(void) {
      pthread_t prod[NPROD], cons[NCONS];

      queue_init(&q);

      for (long i = 0; i < NPROD; i++)
          pthread_create(&prod[i], NULL, producer, (void *)i);
      for (long i = 0; i < NCONS; i++)
          pthread_create(&cons[i], NULL, consumer, (void *)i);

      for (int i = 0; i < NPROD; i++)
          pthread_join(prod[i], NULL);

      /* 生产者全部结束，广播唤醒消费者 */
      pthread_mutex_lock(&q.mtx);
      q.done = 1;
      pthread_cond_broadcast(&q.not_empty);
      pthread_mutex_unlock(&q.mtx);

      for (int i = 0; i < NCONS; i++)
          pthread_join(cons[i], NULL);

      queue_destroy(&q);
      printf("all done\n");
      return 0;
  }