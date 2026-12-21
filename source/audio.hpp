#pragma once
#include "shared.hpp"
// Equivalent atomic operations for the Windows GNU toolchain.
inline LONG ReadAcquire(const volatile LONG* p) {return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
inline void WriteRelease(volatile LONG* p,LONG v) {__atomic_store_n(p,v,__ATOMIC_RELEASE);}
namespace sr::audio {
ipc::GameRing* OpenGameRing();
void CloseGameRing(ipc::GameRing*);
}
