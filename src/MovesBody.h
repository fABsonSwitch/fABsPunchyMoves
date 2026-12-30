#pragma once
#include "MovesSampler.h"
#include <atomic>
#include <memory>
#include <cstdint>

namespace punchy_moves::body {
// Publish a remote item socket only after the owning body has actually
// rendered on this actor, in this hierarchy, for this render frame.
struct RemoteRig {
    struct Draw { std::int64_t serial{}; int hierarchy{}; std::uint32_t count{}; };
    std::atomic<Draw> drawn{Draw{}};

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
};
// The timestamp and draw acceptance travel together. An alpha of zero
// is a valid draw at the start of a tick. Only -1 means no accepted draw.
using Receipt=std::shared_ptr<std::atomic<float>>;
using Lookup = Receipt (*)(Frame const&, Pose&) noexcept;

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
