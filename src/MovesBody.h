#pragma once
#include "MovesSampler.h"
#include <atomic>
#include <memory>
#include <cstdint>

namespace punchy_moves::body {
// Optional Epic Fight stock pose for one replay draw. The recorded
// hierarchy already includes its waist and the authored wrist sockets.
struct Recorded {
    using Read=std::uint32_t(*)(std::uint64_t,std::uint64_t,std::int64_t,
                                char const*,float*,std::uint32_t) noexcept;
    std::array<float,bones*9> data{};
    std::uint32_t mask{};
    bool has(size_t bone) const noexcept { return (mask&(1u<<bone))!=0; }
    bool valid() const noexcept {
        if (!mask || (mask>>bones)) return false;
        for (size_t i=0;i<bones;++i) if (has(i))
            for (size_t j=0;j<9;++j) {
                auto v=data[9*i+j];
                if (!std::isfinite(v) || std::abs(v)>(j<3?128.f:j<6?36000.f:16.f) ||
                    (j>=6 && v<=0.f)) return false;
            }
        return true;
    }
    bool socket(std::uint32_t hand,float* out) const noexcept {
        auto i=size_t(Bone::RightItem)+hand;
        if (hand>1 || !has(i) || !out) return false;
        auto const* p=&data[i*9];
        // Punchy builds its remote item basis after the arm with
        // Rx(-90) Ry(180). Change axes only, preserving ZYX order.
        auto q=rotation::quat({p[3],p[4],p[5]});
        for (int c=0;c<3;++c) {
            Vector v{};
            int j=c==0?0:3-c;
            v[j]=-p[6+j];
            auto t=rotation::transform(q,v);
            out[4*c]=float(-t[0]);out[4*c+1]=float(-t[2]);out[4*c+2]=float(-t[1]);out[4*c+3]=0.f;
        }
        out[12]=-p[0];out[13]=-p[2];out[14]=p[1];out[15]=1.f;
        return true;
    }
};

// Publish a remote item socket only after the owning body has actually
// rendered on this actor, in this hierarchy, for this render frame.
struct RemoteRig {
    struct Draw { std::int64_t serial{}; int hierarchy{}; std::uint32_t count{}; };
    std::atomic<Draw> drawn{Draw{}};
    // The socket pass can run after Playback has advanced. Retain only
    // the pose actually accepted for this same hierarchy and serial.
    struct ReplayDraw { Draw frame; Recorded pose; };
    std::atomic<std::shared_ptr<ReplayDraw const>> lastReplay;
    std::uint32_t item(Draw frame,std::uint32_t hand,float* out) const noexcept {
        auto saved=lastReplay.load();
        if (!saved || saved->frame.serial!=frame.serial || saved->frame.hierarchy!=frame.hierarchy ||
            saved->frame.count!=frame.count) return 0;
        return frame.count | (saved->pose.socket(hand,out)?256u:0u);
    }


    // Epic Fight also evaluates its 75-bone hierarchy for remote players,
    // but its third-person controller selects that rig only for the owner.
    // Prefer the stock draw in either callback order. A jointed-only pack
    // can still supply its own rig on a frame without a stock draw.
    void record(Draw candidate) noexcept {
        auto seen=drawn.load();
        do {
            if (candidate.serial==seen.serial && candidate.count==75 &&
                (seen.count==17 || seen.count==22 || seen.count==26)) return;
        } while (!drawn.compare_exchange_weak(seen,candidate));
    }
};

struct Frame {
    std::uint32_t slot{};
    std::uint64_t actor{};
    std::int32_t tick{}, dimension{};
    float alpha{};
    std::uintptr_t remote{}; // Actor identity only. Never dereferenced by the lookup.
    RemoteRig** accepted{};
    float* turn{}; // Optional render-only body yaw delta supplied by the lookup.
    Recorded* playback{};
    bool allowParkour{}; // Local locomotion, after priority actions have yielded.
};
// The timestamp and draw acceptance travel together. An alpha of zero
// is a valid draw at the start of a tick. Only -1 means no accepted draw.
using Receipt=std::shared_ptr<std::atomic<float>>;
// The lookup returns the sampled replay fraction in Frame::alpha. Only a
// successful draw commits that fraction for the next touchdown.
using Lookup = Receipt (*)(Frame&, Pose&) noexcept;

// The callback returns a fully composed model-space pose. It must not advance
// the simulation when called more than once for one actor and render frame.
bool install(Lookup lookup);
bool uninstall();
void reset() noexcept;

struct Stats {
    std::uint64_t stock{}, epic{}, rejected{}, foreign{}, socketWrites{}, socketPasses{};
};
Stats stats() noexcept;
} // namespace punchy_moves::body
