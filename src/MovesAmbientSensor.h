#pragma once
#include "MovesSample.h"

class LocalPlayer;

namespace punchy_moves::ambient {
struct Scan {
    int tick{};
    bool ready{},nearby{};
    bool due(int now,int interval) const {
        auto age=std::int64_t(now)-tick;
        return !ready || age<0 || age>=interval;
    }
    static bool inRange(double x,double y,double z,double radius) {
        return x*x+y*y+z*z<=radius*radius;
    }
};
void observe(::LocalPlayer&,Sample&,Bundle const&,Scan&);
} // namespace punchy_moves::ambient
