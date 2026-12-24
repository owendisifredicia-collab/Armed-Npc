# Armed NPC — GTA San Andreas Android

A native AML plugin project for GTA SA Android 2.10 ARM64.

## Planned behavior

- Assign a weapon once when a civilian ped is first observed after spawning.
- Randomly choose Pistol or Micro Uzi from configurable weights.
- Give each civilian a persistent personality: Brave, Normal, Coward, or Selfish.
- React to credible nearby threats; do not make armed civilians hostile by default.
- Brave/Normal civilians may defend nearby civilians or the player.
- Cowards prioritize fleeing; Selfish civilians defend themselves only.
- Avoid repeated weapon assignment and repeated task injection.

## Target

- GTA SA Android 2.10 (64-bit)
- Android Mod Loader (AML)
- Android NDK, C++17
- One plugin library: `libArmedNpc.so`

## Configuration

See `configs/ArmedNpc.ini`.

## Development status

Initial project specification/configuration only. Native hooks and game calls must be implemented against the exact AML PSDK headers and verified GTA SA 2.10 ARM64 symbols before a binary is considered build-ready. No compiled binary is claimed at this stage.
