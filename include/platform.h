#ifndef PLATFORM_H
#define PLATFORM_H

#include <stddef.h>

void *platform_alloc(size_t size);
void  platform_free(void *ptr);

#endif /* PLATFORM_H */