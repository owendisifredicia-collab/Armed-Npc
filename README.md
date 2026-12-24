# Armed NPC — GTA San Andreas Android

Native AML plugin for GTA SA Android 2.10 ARM64. The target output is a single library: `libArmedNpc.so`.

## Implemented in source (0.1.0)

- Scans the game's ped pool on a configurable interval (default 750 ms), not every frame.
- Recognizes civilian ped types and ignores player, police, gang and mission peds.
- Rolls weapon chance only once per observed ped.
- Chooses Pistol (weapon ID 22) or Micro Uzi (weapon ID 28) using configurable weights.
- Assigns one persistent random personality per tracked ped: Brave, Normal, Coward, or Selfish.
- Removes stale ped references when pool slots are recycled.

## Still to implement

- Threat detection and defensive reactions.
- Brave/Normal helping the player or nearby civilians.
- Coward flee behavior and Selfish self-defense behavior.
- Reaction cooldowns and per-scan reaction caps.

Armed civilians are not made hostile by the current 0.1.0 source.

## Build

This project uses the official AML PSDK and AML's mod template as Git submodules.

```sh
git clone --recurse-submodules https://github.com/owendisifredicia-collab/Armed-Npc.git
cd Armed-Npc
ndk-build
```

Build target: `arm64-v8a`. The resulting library is `libs/arm64-v8a/libArmedNpc.so`.

Requirements: Android NDK and C++17. The submodules are pinned to the commits recorded in this repository; initialize them with `git submodule update --init --recursive` if the repository was cloned without `--recurse-submodules`.

## Configuration

`configs/ArmedNpc.ini` is the editable reference configuration. The plugin uses AML's configuration interface with the config name `ArmedNpc`; make sure the active AML config for this mod contains the same values.

Supported in 0.1.0:
- `GENERAL.Enabled`
- `GENERAL.WeaponChance`
- `GENERAL.MaxTrackedPeds`
- `GENERAL.ScanIntervalMs`
- `WEAPONS.PistolEnabled`, `PistolWeaponId`, `PistolWeight`
- `WEAPONS.MicroUziEnabled`, `MicroUziWeaponId`, `MicroUziWeight`
- `PERSONALITY.BraveWeight`, `NormalWeight`, `CowardWeight`, `SelfishWeight`

The `REACTION` and `PERFORMANCE` keys are reserved for the next implementation phase and are not active yet.

## Verification status

Native source and ARM64 build scaffolding are committed. A compiled `.so` has **not** been produced or runtime-tested yet; do not treat this source snapshot as a finished release.
