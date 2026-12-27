/* The 48-bit family uses three little-endian 16-bit words. Keep the
 * multiplier and increment separate from each caller's explicit seed. */
static unsigned short __c_seed48[3] = {0x330e, 0xabcd, 0x1234};
static unsigned long long __c_multiplier48 = 0x5deece66dULL;
static unsigned short __c_increment48 = 11;

static inline unsigned long long __c_words48(const unsigned short *words) {
  return words[0] | ((unsigned long long)words[1] << 16) |
         ((unsigned long long)words[2] << 32);
}

static inline unsigned long long __c_step48(unsigned short *state) {
  unsigned long long value =
      (__c_words48(state) * __c_multiplier48 + __c_increment48) & 0xffffffffffffULL;
  for (int i = 0; i < 3; i++) {
    state[i] = (unsigned short)(value >> (16 * i));
  }
  return value;
}

static inline double erand48(unsigned short state[3]) {
  return (double)__c_step48(state) / 281474976710656.0;
}

static inline long nrand48(unsigned short state[3]) {
  return (long)(__c_step48(state) >> 17);
}

static inline long jrand48(unsigned short state[3]) {
  return (int)(__c_step48(state) >> 16);
}

static inline double drand48(void) {
  return erand48(__c_seed48);
}

static inline long lrand48(void) {
  return nrand48(__c_seed48);
}

static inline long mrand48(void) {
  return jrand48(__c_seed48);
}

static inline void lcong48(unsigned short params[7]) {
  for (int i = 0; i < 3; i++) {
    __c_seed48[i] = params[i];
  }
  __c_multiplier48 = __c_words48(params + 3);
  __c_increment48 = params[6];
}

static inline unsigned short *seed48(unsigned short state[3]) {
  static unsigned short old[3];
  for (int i = 0; i < 3; i++) {
    unsigned short next = state[i];
    old[i] = __c_seed48[i];
    __c_seed48[i] = next;
  }
  __c_multiplier48 = 0x5deece66dULL;
  __c_increment48 = 11;
  return old;
}

static inline void srand48(long seed) {
  __c_seed48[0] = 0x330e;
  __c_seed48[1] = (unsigned short)seed;
  __c_seed48[2] = (unsigned short)((unsigned long)seed >> 16);
  __c_multiplier48 = 0x5deece66dULL;
  __c_increment48 = 11;
}
