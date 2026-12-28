 #include <stdio.h>
 #include <pthread.h>

  #define NTHREADS 4
  #define NLOOPS   1000000

  static volatile long counter = 0;
  static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;

  static void *worker(void *arg) {
      (void)arg;
      for (long i = 0; i < NLOOPS; i++) {
        pthread_mutex_lock(&mtx);  
        counter++;
        pthread_mutex_unlock(&mtx); 
      }
      return NULL;
  }

  int main(void) {
      pthread_t t[NTHREADS];
      for (int i = 0; i < NTHREADS; i++)
          pthread_create(&t[i], NULL, worker, NULL);
      for (int i = 0; i < NTHREADS; i++)
          pthread_join(t[i], NULL);

      printf("counter = %ld (expected %d)\n", counter, NTHREADS * NLOOPS);
      return 0;
  }