#ifndef worlds_trace_h
#define worlds_trace_h

#include "wren_value.h"

// The compiler keeps each local's name and scope with these, for the line tracer.
void worldsRecordLocal(FnDebug* debug, const char* name, int length, int slot, int start);
void worldsEndLocal(FnDebug* debug, int slot, int end);

#endif
