#ifndef ZIRAN_DRIVER_MEMORY_H
#define ZIRAN_DRIVER_MEMORY_H

/* Lets malloc take its memory from the kernel in large pages. Call this before anything
 * allocates memory. */
void driver_prepare_memory(void);
#endif
