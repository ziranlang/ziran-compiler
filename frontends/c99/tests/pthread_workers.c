#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int ready, go, finished;
static pthread_key_t key;
static int cleaned;

static void cleanup(void *p) {
  pthread_mutex_lock(&lock);
  cleaned += *(int *)p;
  pthread_mutex_unlock(&lock);
}

static void *work(void *arg) {
  assert(!pthread_setspecific(key, arg));
  assert(!pthread_mutex_lock(&lock));
  ++ready;
  assert(!pthread_cond_broadcast(&changed));
  while (!go) {
    assert(!pthread_cond_wait(&changed, &lock));
  }
  ++finished;
  assert(!pthread_mutex_unlock(&lock));
  return pthread_getspecific(key);
}

static int completed;

static void *detached(void *arg) {
  assert(!pthread_mutex_lock(&lock));
  ++completed;
  assert(!pthread_cond_signal(&changed));
  assert(!pthread_mutex_unlock(&lock));
  return arg;
}

int main(void) {
  pthread_t a, b;
  int x = 3, y = 4;
  assert(!pthread_key_create(&key, cleanup));
  assert(!pthread_mutex_lock(&lock));
  assert(!pthread_create(&a, NULL, work, &x));
  assert(!pthread_create(&b, NULL, work, &y));
  while (ready != 2) {
    assert(!pthread_cond_wait(&changed, &lock));
  }
  go = 1;
  assert(!pthread_cond_broadcast(&changed));
  assert(!pthread_mutex_unlock(&lock));
  void *out;
  assert(!pthread_join(a, &out) && out == &x);
  assert(!pthread_join(b, &out) && out == &y);
  assert(!pthread_mutex_lock(&lock));
  assert(!pthread_cond_signal(&changed));
  struct timespec until;
  clock_gettime(CLOCK_REALTIME, &until);
  assert(pthread_cond_timedwait(&changed, &lock, &until) == ETIMEDOUT);
  assert(!pthread_mutex_unlock(&lock));
  for (int i = 0; i < 80; ++i) {
    assert(!pthread_mutex_lock(&lock));
    assert(!pthread_create(&a, NULL, detached, NULL));
    assert(!pthread_detach(a));
    while (completed <= i) {
      assert(!pthread_cond_wait(&changed, &lock));
    }
    assert(!pthread_mutex_unlock(&lock));
  }
  assert(!pthread_key_delete(key));
  printf("workers %d cleaned %d\n", finished, cleaned);
  return 0;
}
