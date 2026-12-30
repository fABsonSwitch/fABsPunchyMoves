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
