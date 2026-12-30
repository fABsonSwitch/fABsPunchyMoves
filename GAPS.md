# Runtime comparison and integration gaps

## Source evidence

The local Punchy Moves 1.1d Fabric manifest reports 1.1+d and Minecraft 26.4 through 26.4.1. Its embedded Expressions dependency is 1.1.0. The supplied archive contains the animation channels. The JAR and embedded Expressions file carry no matching animation or geometry JSON. Both supplied works carry rights notices. This repository includes only independently written source, tests and documentation. Leave private inputs, cached exports, author content and diagnostics out of any distribution.

| Evidence | Implemented behavior |
|---|---|
| AnimationLibrary.parseClip and namedClip | Prefer a positive declared length. Keep per-hand variants, including the alternate flint naming. |
| AnimationLibrary.Channel.sample and Clip.sample | Interpolate post to pre, return post at exact timestamps and use neighboring controls across looping spline seams. |
| AnimationLibrary.Clip.toModelSpace | Fold the virtual waist into head, torso and arms, with right and left pivots at minus or plus five, two, zero. Compensate idle root rotation about zero, twelve, zero. |
| ClipSequencePlayer and MovingPoseBlend | Preserve both outgoing and incoming clocks through interrupted transitions. Use cubic smoothstep, ZYX quaternion interpolation, additive scale as a unit-relative offset and declared per-bone retention. |
| LocomotionController.tickAmbientAnimations | An eligible direct or wheel trigger cancels ambient music and idle motion, starts a greeting and bypasses the configured retrigger percentage. A movement or activity interruption captures the current pose and ends the greeting. |
| OneShotLayer and PoseTransition | Greeting ramps at 8 per second in and 6 out with quintic smoothing, a one-third-second non-loop outro and 0.125 s internal retarget. Its controller finishes after one duration even for the two loop-tagged emotes. State transitions preserve the last displayed offset with response 6 per second. |
| GaitPhaseMatcher and LocomotionController | The stride clock continues during a sprint jump. At touchdown the phase search compares arms, legs and the direction of each arm swing to the last successful draw of the preceding tick. If an intervening tick had no successful draw, use its simulated end pose. |
| TurnLeanController and DirectionChangeController | Ground turns and direction changes lean the player about a scaled foot pivot. A jump holds the turn angle. A fast forward drop applies a decaying pitch impulse. |
| PassengerRideDynamics and VehicleGrip | Nautilus riders follow the configured height, pitch and bank. Minecart passengers sit back and tuck their legs over five ticks. Free hands follow the cart rim around turns. The mount renderer still needs a separate visual check. |
| MovementTuning and OneShotLayer | The jump matches its landing pose across 97 candidate times. Idle and moving jumps hold that pose until contact. Sprint hops alternate feet. Additive landing strength follows peak descent speed with the reference drop and animation fade from the active pack. |
| Fluid compat v2 | Sequence defaults, overrides, variants, one-handed clips and overlays, hand-relative retention, masks, locomotion influence, phase names and final-frame selection. |
| Java emote manager and wheel | Both invoke the same animation. The original C menu and H, J, K and L direct keys remain metadata. For Bedrock use U after mouse controls are restored, keep direct keys unbound and support per-user remaps. |

Face cues cover selected item and movement reactions. The first matching eye pose and first explicit blink rate are selected independently. Eating, drinking, horn use, aiming and injury use half-pixel masks on supported skins. Full expression coverage, extra face layers, timed reactions and skin compatibility are still under review.

## Client integration

The local client advances the controller on player ticks and interpolates between sampled poses during rendering. The player’s skin stays on the Bedrock rig. Moves applies pose channels at the animation controller boundary and restores them after that draw. GUI portraits, maps, first-person draws, sleeping, spectators and unsupported layouts stay with the game.

Punchy keeps the stock item sockets when it controls the held model. Epic Fight supplies its mode through `EpicFight_InCombatV1`. Moves yields in combat and when the running Epic Fight version cannot report its mode. The optional `PunchyMoves_ViewV1` query distinguishes third-person body and camera ownership for the current actor and tick. It never claims first-person hands or sway. Third-person accessories can call `uint32_t PunchyMoves_HideAvatarV1(uint32_t slot, uint64_t actor, int32_t tick)` on each draw. A return value of 1 hides the local accessory for the same camera transition or obstruction as the body. In native first person the accessory renderer must also exclude its own world layer.

The shoulder camera checks the center of the view against the player’s reach and direct visibility. The selection path leaves projectile trajectories to the game. Liquid picks and Physics Pro water queries keep their native path.

## Verification

The local test client loaded 273 animation entries. The four wheel entries were visible. Shuuba Dance and Hello Both Arms animated the player while the held diamond followed the wrist. Camera editor labels displayed, the changed offset survived closing and reopening, and reset restored the saved default.

Open checks include the complete movement and item set against Java, emote interruptions, face animation, shoulder aim and occlusion, camera transitions, jointed armour, Physics Pro cloth and switching between combat and build modes. Split-screen, remote players, Playback seeking and export need separate checks. Offline sampling tests alone cannot verify these visuals.
