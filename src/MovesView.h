#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <atomic>

namespace punchy_moves {
enum class ModeSignal { Absent, Build, Combat, Unknown };
struct ViewFrame {
    std::uint64_t actor{};
    std::int32_t tick{};
    ModeSignal epic{ModeSignal::Absent};
    bool enabled{}, activeWorld{}, bodyApplied{}, cameraApplied{};
    std::uint32_t flags(std::uint64_t requestedActor, std::int32_t requestedTick) const noexcept {
        if (!enabled || !activeWorld || actor==0 || requestedActor!=actor || requestedTick!=tick ||
            epic==ModeSignal::Combat || epic==ModeSignal::Unknown) return 0;
        // Bits 4 and 8 would take sway or both hands from Punchy.
        return (bodyApplied?1u:0u) | (cameraApplied?2u:0u);
    }
};

// Publish only on changes. Querying never calls a foreign module. The host
// resets on pause, actor replacement, dimension change and world teardown.
template<std::size_t Count=4>
class ViewTable {
    std::array<std::atomic<std::shared_ptr<ViewFrame const>>, Count> snapshots{};
public:
    void publish(std::uint32_t slot, ViewFrame value) {
        if (slot<Count) snapshots[slot].store(std::make_shared<ViewFrame const>(value));
    }
    void reset() noexcept {
        for (auto& snapshot : snapshots) snapshot.store(nullptr);
    }
    // A missing pose can also mean "not drawn yet". Only hand back the
    // body after this actor's update has explicitly switched Moves off.
    bool releasesBody(std::uint32_t slot, std::uint64_t actor, std::int32_t tick) const noexcept {
        if (!actor || slot>=Count) return false;
        auto s=snapshots[slot].load();
        return s && s->actor==actor && s->tick==tick && !s->enabled && !s->bodyApplied &&
               (s->epic==ModeSignal::Absent || s->epic==ModeSignal::Build);
    }
    std::uint32_t query(std::uint32_t slot, std::uint64_t actor, std::int32_t tick) const noexcept {
        if (slot>=Count) return 0;
        auto s=snapshots[slot].load();
        return s ? s->flags(actor,tick) : 0;
    }
};
} // namespace punchy_moves
