# Armed NPC — GTA San Andreas Android

Native AML plugin for GTA SA Android 2.10 ARM64. Target output: one library, `libArmedNpc.so`.

## Implemented in source (0.2.0)

- Periodic ped-pool scan; no full-world scan every frame.
- Civilian-only tracking; player, police, gangs and mission ped types are excluded.
- One-time weapon roll per observed civilian: Pistol (22) or Micro Uzi (28), with configurable chance and weights (default 100%). Assigned firearms are explicitly selected before combat.
- Persistent per-ped personality: Brave, Normal, Coward, or Selfish.
- Uses the PSDK ped damage-response event to detect melee and bullet hits against the player or a tracked civilian.
- Uses the PSDK weapon-fire event to detect gunshots; when free-aim has no ped target, it checks for the nearest tracked civilian around the shot target position.
- Armed civilians defend themselves with their assigned firearm when attacked.
- Armed nearby civilians can join in with their assigned firearm when they detect an attack or gunfire.
- Normal civilians use a configurable probability to join an eligible defense.
- Cowards flee when witnessing violence, but defend themselves when they are directly attacked.
- Selfish civilians only defend themselves.
- Reaction cooldown is per civilian; repeated damage events are coalesced in a bounded queue.
- Reaction count per scan is capped to avoid bursts of task injection.

Combat uses GTA SA `TASK_KILL_CHAR_ON_FOOT` (opcode 05E2), which directs the ped to attack with its currently selected weapon. The plugin explicitly re-selects the assigned firearm before issuing the task, then clears the combat task after `AttackDurationMs` so ambient AI can resume. Coward flee behavior continues to use `TASK_SMART_FLEE_CHAR`.

## Build

The project pins the official AML PSDK and AML mod template as Git submodules.

```sh
git clone --recurse-submodules https://github.com/owendisifredicia-collab/Armed-Npc.git
cd Armed-Npc
ndk-build
```

Target ABI: `arm64-v8a`; NDK C++17. Output: `libs/arm64-v8a/libArmedNpc.so`.

GitHub Actions also attempts an ARM64 build on each push to `main` and uploads the plugin as the `ArmedNpc-ARM64` artifact when successful.

## Configuration

Edit `configs/ArmedNpc.ini`. The plugin config name is `ArmedNpc`; use the same keys in the active AML config file.

- `GENERAL`: Enabled, WeaponChance, MaxTrackedPeds, ScanIntervalMs
- `WEAPONS`: PistolEnabled, PistolWeaponId, PistolWeight, MicroUziEnabled, MicroUziWeaponId, MicroUziWeight
- `PERSONALITY`: BraveWeight, NormalWeight, CowardWeight, SelfishWeight, NormalHelpChance, DefendPlayer, DefendCivilians
- `REACTION`: SelfDefense, ReactToPlayerAttack, ReactToCivilianAttack, ReactToGunfire, ThreatRadius, GunfireVictimRadius, ReactionCooldownMs, AttackDurationMs, FleeRadius, FleeDurationMs
- `PERFORMANCE`: MaxReactionsPerScan

## Verification status

Source and ARM64 CI build workflow are committed. Runtime behavior still requires an actual GTA SA Android 2.10 ARM64 test. Do not treat a successful source commit as proof that the binary builds or that game tasks behave correctly.
