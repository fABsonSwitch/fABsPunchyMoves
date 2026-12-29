#pragma once
#include "MovesMotion.h"

namespace punchy_moves::movement {
struct SurfaceDriver {
    double fenceBlend{},waterBlend{};
    bool water{};
    void advance(Sample const& s,ControllerState& state) {
        bool eligible=!s.flying && !s.gliding && !s.climbing && !s.crawling && !s.swimming &&
                      !s.underwater && s.riding.empty() && state.fall<=0.;
        bool fence=eligible && s.grounded && s.fence;
        water=eligible && !fence && (s.wading || (water && !s.grounded && s.nearShallow));
        state.balance=fence?"fence_position":water?"walk_on_water_position":"";
        // Java HoldLayer uses 8/s in and 4/s out, followed by smootherstep.
        fenceBlend=std::clamp(fenceBlend+(fence?.4:-.2),0.,1.);
        waterBlend=std::clamp(waterBlend+(water?.4:-.2),0.,1.);
    }
    void apply(Bundle const& b,Pose& base) const {
        if (fenceBlend<=0. && waterBlend<=0.) return;
        auto f=smoother(fenceBlend),w=smoother(waterBlend);
        auto total=std::max(1.,f+w);
        Rules rules(b);
        if (f>0.) add(base,frame(rules.clip("fence","pose"),0),f/total);
        if (w>0.) add(base,frame(rules.clip("walk_on_water","pose"),0),w/total);
    }
};
} // namespace punchy_moves::movement
