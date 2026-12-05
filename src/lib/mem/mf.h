#ifndef LIB_MEM_MF_H
#define LIB_MEM_MF_H

#include <time.h>

#include "lib/types.h"
#include "lib/sys/polling.h"

MappedFile* mapFile(Memory* mem, Polling* polling, const char* path);
void unmapFile(MappedFile* file);

time_t mfModDate(MappedFile* file);

Slice mfAsSlice(MappedFile* file);

#endif