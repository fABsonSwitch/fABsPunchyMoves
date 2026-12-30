#pragma once
#include "MovesView.h"
#include <optional>

class LocalPlayer;
namespace punchy_moves {
struct Bundle;
struct Sample;
namespace movement { struct SwimHeightFrame; }
namespace camera {
struct Settings {
    bool enabled{true};
    float horizontal{1.17f}, vertical{-.11f}, depth{2.5f}, fov{70.f};
    float rotationYaw{}, rotationPitch{};
    bool fenceCamera{true}, ladderCamera{true}, proximityCamera{true}, elytraCamera{true};
    bool mapCamera{true}, bowAndCrossbowCameraFix{true}, spearAndTridentCameraFix{true};
    bool ladderBodyLock{true};
};

bool cameraKeysAvailable() noexcept;
bool foreignEditor() noexcept;
bool install();
bool uninstall();
void profiles(Bundle const& bundle);
void reset();

// Call on the local client tick, including while suspended. No player pointers
// are retained across calls. Reset on world exit and player replacement.
void publish(unsigned slot, ::LocalPlayer& player, Sample const& sample,
             Settings const& settings, ModeSignal epic, bool activeWorld,
             movement::SwimHeightFrame const& swimming);
bool orbiting(unsigned slot, std::uint64_t actor, int tick);
bool applied(unsigned slot, std::uint64_t actor, int tick);
bool hideAvatar(unsigned slot, std::uint64_t actor, int tick);

// The shoulder key flips the *active request*. Persist the optional result.
// The editor separately sets an explicit preference, including re-enabling
// the saved camera after F5. F5 itself never writes settings.
std::optional<bool> toggle(unsigned slot);
void setEnabled(unsigned slot, bool on);
void vanillaPerspective(unsigned slot);
bool toggleFreeCamera(unsigned slot,bool* active=nullptr);
// The installed turn hook passes native degrees after sensitivity.
bool turnFreeCamera(unsigned slot, float yawDegrees, float pitchDegrees);
} // namespace camera
} // namespace punchy_moves
