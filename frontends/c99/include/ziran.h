/* Ziran host capability boundary. These calls leave the portable module and
 * run host code; everything above them stays portable C99. */
#ifndef ZIRAN_HOST_H
#define ZIRAN_HOST_H

/* Prints text through the host output capability. */
void zx_print(const char *text);

/* Calls a host service by name with a request value. */
int zx_service(const char *name);

/* Hashes COUNT 64-byte blocks into the eight 32-bit words of a SHA-256 state, with
 * the processor's own instructions where it has them. */
void __c_sha256_blocks(void *state, const void *blocks, unsigned count);

/* For a program that collects its own objects: finds the addresses from BOUNDS[0] up to
 * BOUNDS[1] that functions still hold in registers, on stacks and in variables that have
 * no address. Stores at most CAPACITY of them at TO and returns how many there are, or
 * -1 on a host that cannot tell. Some may be numbers that only look like an address. */
int __c_live_words(const unsigned bounds[2], unsigned *to, unsigned capacity);

/* Fibers by number, which cost less than those of ziran_value.h. __c_fiber returns a
 * number for the running fiber, or 0 where a host has none. __c_fiber_resume runs a
 * waiting one and returns 0 once it has ended. */
unsigned __c_fiber(void);
int __c_fiber_resume(unsigned fiber);
void __c_fiber_yield(void);

#endif
