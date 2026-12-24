#include <algorithm>
#include <cstdint>

#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/enum/PedEnums.h>
#include <aml-psdk/game_sa/enum/WeaponType.h>
#include <aml-psdk/game_sa/other/Pools.h>

MYMODCFGNAME(net.owendisifredicia.armednpc, ArmedNpc, 0.1.0, Owen, ArmedNpc)

namespace {
constexpr int kHardTrackedLimit = 512;

enum class Personality : uint8_t { Brave, Normal, Coward, Selfish };

struct TrackedPed {
    int ref = -1;
    Personality personality = Personality::Normal;
    bool weaponRolled = false;
};

TrackedPed g_tracked[kHardTrackedLimit]{};
int g_trackedCount = 0;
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

bool IsCivilian(const CPed* ped) {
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
        if (!CPools::GetPed(g_tracked[i].ref)) RemoveTrackedAt(i);
        else ++i;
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
    if (!IsCivilian(ped) || ped->GetHealth() <= 0.0f) return;
    const int ref = CPools::GetPedRef(ped);
    if (ref < 0 || FindTracked(ref) >= 0) return;

    const int maxTracked = ClampInt(
        cfg->GetInt("MaxTrackedPeds", 256, "GENERAL"), 1, kHardTrackedLimit);
    if (g_trackedCount >= maxTracked || g_trackedCount >= kHardTrackedLimit) return;

    TrackedPed& entry = g_tracked[g_trackedCount++];
    entry.ref = ref;
    entry.personality = ChoosePersonality();
    entry.weaponRolled = true;

    const int chance = ClampInt(cfg->GetInt("WeaponChance", 65, "GENERAL"), 0, 100);
    if (RandomRange(100) >= chance) return;

    const int weaponId = ChooseWeapon();
    if (weaponId < 0) return;
    const uint32_t ammo = (weaponId == 22) ? 60u : 120u;
    const int result = ped->GiveWeapon(static_cast<eWeaponType>(weaponId), ammo, true);
    if (result >= 0) {
        logger->Info("Armed civilian ref=%d weapon=%d personality=%u",
                     ref, weaponId, static_cast<unsigned>(entry.personality));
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

    logger->Info("ArmedNpc 0.1.0 loaded");
    Events::gameProcessEvent += []() {
        if (!cfg->GetBool("Enabled", true, "GENERAL")) return;
        const uint32_t now = CTimer::GetTimeMS();
        const uint32_t interval = static_cast<uint32_t>(ClampInt(
            cfg->GetInt("ScanIntervalMs", 750, "GENERAL"), 100, 10000));
        if (static_cast<uint32_t>(now - g_lastScanMs) < interval) return;
        g_lastScanMs = now;
        ScanPedPool();
    };
}
