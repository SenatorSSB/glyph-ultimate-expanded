#pragma once
#include <cassert>
struct mutex_t { bool held=false; };
inline bool mutex_try_enter(mutex_t *mutex, void *) {
    if (mutex->held) return false;
    mutex->held=true;
    return true;
}
inline void mutex_exit(mutex_t *mutex) { assert(mutex->held); mutex->held=false; }
