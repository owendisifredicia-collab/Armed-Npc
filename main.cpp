#include <algorithm>
#include <cstdint>

#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/entity/Entity.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/entity/PedDamageResponseCalculator.h>
#include <aml-psdk/game_sa/enum/PedEnums.h>
#include <aml-psdk/game_sa/enum/WeaponType.h>
#include <aml-psdk/game_sa/other/Pools.h>
#include <aml-psdk/game_sa/utils/OpcodeCaller.h>

MYMODCFGNAME(net.owendisifredicia.armednpc, ArmedNpc, 0.2.0, Owen, ArmedNpc)

namespace {
constexpr int kHardTrackedLimit = 512;
constexpr int kThreatQueueSize = 24;

enum class Personality : uint8_t { Brave, Normal, Coward, Selfish };

struct TrackedPed {
    int ref = -1;
    Personality personality = Personality::Normal;
    bool armed = false;
    int weaponId = -1;
    bool hasReacted = false;
    uint32_t lastReactionMs = 0;
    bool hasCombatTask = false;
    uint32_t combatTaskUntilMs = 0;
};

struct ThreatEvent {
    int victimRef = -1;
    int attackerRef = -1;
};

TrackedPed g_tracked[kHardTrackedLimit]{};
int g_trackedCount = 0;
ThreatEvent g_threatQueue[kThreatQueueSize]{};
int g_threatRead = 0;
int g_threatWrite = 0;
int g_threatCount = 0;
int g_reactionsThisScan = 0;
uint32_t g_lastScanMs = 0;
uint32_t g_rngState = 0xA341316Cu;
bool g_missingPoolLogged = false;

uint32_t NextRandom() {
    g_rngState ^= g_rngState << 13;
    g_rngState ^= g_rngState >> 17;
    g_rngState ^= g_rngState << 5;
    return g_rngState;
}

int RandomRange(int upperExclusive) {
    if (upperExclusive <= 1) return 0;
    return static_cast<int>(NextRandom() % static_cast<uint32_t>(upperExclusive));
}

int ClampInt(int value, int low, int high) {
    return std::max(low, std::min(value, high));
}

float ClampFloat(float value, float low, float high) {
    return std::max(low, std::min(value, high));
}

bool IsCivilian(CPed* ped) {
    if (!ped || ped->IsPlayer()) return false;
    switch (static_cast<ePedType>(ped->m_nPedType)) {
        case PED_TYPE_CIVMALE:
        case PED_TYPE_CIVFEMALE:
        case PED_TYPE_DEALER:
        case PED_TYPE_CRIMINAL:
        case PED_TYPE_BUM:
        case PED_TYPE_PROSTITUTE:
            return true;
        default:
            return false;
    }
}

bool IsAliveOnFoot(CPed* ped) {
    return ped && ped->GetHealth() > 0.0f &&
           ped->m_ePedState != PEDSTATE_DEAD &&
           ped->m_ePedState != PEDSTATE_DIE &&
           ped->m_ePedState != PEDSTATE_DIE_BY_STEALTH &&
           !ped->bInVehicle;
}

float DistanceSquared(const CVector& a, const CVector& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

int FindTracked(int ref) {
    for (int i = 0; i < g_trackedCount; ++i)
        if (g_tracked[i].ref == ref) return i;
    return -1;
}

void RemoveTrackedAt(int index) {
    if (index < 0 || index >= g_trackedCount) return;
    for (int i = index; i + 1 < g_trackedCount; ++i)
        g_tracked[i] = g_tracked[i + 1];
    --g_trackedCount;
    g_tracked[g_trackedCount] = {};
    g_tracked[g_trackedCount].ref = -1;
}

void PruneStaleRefs() {
    for (int i = 0; i < g_trackedCount;) {
        CPed* ped = CPools::GetPed(g_tracked[i].ref);
        if (!ped || ped->GetHealth() <= 0.0f ||
            ped->m_ePedState == PEDSTATE_DEAD ||
            ped->m_ePedState == PEDSTATE_DIE ||
            ped->m_ePedState == PEDSTATE_DIE_BY_STEALTH) {
            RemoveTrackedAt(i);
        } else {
            ++i;
        }
    }
}

Personality ChoosePersonality() {
    const int brave = ClampInt(cfg->GetInt("BraveWeight", 15, "PERSONALITY"), 0, 10000);
    const int normal = ClampInt(cfg->GetInt("NormalWeight", 35, "PERSONALITY"), 0, 10000);
    const int coward = ClampInt(cfg->GetInt("CowardWeight", 25, "PERSONALITY"), 0, 10000);
    const int selfish = ClampInt(cfg->GetInt("SelfishWeight", 25, "PERSONALITY"), 0, 10000);
    const int total = brave + normal + coward + selfish;
    if (total <= 0) return Personality::Normal;

    int roll = RandomRange(total);
    if ((roll -= brave) < 0) return Personality::Brave;
    if ((roll -= normal) < 0) return Personality::Normal;
    if ((roll -= coward) < 0) return Personality::Coward;
    return Personality::Selfish;
}

int ChooseWeapon() {
    const bool pistolEnabled = cfg->GetBool("PistolEnabled", true, "WEAPONS");
    const bool uziEnabled = cfg->GetBool("MicroUziEnabled", true, "WEAPONS");
    const int pistolWeight = pistolEnabled
        ? ClampInt(cfg->GetInt("PistolWeight", 50, "WEAPONS"), 0, 10000) : 0;
    const int uziWeight = uziEnabled
        ? ClampInt(cfg->GetInt("MicroUziWeight", 50, "WEAPONS"), 0, 10000) : 0;
    const int total = pistolWeight + uziWeight;
    if (total <= 0) return -1;

    if (RandomRange(total) < pistolWeight)
        return ClampInt(cfg->GetInt("PistolWeaponId", 22, "WEAPONS"), 1, 46);
    return ClampInt(cfg->GetInt("MicroUziWeaponId", 28, "WEAPONS"), 1, 46);
}

void TrackNewCivilian(CPed* ped) {
    if (!IsCivilian(ped) || !IsAliveOnFoot(ped)) return;
    const int ref = CPools::GetPedRef(ped);
    if (ref < 0 || FindTracked(ref) >= 0) return;

    const int maxTracked = ClampInt(
        cfg->GetInt("MaxTrackedPeds", 256, "GENERAL"), 1, kHardTrackedLimit);
    if (g_trackedCount >= maxTracked || g_trackedCount >= kHardTrackedLimit) return;

    TrackedPed& entry = g_tracked[g_trackedCount++];
    entry.ref = ref;
    entry.personality = ChoosePersonality();

    const int chance = ClampInt(cfg->GetInt("WeaponChance", 100, "GENERAL"), 0, 100);
    if (RandomRange(100) >= chance) return;

    const int weaponId = ChooseWeapon();
    if (weaponId < 0) return;

    const uint32_t ammo = (weaponId == 22) ? 60u : 120u;
    const int result = ped->GiveWeapon(static_cast<eWeaponType>(weaponId), ammo, true);
    entry.armed = (result >= 0);
    if (entry.armed) {
        entry.weaponId = weaponId;
        ped->SetCurrentWeapon(static_cast<eWeaponType>(weaponId));
        logger->Info("Armed civilian ref=%d weapon=%d personality=%u",
                     ref, weaponId, static_cast<unsigned>(entry.personality));
    }
}

void QueueThreat(int victimRef, int attackerRef) {
    if (victimRef < 0 || attackerRef < 0 || victimRef == attackerRef) return;

    // Coalesce repeated hit events for the same pair while they are queued.
    for (int i = 0, pos = g_threatRead; i < g_threatCount; ++i) {
        if (g_threatQueue[pos].victimRef == victimRef &&
            g_threatQueue[pos].attackerRef == attackerRef) return;
        pos = (pos + 1) % kThreatQueueSize;
    }

    if (g_threatCount == kThreatQueueSize) {
        g_threatRead = (g_threatRead + 1) % kThreatQueueSize;
        --g_threatCount;
    }
    g_threatQueue[g_threatWrite] = {victimRef, attackerRef};
    g_threatWrite = (g_threatWrite + 1) % kThreatQueueSize;
    ++g_threatCount;
}

bool PopThreat(ThreatEvent& event) {
    if (g_threatCount <= 0) return false;
    event = g_threatQueue[g_threatRead];
    g_threatRead = (g_threatRead + 1) % kThreatQueueSize;
    --g_threatCount;
    return true;
}

void ApplyFleeTask(int defenderRef, int attackerRef) {
    const float radius = ClampFloat(cfg->GetFloat("FleeRadius", 45.0f, "REACTION"), 10.0f, 200.0f);
    const int duration = ClampInt(cfg->GetInt("FleeDurationMs", 7000, "REACTION"), 1000, 30000);
    Command<TASK_SMART_FLEE_CHAR>(defenderRef, attackerRef, radius, duration);
}

void ApplyDefendTask(int defenderRef, int attackerRef) {
    // 05E2 / TASK_KILL_CHAR_ON_FOOT is the weapon-using combat task.
    // The timed 07A5 task can fall back to the ped's unarmed fight style.
    Command<TASK_KILL_CHAR_ON_FOOT>(defenderRef, attackerRef);
}

void ProcessExpiredCombatTasks(uint32_t now) {
    for (int i = 0; i < g_trackedCount; ++i) {
        TrackedPed& entry = g_tracked[i];
        if (!entry.hasCombatTask || static_cast<int32_t>(now - entry.combatTaskUntilMs) < 0)
            continue;
        if (CPed* ped = CPools::GetPed(entry.ref)) {
            if (IsAliveOnFoot(ped)) Command<CLEAR_CHAR_TASKS>(entry.ref);
        }
        entry.hasCombatTask = false;
    }
}

void OnWeaponFire(CWeapon* /*weapon*/, CEntity* owner, CVector* /*start*/,
                  CVector* /*barrel*/, CEntity* target, CVector* targetPos,
                  CVector* /*driveByPos*/) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("ReactToGunfire", true, "REACTION")) return;
    if (!owner || !owner->IsPed()) return;

    CPed* shooter = static_cast<CPed*>(owner);
    const int shooterRef = CPools::GetPedRef(shooter);
    if (shooterRef < 0) return;

    CPed* victim = nullptr;
    if (target && target->IsPed()) {
        CPed* targetPed = static_cast<CPed*>(target);
        if (targetPed->IsPlayer() || FindTracked(CPools::GetPedRef(targetPed)) >= 0)
            victim = targetPed;
    }

    // When the shot has no ped lock (missed shots / free aim), infer the
    // civilian nearest to the shot's target position so nearby armed peds
    // can still react to gunfire instead of waiting for a bullet hit.
    if (!victim && targetPos) {
        const float radius = ClampFloat(
            cfg->GetFloat("GunfireVictimRadius", 18.0f, "REACTION"), 5.0f, 60.0f);
        const float radiusSqr = radius * radius;
        float nearestSqr = radiusSqr;
        for (int i = 0; i < g_trackedCount; ++i) {
            if (g_tracked[i].ref == shooterRef) continue;
            CPed* candidate = CPools::GetPed(g_tracked[i].ref);
            if (!candidate || !IsAliveOnFoot(candidate)) continue;
            const float distanceSqr = DistanceSquared(candidate->GetPosition(), *targetPos);
            if (distanceSqr <= nearestSqr) {
                nearestSqr = distanceSqr;
                victim = candidate;
            }
        }
    }

    if (!victim) return;
    QueueThreat(CPools::GetPedRef(victim), shooterRef);
}

void ProcessThreat(const ThreatEvent& threat, uint32_t now, int& reactionsThisScan) {
    CPed* victim = CPools::GetPed(threat.victimRef);
    CPed* attacker = CPools::GetPed(threat.attackerRef);
    if (!victim || !attacker || attacker->GetHealth() <= 0.0f) return;
    if (attacker->m_ePedState == PEDSTATE_DEAD ||
        attacker->m_ePedState == PEDSTATE_DIE ||
        attacker->m_ePedState == PEDSTATE_DIE_BY_STEALTH) return;
    if (victim->GetHealth() <= 0.0f) return;

    const bool victimIsPlayer = victim->IsPlayer();
    const int victimTrackIndex = FindTracked(threat.victimRef);
    const bool victimIsTrackedCivilian = victimTrackIndex >= 0;

    if (victimIsPlayer && !cfg->GetBool("ReactToPlayerAttack", true, "REACTION")) return;
    if (!victimIsPlayer && (!victimIsTrackedCivilian ||
        !cfg->GetBool("ReactToCivilianAttack", true, "REACTION"))) return;

    const float radius = ClampFloat(cfg->GetFloat("ThreatRadius", 25.0f, "REACTION"), 5.0f, 100.0f);
    const float radiusSqr = radius * radius;
    const uint32_t cooldown = static_cast<uint32_t>(ClampInt(
        cfg->GetInt("ReactionCooldownMs", 5000, "REACTION"), 500, 60000));
    const int maxReactions = ClampInt(
        cfg->GetInt("MaxReactionsPerScan", 4, "PERFORMANCE"), 1, 32);
    const float normalHelpChance = static_cast<float>(ClampInt(
        cfg->GetInt("NormalHelpChance", 55, "PERSONALITY"), 0, 100));

    for (int i = 0; i < g_trackedCount && reactionsThisScan < maxReactions; ++i) {
        TrackedPed& entry = g_tracked[i];
        CPed* defender = CPools::GetPed(entry.ref);
        if (!defender || !IsAliveOnFoot(defender)) continue;

        const bool isVictim = (entry.ref == threat.victimRef);
        // The shooter must never be selected as one of their own defenders.
        if (entry.ref == threat.attackerRef) continue;
        if (isVictim) {
            if (!cfg->GetBool("SelfDefense", true, "REACTION")) continue;
        } else {
            if (entry.personality == Personality::Selfish) continue;
            if (!entry.armed && entry.personality != Personality::Coward) continue;
            if (!victimIsPlayer && !cfg->GetBool("DefendCivilians", true, "PERSONALITY")) continue;
            if (victimIsPlayer && !cfg->GetBool("DefendPlayer", true, "PERSONALITY")) continue;
            if (entry.personality == Personality::Normal &&
                RandomRange(100) >= static_cast<int>(normalHelpChance)) continue;
        }

        if (DistanceSquared(defender->GetPosition(), victim->GetPosition()) > radiusSqr) continue;
        if (entry.hasReacted && static_cast<uint32_t>(now - entry.lastReactionMs) < cooldown) continue;

        // Cowards may flee when witnessing violence, but must defend themselves
        // when they are the actual victim of the attack.
        if (entry.personality == Personality::Coward && !isVictim) {
            ApplyFleeTask(entry.ref, threat.attackerRef);
        } else {
            if (!entry.armed || entry.weaponId < 0) continue;
            // Re-select the assigned firearm immediately before issuing the
            // combat task so the AI does not fall back to its unarmed style.
            defender->SetCurrentWeapon(static_cast<eWeaponType>(entry.weaponId));
            ApplyDefendTask(entry.ref, threat.attackerRef);
            const uint32_t duration = static_cast<uint32_t>(ClampInt(
                cfg->GetInt("AttackDurationMs", 5000, "REACTION"), 1000, 15000));
            entry.hasCombatTask = true;
            entry.combatTaskUntilMs = now + duration;
        }

        entry.hasReacted = true;
        entry.lastReactionMs = now;
        ++reactionsThisScan;
        logger->Info("Reaction ped=%d target=%d personality=%u",
                     entry.ref, threat.attackerRef, static_cast<unsigned>(entry.personality));
    }
}

void ProcessThreatQueue(uint32_t now) {
    const int maxReactions = ClampInt(
        cfg->GetInt("MaxReactionsPerScan", 4, "PERFORMANCE"), 1, 32);
    if (g_reactionsThisScan >= maxReactions) return;
    ThreatEvent threat;
    int processedEvents = 0;
    while (processedEvents < kThreatQueueSize && PopThreat(threat)) {
        ProcessThreat(threat, now, g_reactionsThisScan);
        ++processedEvents;
        if (g_reactionsThisScan >= maxReactions) break;
    }
}

void ScanPedPool() {
    CPedPool* pool = CPools::ms_pPedPool;
    if (!pool || !pool->m_pObjects || !pool->m_byteMap || pool->m_nSize <= 0) {
        if (!g_missingPoolLogged) {
            logger->Print(LogP_Warn, "Ped pool is not ready; waiting for the next scan");
            g_missingPoolLogged = true;
        }
        return;
    }

    g_missingPoolLogged = false;
    PruneStaleRefs();
    for (int i = 0; i < pool->m_nSize; ++i) {
        CPed* ped = pool->GetAt(i);
        if (ped) TrackNewCivilian(ped);
    }
}
} // namespace

ON_MOD_LOAD() {
    logger->SetTag("ArmedNpc");
    cfg->Init();

    g_rngState ^= CTimer::GetTimeMS();
    if (g_rngState == 0) g_rngState = 0xA341316Cu;

    logger->Info("ArmedNpc 0.2.0 loaded");
    Events::weaponFireEvent += OnWeaponFire;

    Events::pedDamageResponseEvent += [](
        CPedDamageResponseCalculator* calculator,
        CPed* victim,
        CPedDamageResponse& response,
        bool /*speak*/) {
        if (!cfg->GetBool("Enabled", true, "GENERAL")) return;
        if (!calculator || !victim || !response.m_bAffectsPed) return;
        const CEntity* inflictor = calculator->m_pInflictor;
        if (!inflictor || !inflictor->IsPed()) return;

        CPed* attacker = static_cast<CPed*>(const_cast<CEntity*>(inflictor));
        const int victimRef = CPools::GetPedRef(victim);
        const int attackerRef = CPools::GetPedRef(attacker);
        QueueThreat(victimRef, attackerRef);
    };

    Events::gameProcessEvent += []() {
        if (!cfg->GetBool("Enabled", true, "GENERAL")) return;

        const uint32_t now = CTimer::GetTimeMS();
        const uint32_t interval = static_cast<uint32_t>(ClampInt(
            cfg->GetInt("ScanIntervalMs", 750, "GENERAL"), 100, 10000));
        if (static_cast<uint32_t>(now - g_lastScanMs) >= interval) {
            g_lastScanMs = now;
            g_reactionsThisScan = 0;
            ScanPedPool();
        }

        // Drain the small, bounded threat queue every frame so defensive
        // reactions do not wait for the next ped-pool scan interval.
        ProcessThreatQueue(now);
        ProcessExpiredCombatTasks(now);
    };
}
