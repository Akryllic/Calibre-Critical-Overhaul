#include "PCH.h"
#include "Crit.h"

#include "ApiInternal.h"
#include "CritPerks.h"
#include "Locational.h"
#include "Settings.h"
#include "Util.h"
#include "logger.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <format>
#include <random>
#include <string>

namespace
{
    // Ten animation types plus warhammer, which WEAPON_TYPE folds into kTwoHandAxe and WeapTypeWarhammer separates.
    constexpr std::size_t TYPE_COUNT = 11;
    constexpr std::size_t TYPE_WARHAMMER = 10;
    constexpr RE::FormID UNARMED_WEAPON_ID = 0x000001F4;
    constexpr RE::FormID WEAP_TYPE_WARHAMMER = 0x0006D930;

    struct Tuning
    {
        std::atomic<float> chance{ 0.0f };
        std::atomic<float> share{ 1.0f };
    };

    std::array<Tuning, TYPE_COUNT> g_types;

    RE::TESObjectWEAP* g_unarmedWeapon{ nullptr };
    RE::BGSKeyword* g_warhammerKeyword{ nullptr };

    std::atomic_bool g_enabled{ true };
    std::atomic_bool g_npcCrits{ true };
    std::atomic_bool g_notify{ true };
    std::atomic_bool g_resistEnabled{ true };
    std::atomic<float> g_resistFloor{ 0.1f };

    std::atomic<std::int32_t> g_limitMode{ 2 };
    std::atomic<float> g_ceiling{ 50.0f };
    std::atomic<float> g_critDamage{ 0.5f };
    std::atomic<float> g_npcCritDamage{ 0.5f };

    std::atomic_bool g_locationalCrits{ true };
    std::atomic<float> g_headChance{ 1.5f };
    std::atomic<float> g_headDamage{ 1.5f };
    std::atomic<float> g_torsoChance{ 1.0f };
    std::atomic<float> g_torsoDamage{ 1.0f };
    std::atomic<float> g_limbChance{ 1.0f };
    std::atomic<float> g_limbDamage{ 0.7f };

    std::atomic_bool g_magicCrits{ false };
    std::atomic<float> g_magicChance{ 5.0f };
    std::atomic<float> g_magicShare{ 1.0f };

    std::atomic<std::int32_t> g_hitLogRemaining{ 0 };
    std::atomic<std::int32_t> g_critCount{ 0 };

    // Thread-local generator because combat and projectile hits do not execute exclusively on one thread.
    [[nodiscard]] float RandomUnit() noexcept
    {
        static thread_local std::mt19937 rng{ std::random_device{}() };
        std::uniform_real_distribution<float> dist(0.0f, 1.0f);
        return dist(rng);
    }

    // Mode 0 leaves chance uncapped, mode 1 applies a hard cap, and mode 2 applies exponential diminishing returns above half the ceiling.
    [[nodiscard]] float LimitChance(float a_chance) noexcept
    {
        if (a_chance <= 0.0f) {
            return 0.0f;
        }
        const auto mode = g_limitMode.load(std::memory_order_relaxed);
        if (mode == 0) {
            return a_chance;
        }

        const float ceiling = std::max(1.0f, g_ceiling.load(std::memory_order_relaxed));
        if (mode == 1) {
            return std::min(a_chance, ceiling);
        }

        const float soft = ceiling * 0.5f;
        if (a_chance <= soft) {
            return a_chance;
        }
        const float headroom = ceiling - soft;
        return soft + headroom * (1.0f - std::exp(-(a_chance - soft) / headroom));
    }

    // Dispatches CriticalHit::Event and HUD feedback for spell criticals when NotifyOnCrit is enabled (Styyx1/critical-hit-tweaks/src/magic-hits.cpp:56).
    void AnnounceMagicCrit(RE::Actor* a_caster, RE::Actor* a_target)
    {
        if (!g_notify.load(std::memory_order_relaxed) || !a_caster || !a_caster->IsPlayerRef()) {
            return;
        }

        const RE::CriticalHit::Event event{ a_caster, nullptr, false };
        if (auto* source = RE::CriticalHit::GetEventSource()) {
            source->SendEvent(&event);
        }

        if (!a_target || a_target == a_caster) {
            return;
        }
        auto* settings = RE::GameSettingCollection::GetSingleton();
        auto* label = settings ? settings->GetSetting("sCriticalStrike") : nullptr;
        const char* prefix = label ? label->GetString() : nullptr;
        if (!prefix || !prefix[0]) {
            return;
        }
        const auto text = std::string(prefix) + " " + a_target->GetName();
        RE::SendHUDMessage::ShowHUDMessage(text.c_str(), "UISneakAttack");
    }

    [[nodiscard]] float ResistOf(RE::Actor* a_victim, RE::Actor* a_aggressor, RE::TESForm* a_source)
    {
        return CritPerks::EvalIncomingCritResist(
            a_victim,
            a_aggressor,
            a_source,
            g_resistEnabled.load(std::memory_order_relaxed),
            g_resistFloor.load(std::memory_order_relaxed));
    }

    [[nodiscard]] float CombineResist(float a_pepeResist, float a_apiResistMult) noexcept
    {
        if (a_apiResistMult == 1.0f) {
            return a_pepeResist;
        }
        const float raw = a_pepeResist * std::max(0.0f, a_apiResistMult);
        const float floor = g_resistEnabled.load(std::memory_order_relaxed)
                                ? g_resistFloor.load(std::memory_order_relaxed)
                                : 0.0f;
        return std::max(floor, raw);
    }

    [[nodiscard]] std::pair<float, float> LocationalMultipliers(Locational::Part a_part) noexcept
    {
        if (!g_locationalCrits.load(std::memory_order_relaxed)) {
            return { 1.0f, 1.0f };
        }
        switch (a_part) {
        case Locational::Part::Head:
            return { g_headChance.load(std::memory_order_relaxed), g_headDamage.load(std::memory_order_relaxed) };
        case Locational::Part::Torso:
            return { g_torsoChance.load(std::memory_order_relaxed), g_torsoDamage.load(std::memory_order_relaxed) };
        case Locational::Part::Limb:
            return { g_limbChance.load(std::memory_order_relaxed), g_limbDamage.load(std::memory_order_relaxed) };
        default:
            return { 1.0f, 1.0f };
        }
    }

    [[nodiscard]] const char* Who(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return "<none>";
        }
        const auto* name = a_actor->GetName();
        return (name && name[0]) ? name : "<unnamed>";
    }

    // Reads live Health via ActorValueOwner the same way vinymayan/Emergency-Heal/src/Hooks.cpp:390 measures post-hit damage.
    [[nodiscard]] float HealthOf(RE::Actor* a_actor)
    {
        auto* owner = a_actor ? a_actor->AsActorValueOwner() : nullptr;
        return owner ? owner->GetActorValue(RE::ActorValue::kHealth) : 0.0f;
    }

    // Resolves weapon category directly from animationType and the cached WeapTypeWarhammer keyword pointer with zero hot-path map lookups or locks.
    [[nodiscard]] std::uint8_t ResolveType(RE::TESObjectWEAP* a_weapon) noexcept
    {
        if (!a_weapon) {
            return static_cast<std::uint8_t>(RE::WEAPON_TYPE::kHandToHandMelee);
        }

        const auto raw = static_cast<std::uint8_t>(a_weapon->GetWeaponType());
        auto index = raw < TYPE_WARHAMMER ? raw : static_cast<std::uint8_t>(RE::WEAPON_TYPE::kHandToHandMelee);
        if (index == static_cast<std::uint8_t>(RE::WEAPON_TYPE::kTwoHandAxe)) {
            if (g_warhammerKeyword && a_weapon->HasKeyword(g_warhammerKeyword)) {
                index = static_cast<std::uint8_t>(TYPE_WARHAMMER);
            }
        }
        return index;
    }

    [[nodiscard]] RE::TESObjectWEAP* EquippedWeaponOf(RE::Actor* a_actor) noexcept
    {
        if (!a_actor) {
            return nullptr;
        }
        if (auto* right = a_actor->GetEquippedObject(false)) {
            if (auto* weap = right->As<RE::TESObjectWEAP>()) {
                return weap;
            }
        }
        if (auto* left = a_actor->GetEquippedObject(true)) {
            if (auto* weap = left->As<RE::TESObjectWEAP>()) {
                return weap;
            }
        }
        return nullptr;
    }
}

namespace Crit
{
    const char* WeaponTypeName(RE::WEAPON_TYPE a_type) noexcept
    {
        switch (a_type) {
        case RE::WEAPON_TYPE::kHandToHandMelee: return "unarmed";
        case RE::WEAPON_TYPE::kOneHandSword:    return "sword";
        case RE::WEAPON_TYPE::kOneHandDagger:   return "dagger";
        case RE::WEAPON_TYPE::kOneHandAxe:      return "waraxe";
        case RE::WEAPON_TYPE::kOneHandMace:     return "mace";
        case RE::WEAPON_TYPE::kTwoHandSword:    return "greatsword";
        case RE::WEAPON_TYPE::kTwoHandAxe:      return "battleaxe";
        case RE::WEAPON_TYPE::kBow:             return "bow";
        case RE::WEAPON_TYPE::kStaff:           return "staff";
        case RE::WEAPON_TYPE::kCrossbow:        return "crossbow";
        default:                                return "?";
        }
    }

    bool IsEnabled() noexcept
    {
        return g_enabled.load(std::memory_order_relaxed);
    }

    bool IsLocationalActive() noexcept
    {
        return g_enabled.load(std::memory_order_relaxed) && g_locationalCrits.load(std::memory_order_relaxed);
    }

    void LoadTuning()
    {
        struct TypeDefault
        {
            const char* name;
            std::size_t index;
            float chance;
            float share;
        };
        static constexpr std::array<TypeDefault, TYPE_COUNT> keys{ {
            { "Unarmed", 0, 7.0f, 1.0f },
            { "Sword", 1, 7.0f, 1.0f },
            { "Dagger", 2, 10.0f, 0.8f },
            { "WarAxe", 3, 6.0f, 1.1f },
            { "Mace", 4, 5.0f, 1.3f },
            { "Greatsword", 5, 5.0f, 1.3f },
            { "Battleaxe", 6, 5.0f, 1.3f },
            { "Bow", 7, 5.0f, 1.2f },
            { "Staff", 8, 0.0f, 1.0f },
            { "Crossbow", 9, 8.0f, 1.1f },
            { "Warhammer", TYPE_WARHAMMER, 4.0f, 1.6f },
        } };

        g_enabled.store(Settings::GetSetting("Enabled", 1.0f) != 0.0f, std::memory_order_relaxed);
        g_npcCrits.store(Settings::GetSetting("NpcCrits", 1.0f) != 0.0f, std::memory_order_relaxed);
        g_notify.store(Settings::GetSetting("NotifyOnCrit", 1.0f) != 0.0f, std::memory_order_relaxed);
        g_resistEnabled.store(Settings::GetSetting("CritResist", 1.0f) != 0.0f, std::memory_order_relaxed);
        g_resistFloor.store(std::clamp(Settings::GetSetting("CritResistFloor", 10.0f) / 100.0f, 0.0f, 1.0f), std::memory_order_relaxed);
        g_limitMode.store(std::clamp(static_cast<std::int32_t>(Settings::GetSetting("ChanceLimit", 2.0f)), 0, 2), std::memory_order_relaxed);
        g_ceiling.store(Settings::GetSetting("ChanceCeiling", 50.0f), std::memory_order_relaxed);
        g_critDamage.store(std::max(0.0f, Settings::GetSetting("CritDamage", 50.0f) / 100.0f), std::memory_order_relaxed);
        g_npcCritDamage.store(std::max(0.0f, Settings::GetSetting("NpcCritDamage", 50.0f) / 100.0f), std::memory_order_relaxed);

        g_locationalCrits.store(Settings::GetSetting("LocationalCrits", 1.0f) != 0.0f, std::memory_order_relaxed);
        g_headChance.store(std::max(0.0f, Settings::GetSetting("HeadChance", 1.5f)), std::memory_order_relaxed);
        g_headDamage.store(std::max(0.0f, Settings::GetSetting("HeadDamage", 1.5f)), std::memory_order_relaxed);
        g_torsoChance.store(std::max(0.0f, Settings::GetSetting("TorsoChance", 1.0f)), std::memory_order_relaxed);
        g_torsoDamage.store(std::max(0.0f, Settings::GetSetting("TorsoDamage", 1.0f)), std::memory_order_relaxed);
        g_limbChance.store(std::max(0.0f, Settings::GetSetting("LimbChance", 1.0f)), std::memory_order_relaxed);
        g_limbDamage.store(std::max(0.0f, Settings::GetSetting("LimbDamage", 0.7f)), std::memory_order_relaxed);

        g_magicCrits.store(Settings::GetSetting("MagicCrits", 0.0f) != 0.0f, std::memory_order_relaxed);
        g_magicChance.store(std::max(0.0f, Settings::GetSetting("MagicCritChance", 5.0f)), std::memory_order_relaxed);
        g_magicShare.store(std::max(0.0f, Settings::GetSetting("MagicCritShare", 1.0f)), std::memory_order_relaxed);

        for (const auto& entry : keys) {
            g_types[entry.index].chance.store(
                std::max(0.0f, Settings::GetSetting(std::string(entry.name) + "Chance", entry.chance)),
                std::memory_order_relaxed);
            g_types[entry.index].share.store(
                std::max(0.0f, Settings::GetSetting(std::string(entry.name) + "Share", entry.share)),
                std::memory_order_relaxed);
        }

        // Staves never critical in vanilla or Calibre.
        g_types[static_cast<std::size_t>(RE::WEAPON_TYPE::kStaff)].chance.store(0.0f, std::memory_order_relaxed);

        logger::info(
            "Crit: {}, crit damage {:.0f}%, npc crits {} at {:.0f}%, limit mode {} (ceiling {:.0f}%), locational {}.",
            g_enabled.load(std::memory_order_relaxed) ? "on" : "off",
            g_critDamage.load(std::memory_order_relaxed) * 100.0f,
            g_npcCrits.load(std::memory_order_relaxed) ? "on" : "off",
            g_npcCritDamage.load(std::memory_order_relaxed) * 100.0f,
            g_limitMode.load(std::memory_order_relaxed),
            g_ceiling.load(std::memory_order_relaxed),
            g_locationalCrits.load(std::memory_order_relaxed) ? "on" : "off");
    }

    void Register()
    {
        g_unarmedWeapon = RE::TESForm::LookupByID<RE::TESObjectWEAP>(UNARMED_WEAPON_ID);
        g_warhammerKeyword = RE::TESForm::LookupByID<RE::BGSKeyword>(WEAP_TYPE_WARHAMMER);
        CritPerks::Register();
    }

    DeferredWeaponCrit Apply(RE::Actor* a_target, RE::HitData* a_hitData, bool a_logging)
    {
        // Consume any pending Precision hit token up front so skipped hits cannot leave a stale body part behind.
        const auto part = Locational::PartFor(a_target);

        if (!g_enabled.load(std::memory_order_relaxed) || !a_hitData || a_hitData->totalDamage <= 0.0f) {
            return {};
        }
        if (a_hitData->flags.any(
                RE::HitData::Flag::kIgnoreCritical,
                RE::HitData::Flag::kBash,
                RE::HitData::Flag::kExplosion)) {
            return {};
        }
        // Unarmed attacks populate HitData::weapon with Unarmed (0x000001F4); null weapon only occurs on bashes or weaponless explosions.
        if (!a_hitData->weapon || a_hitData->weapon->IsStaff()) {
            return {};
        }

        auto* aggressor = a_hitData->aggressor.get().get();
        if (!aggressor) {
            return {};
        }
        const bool fromPlayer = aggressor->IsPlayerRef();
        if (!fromPlayer && !g_npcCrits.load(std::memory_order_relaxed)) {
            return {};
        }

        CalibrePreCritContext ctx{};
        ctx.apiVersion = CALIBRE_API_VERSION;
        ctx.hitPart = static_cast<std::uint8_t>(part);
        ctx.isMagic = false;
        ctx.allowSpellCritOverride = false;
        ctx.forceCrit = false;
        ctx.attacker = aggressor;
        ctx.target = a_target;
        ctx.sourceForm = a_hitData->weapon;
        ctx.addFlatChancePct = 0.0f;
        ctx.mulCritDamage = 1.0f;
        ctx.addArmorBypassShare = 0.0f;
        ctx.mulIncomingCritResist = 1.0f;

        if (Api::HasPreModifiers()) {
            Api::DispatchPreCrit(ctx);
        }

        const std::uint8_t type = ResolveType(a_hitData->weapon);
        float chance = g_types[type].chance.load(std::memory_order_relaxed);
        bool guaranteed = ctx.forceCrit;

        if (aggressor->HasPerkEntries(RE::BGSEntryPoint::ENTRY_POINT::kCalculateMyCriticalHitChance)) {
            RE::BGSEntryPoint::HandleEntryPoint(
                RE::BGSEntryPoint::ENTRY_POINT::kCalculateMyCriticalHitChance,
                aggressor,
                a_hitData->weapon,
                a_target,
                std::addressof(chance));

            if (!guaranteed && CritPerks::HasGuaranteedCritEntry(aggressor, a_hitData->weapon, a_target)) {
                guaranteed = true;
            }
        }

        const auto [partChanceMult, partDamageMult] = LocationalMultipliers(part);
        if (guaranteed) {
            chance = 100.0f;
        } else {
            chance = LimitChance((chance + ctx.addFlatChancePct) * partChanceMult);
        }

        const auto* typeLabel = (type == TYPE_WARHAMMER)
                                    ? "warhammer"
                                    : WeaponTypeName(static_cast<RE::WEAPON_TYPE>(type));

        if (!guaranteed && (chance <= 0.0f || RandomUnit() * 100.0f >= chance)) {
            if (a_logging) {
                logger::info(
                    "hit  {} -> {} | {} | {} [{}] | chance {:.1f}% | no crit | total {:.2f}",
                    Who(aggressor),
                    Who(a_target),
                    typeLabel,
                    Locational::PartName(part),
                    Locational::LastNodeName(),
                    chance,
                    a_hitData->totalDamage);
            }
            return {};
        }

        const float landed = a_hitData->totalDamage;
        const float bypass = std::clamp(ctx.addArmorBypassShare, 0.0f, 1.0f);
        const float critBase = landed + bypass * std::max(0.0f, a_hitData->physicalDamage - landed);
        const float global = fromPlayer
                                 ? g_critDamage.load(std::memory_order_relaxed)
                                 : g_npcCritDamage.load(std::memory_order_relaxed);
        const float ep2Mult = CritPerks::EvalMultiplicativeCritDamage(aggressor, a_hitData->weapon, a_target);
        const float resist = CombineResist(
            ResistOf(a_target, aggressor, a_hitData->weapon),
            ctx.mulIncomingCritResist);
        const float bonus = std::max(
            0.0f,
            critBase * global * g_types[type].share.load(std::memory_order_relaxed) *
                ep2Mult * partDamageMult * std::max(0.0f, ctx.mulCritDamage) * resist);

        a_hitData->totalDamage = landed + bonus;

        auto* weapon = a_hitData->weapon;
        const bool onDeathOnly = weapon->criticalData.flags.any(RE::TESObjectWEAP::CriticalData::Flag::kOnDeath);
        if (onDeathOnly) {
            a_hitData->flags.set(RE::HitData::Flag::kCriticalOnDeath);
        } else {
            a_hitData->flags.reset(RE::HitData::Flag::kCriticalOnDeath);
        }
        a_hitData->criticalEffect = weapon->criticalData.effect;

        DeferredWeaponCrit deferred{};
        // Callee 38586 unconditionally displays the HUD toast and sends CriticalHit::Event when kCritical is set on a player hit, so hold kCritical back until 38586 returns when NotifyOnCrit == 0 (alandtse/FloatingDamageNG/src/Capture.cpp:197).
        if (fromPlayer && !g_notify.load(std::memory_order_relaxed)) {
            a_hitData->flags.reset(RE::HitData::Flag::kCritical);
            deferred.active = true;
            deferred.targetWasDead = a_target ? a_target->IsDead() : true;
            deferred.effectOnDeathOnly = onDeathOnly;
            deferred.aggressor = aggressor;
            deferred.criticalSpell = weapon->criticalData.effect;
        } else {
            a_hitData->flags.set(RE::HitData::Flag::kCritical);
        }

        g_critCount.fetch_add(1, std::memory_order_relaxed);

        if (Api::HasPostCallbacks()) {
            CalibrePostCritEvent ev{};
            ev.apiVersion = CALIBRE_API_VERSION;
            ev.hitPart = static_cast<std::uint8_t>(part);
            ev.isMagic = false;
            ev.reserved = 0;
            ev.attacker = aggressor;
            ev.target = a_target;
            ev.sourceForm = a_hitData->weapon;
            ev.landedDamageBeforeCrit = landed;
            ev.addedCritDamage = bonus;
            Api::DispatchPostCrit(ev);
        }

        if (a_logging) {
            logger::info(
                "CRIT {} -> {} | {} | {} [{}] | chance {:.1f}% | ep2 x{:.2f} | {:.2f} + {:.2f} = {:.2f}{}",
                Who(aggressor),
                Who(a_target),
                typeLabel,
                Locational::PartName(part),
                Locational::LastNodeName(),
                chance,
                ep2Mult,
                landed,
                bonus,
                a_hitData->totalDamage,
                resist != 1.0f ? std::format(" | resist x{:.2f}", resist) : std::string{});
        }
        return deferred;
    }

    void CompleteDeferredWeaponCrit(RE::Actor* a_target, RE::HitData* a_hitData, const DeferredWeaponCrit& a_deferred)
    {
        if (!a_deferred.active || !a_hitData) {
            return;
        }
        a_hitData->flags.set(RE::HitData::Flag::kCritical);

        if (a_deferred.criticalSpell && a_target && !a_deferred.targetWasDead) {
            if (!a_deferred.effectOnDeathOnly || a_target->IsDead()) {
                Util::CastOn(a_deferred.criticalSpell, a_deferred.aggressor, a_target);
            }
        }
    }

    void ApplyMagic(RE::Actor* a_caster, RE::MagicItem* a_spell, RE::Actor* a_target, float& a_damage)
    {
        const bool globalMagic = g_magicCrits.load(std::memory_order_relaxed);
        const bool hasPre = Api::HasPreModifiers();
        if ((!globalMagic && !hasPre) || !g_enabled.load(std::memory_order_relaxed) || !a_caster || !a_spell || a_damage <= 0.0f) {
            return;
        }

        const bool fromPlayer = a_caster->IsPlayerRef();
        if (!fromPlayer && !g_npcCrits.load(std::memory_order_relaxed)) {
            return;
        }

        // Concentration streams evaluate per tick and must never roll criticals repeatedly each second.
        if (a_spell->GetCastingType() != RE::MagicSystem::CastingType::kFireAndForget) {
            return;
        }

        // Exclude abilities, diseases, potions, poisons, and weapon enchantments so enchanted weapons cannot critical twice on one swing.
        const auto spellType = a_spell->GetSpellType();
        if (spellType != RE::MagicSystem::SpellType::kSpell &&
            spellType != RE::MagicSystem::SpellType::kPower &&
            spellType != RE::MagicSystem::SpellType::kLesserPower) {
            return;
        }

        CalibrePreCritContext ctx{};
        ctx.apiVersion = CALIBRE_API_VERSION;
        ctx.hitPart = kCalibreHitPart_Unknown;
        ctx.isMagic = true;
        ctx.allowSpellCritOverride = false;
        ctx.forceCrit = false;
        ctx.attacker = a_caster;
        ctx.target = a_target;
        ctx.sourceForm = a_spell;
        ctx.addFlatChancePct = 0.0f;
        ctx.mulCritDamage = 1.0f;
        ctx.addArmorBypassShare = 0.0f;
        ctx.mulIncomingCritResist = 1.0f;

        if (hasPre) {
            Api::DispatchPreCrit(ctx);
        }
        if (!globalMagic && !ctx.allowSpellCritOverride) {
            return;
        }

        const float baseChance = g_magicChance.load(std::memory_order_relaxed);
        const float chance = ctx.forceCrit ? 100.0f : LimitChance(baseChance + ctx.addFlatChancePct);
        if (!ctx.forceCrit && (chance <= 0.0f || RandomUnit() * 100.0f >= chance)) {
            return;
        }

        const float landed = a_damage;
        const float global = fromPlayer
                                 ? g_critDamage.load(std::memory_order_relaxed)
                                 : g_npcCritDamage.load(std::memory_order_relaxed);
        const float resist = CombineResist(
            ResistOf(a_target, a_caster, a_spell),
            ctx.mulIncomingCritResist);
        const float bonus = std::max(
            0.0f,
            landed * global * g_magicShare.load(std::memory_order_relaxed) *
                std::max(0.0f, ctx.mulCritDamage) * resist);

        a_damage = landed + bonus;
        g_critCount.fetch_add(1, std::memory_order_relaxed);

        AnnounceMagicCrit(a_caster, a_target);

        if (Api::HasPostCallbacks()) {
            CalibrePostCritEvent ev{};
            ev.apiVersion = CALIBRE_API_VERSION;
            ev.hitPart = kCalibreHitPart_Unknown;
            ev.isMagic = true;
            ev.reserved = 0;
            ev.attacker = a_caster;
            ev.target = a_target;
            ev.sourceForm = a_spell;
            ev.landedDamageBeforeCrit = landed;
            ev.addedCritDamage = bonus;
            Api::DispatchPostCrit(ev);
        }

        if (g_hitLogRemaining.load(std::memory_order_relaxed) > 0) {
            logger::info(
                "CRIT {} -> {} | magic {} | chance {:.1f}% | {:.2f} + {:.2f} = {:.2f}{}",
                Who(a_caster),
                Who(a_target),
                a_spell->GetName(),
                chance,
                landed,
                bonus,
                a_damage,
                resist != 1.0f ? std::format(" | resist x{:.2f}", resist) : std::string{});
        }
    }

    void QueryActorStats(RE::Actor* a_actor, CalibreActorCritStats& a_outStats) noexcept
    {
        const bool enabled = g_enabled.load(std::memory_order_relaxed);
        const bool spellEnabled = g_magicCrits.load(std::memory_order_relaxed);
        a_outStats.critSystemEnabled = enabled;
        a_outStats.spellCritsEnabled = spellEnabled;

        if (!a_actor) {
            a_outStats.incomingCritResistMult = 1.0f;
            return;
        }

        const bool fromPlayer = a_actor->IsPlayerRef();
        const bool actorCanCrit = enabled && (fromPlayer || g_npcCrits.load(std::memory_order_relaxed));
        const float global = fromPlayer
                                 ? g_critDamage.load(std::memory_order_relaxed)
                                 : g_npcCritDamage.load(std::memory_order_relaxed);

        a_outStats.incomingCritResistMult = ResistOf(a_actor, nullptr, nullptr);
        a_outStats.effectiveSpellCritChancePct = (actorCanCrit && spellEnabled)
                                                     ? LimitChance(g_magicChance.load(std::memory_order_relaxed))
                                                     : 0.0f;
        a_outStats.effectiveSpellCritDamageShare = actorCanCrit
                                                       ? global * g_magicShare.load(std::memory_order_relaxed)
                                                       : 0.0f;

        if (!actorCanCrit) {
            return;
        }

        RE::TESObjectWEAP* equipped = EquippedWeaponOf(a_actor);
        if (equipped && equipped->IsStaff()) {
            return;
        }

        RE::TESObjectWEAP* perkWeapon = equipped ? equipped : g_unarmedWeapon;
        const std::uint8_t type = ResolveType(equipped);
        float chance = g_types[type].chance.load(std::memory_order_relaxed);

        if (perkWeapon) {
            RE::BGSEntryPoint::HandleEntryPoint(
                RE::BGSEntryPoint::ENTRY_POINT::kCalculateMyCriticalHitChance,
                a_actor,
                perkWeapon,
                nullptr,
                std::addressof(chance));
        }

        if (perkWeapon && CritPerks::HasGuaranteedCritEntry(a_actor, perkWeapon, nullptr)) {
            a_outStats.effectiveCritChancePct = 100.0f;
        } else {
            a_outStats.effectiveCritChancePct = LimitChance(chance);
        }

        const float ep2Mult = CritPerks::EvalMultiplicativeCritDamage(a_actor, perkWeapon, nullptr);
        a_outStats.effectiveCritDamageShare =
            global * g_types[type].share.load(std::memory_order_relaxed) * ep2Mult;
    }

    bool TakeHitLogSlot() noexcept
    {
        auto left = g_hitLogRemaining.load(std::memory_order_relaxed);
        if (left <= 0) {
            return false;
        }
        while (left > 0) {
            if (g_hitLogRemaining.compare_exchange_weak(
                    left, left - 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                if (left == 1) {
                    Locational::SetNodeLogging(false);
                }
                return true;
            }
        }
        return false;
    }

    Trace LogArrival(RE::Actor* a_target, const RE::HitData* a_hitData)
    {
        static std::atomic<std::uint32_t> next{ 0 };
        const Trace trace{ next.fetch_add(1, std::memory_order_relaxed) + 1u, HealthOf(a_target) };

        const auto* effect = a_hitData->criticalEffect;
        const auto* weapon = a_hitData->weapon;

        logger::info(
            "in   #{} {} -> {} | {} | flags {:08X} | engine crit {} | ignore crit {} | total {:.2f} | "
            "physical {:.2f} | sneak {:.2f} | bonus mult {:.2f} | unk74 {:.3f} | pushBack {:.3f} | "
            "reflected {:.3f} | crit effect {} | health {:.2f}",
            trace.id,
            Who(a_hitData->aggressor.get().get()),
            Who(a_target),
            weapon ? weapon->GetName() : "none",
            a_hitData->flags.underlying(),
            a_hitData->flags.any(RE::HitData::Flag::kCritical) ? "yes" : "no",
            a_hitData->flags.any(RE::HitData::Flag::kIgnoreCritical) ? "yes" : "no",
            a_hitData->totalDamage,
            a_hitData->physicalDamage,
            a_hitData->sneakAttackBonus,
            a_hitData->bonusHealthDamageMult,
            a_hitData->unk74,
            a_hitData->pushBack,
            a_hitData->reflectedDamage,
            effect ? effect->GetName() : "none",
            trace.health);
        return trace;
    }

    void LogApplied(RE::Actor* a_target, const RE::HitData* a_hitData, const Trace& a_trace)
    {
        const float health = HealthOf(a_target);

        logger::info(
            "out  #{} {} | flags {:08X} | total {:.2f} | health {:.2f} -> {:.2f} | took {:.2f}",
            a_trace.id,
            Who(a_target),
            a_hitData->flags.underlying(),
            a_hitData->totalDamage,
            a_trace.health,
            health,
            a_trace.health - health);
    }

    void StartHitLog(std::int32_t a_hits)
    {
        const std::int32_t clamped = std::max<std::int32_t>(0, a_hits);
        Locational::SetNodeLogging(clamped > 0);
        g_hitLogRemaining.store(clamped, std::memory_order_release);
        logger::info("Crit: hit logging armed for the next {} hits.", clamped);
    }

    std::int32_t HitLogRemaining() noexcept
    {
        return g_hitLogRemaining.load(std::memory_order_relaxed);
    }

    std::int32_t CritCount() noexcept
    {
        return g_critCount.load(std::memory_order_relaxed);
    }

    void ResetSessionStats() noexcept
    {
        g_critCount.store(0, std::memory_order_relaxed);
    }
}
