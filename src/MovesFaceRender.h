#pragma once
#include <cstdint>
#include <glm/glm.hpp>
class LocalPlayer;
class BaseActorRenderContext;
namespace punchy_moves {
struct Sample;
namespace face {
void reset() noexcept;
void publish(unsigned slot,::LocalPlayer& player,Sample const& sample,bool playing) noexcept;
// Only called inside a validated local-player body draw, after the engine
// has evaluated its final matrices and before the scoped pose is restored.
void draw(::BaseActorRenderContext& ctx,::LocalPlayer& player,std::int64_t serial,
          glm::mat4 const& head) noexcept;
} // namespace face
} // namespace punchy_moves
