#pragma once

#include <cstdint>

struct CalibreActorCritStats;

// Computes critical hits as a share of post-armour landed damage rather than flat weapon record values.
namespace Crit
{
    void Register();
    void LoadTuning();

    [[nodiscard]] bool IsEnabled() noexcept;
    [[nodiscard]] bool IsLocationalActive() noexcept;

    struct DeferredWeaponCrit
    {
        bool active{ false };
        bool targetWasDead{ false };
        bool effectOnDeathOnly{ false };
        RE::Actor* aggressor{ nullptr };
        RE::SpellItem* criticalSpell{ nullptr };
    };

    // Rolls and applies a weapon or unarmed critical in place; returns deferred state when NotifyOnCrit == 0 suppresses callee 38586's HUD toast and event.
    [[nodiscard]] DeferredWeaponCrit Apply(RE::Actor* a_target, RE::HitData* a_hitData, bool a_logging);

    // Restores kCritical onto HitData after callee 38586 returns when NotifyOnCrit == 0 held the flag back, and casts any weapon criticalEffect.
    void CompleteDeferredWeaponCrit(RE::Actor* a_target, RE::HitData* a_hitData, const DeferredWeaponCrit& a_deferred);

    void ApplyMagic(RE::Actor* a_caster, RE::MagicItem* a_spell, RE::Actor* a_target, float& a_damage);

    // Populates a read-only UI snapshot on the main game thread for Calibre_QueryActorCritStats and FLICK cards.
    void QueryActorStats(RE::Actor* a_actor, CalibreActorCritStats& a_outStats) noexcept;

    [[nodiscard]] bool TakeHitLogSlot() noexcept;

    struct Trace
    {
        std::uint32_t id{ 0 };
        float health{ 0.0f };
    };

    [[nodiscard]] Trace LogArrival(RE::Actor* a_target, const RE::HitData* a_hitData);
    void LogApplied(RE::Actor* a_target, const RE::HitData* a_hitData, const Trace& a_trace);

    void StartHitLog(std::int32_t a_hits);
    [[nodiscard]] std::int32_t HitLogRemaining() noexcept;
    [[nodiscard]] std::int32_t CritCount() noexcept;
    void ResetSessionStats() noexcept;

    [[nodiscard]] const char* WeaponTypeName(RE::WEAPON_TYPE a_type) noexcept;
}
