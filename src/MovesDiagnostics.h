#pragma once
#ifdef PUNCHY_MOVES_TRACE
#include "ll/api/mod/NativeMod.h"
#include <fstream>
#include <mutex>
#include <atomic>
namespace punchy_moves::trace {
inline std::atomic<unsigned> steps[15]{};
inline std::mutex lock;
template<class... A> void write(A const&... a) {
    std::lock_guard hold(lock);
    static unsigned lines{};
    if (++lines>2048) return;
    std::ofstream out(ll::mod::NativeMod::current()->getConfigDir()/"motion.log",std::ios::app);
    ((out<<a<<' '),...);
    out<<'\n';
}
inline void counts(){
    write("Geometry",steps[0].load(),steps[1].load(),steps[2].load(),steps[3].load(),steps[4].load(),
          steps[5].load(),steps[6].load(),steps[7].load(),steps[8].load(),steps[9].load(),steps[10].load(),
          steps[11].load(),steps[12].load(),steps[13].load(),steps[14].load());
}
}
#define MOVES_STEP(id) (++::punchy_moves::trace::steps[id])
#else
#define MOVES_STEP(id) ((void)0)
#endif
