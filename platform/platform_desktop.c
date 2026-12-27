#include <stdlib.h>
#include "platform.h"

void *platform_alloc(size_t size) 
{ 
    return calloc(1, size); 
}
void  platform_free(void *ptr)
{ 
    free(ptr); 
}