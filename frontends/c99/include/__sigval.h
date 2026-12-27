#ifndef ZIRAN_C99_SIGVAL_H
#define ZIRAN_C99_SIGVAL_H

union sigval {
  int sival_int;
  void *sival_ptr;
};
#endif
