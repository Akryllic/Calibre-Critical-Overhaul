#include "PCH.h"
#include "Hooks.h"

#include "Crit.h"
#include "logger.h"

namespace
{
    // Intercepts the unconditional kModEnemyCriticalHitChance call right before the vanilla RNG crit roll in the shared hit-perk helper (Styyx1/critical-hit-tweaks/src/melee-hits.h:11).
    // HitData::Populate, InitializeArrowData, and explosion hits all route here; zeroing a_critChance skips vanilla's flat CRDT addition while keeping sneak attacks and killmoves intact.
    struct EngineCritChanceHook
    {
        static void thunk(
            RE::BGSEntryPoint::ENTRY_POINT a_entry,
            RE::Actor* a_target,
            RE::TESObjectWEAP* a_weapon,
            RE::Actor* a_aggressor,
            float& a_critChance)
        {
            func(a_entry, a_target, a_weapon, a_aggressor, a_critChance);
            if (Crit::IsEnabled()) {
                a_critChance = 0.0f;
            }
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };

    // Intercepts the damage-application call inside Actor::HitActor after armour reduction has settled totalDamage (Styyx1/ArcheryRebalanceNG/src/installHook.cpp:83).
    struct CombatHitHook
    {
        static void thunk(RE::Actor* a_target, RE::HitData* a_hitData)
        {
            const bool logging = a_hitData && Crit::TakeHitLogSlot();
            const auto trace = logging ? Crit::LogArrival(a_target, a_hitData) : Crit::Trace{};

            const auto deferred = Crit::Apply(a_target, a_hitData, logging);
            func(a_target, a_hitData);
            if (deferred.active) {
                Crit::CompleteDeferredWeaponCrit(a_target, a_hitData, deferred);
            }

            // HitData remains valid across the callee on the caller's stack frame (InTheBottle/Empyrean/src/hooks/hooks.cpp:66).
            if (logging) {
                Crit::LogApplied(a_target, a_hitData, trace);
            }
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };

    // Intercepts kModSpellMagnitude inside ActiveEffect::AdjustForPerks (CommonLibSSE-NG/include/RE/A/ActiveEffect.h:64, Styyx1/critical-hit-tweaks/src/magic-hits.h:12).
    struct SpellMagnitudeHook
    {
        static void thunk(
            RE::BGSEntryPoint::ENTRY_POINT a_entry,
            RE::Actor* a_caster,
            RE::MagicItem* a_spell,
            RE::Actor* a_target,
            float& a_damage)
        {
            func(a_entry, a_caster, a_spell, a_target, a_damage);
            Crit::ApplyMagic(a_caster, a_spell, a_target, a_damage);
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };

    // Verifies the target address lies inside .text and starts on a 5-byte relative CALL opcode (0xE8) before patching.
    [[nodiscard]] bool IsCallSite(std::uintptr_t a_site)
    {
        const auto text = REL::Module::get().segment(REL::Segment::textx);
        if (!a_site || a_site < text.address() || a_site + 5 > text.address() + text.size()) {
            return false;
        }
        return *reinterpret_cast<const std::uint8_t*>(a_site) == 0xE8;
    }
}

namespace Hooks
{
    void Install()
    {
        const auto base = REL::Module::get().base();

        const REL::Relocation<std::uintptr_t> hitPerkHelper{ RELOCATION_ID(42844, 44016) };
        const auto engineCritSite = hitPerkHelper.address() + REL::Relocate(0x2EF, 0x2CB);

        const REL::Relocation<std::uintptr_t> hitActor{ RELOCATION_ID(37673, 38627) };
        const auto combatHitSite = hitActor.address() + REL::Relocate(0x3C0, 0x4A8);

        // Both weapon-path sites must validate together so vanilla crits are never suppressed without Calibre's replacement hook active.
        if (!IsCallSite(engineCritSite) || !IsCallSite(combatHitSite)) {
            logger::error(
                "Hooks: call-site verification failed (engineCrit=SkyrimSE.exe+{:X}, combatHit=SkyrimSE.exe+{:X}); weapon criticals stay vanilla.",
                engineCritSite - base,
                combatHitSite - base);
        } else {
            auto& trampoline = SKSE::GetTrampoline();

            // patchsite 44016+0x2CB/5, 1.7.104:44016+0x2CB/5, 1.5.97:42844+0x2EF/5
            EngineCritChanceHook::func = trampoline.write_call<5>(engineCritSite, EngineCritChanceHook::thunk);

            // patchsite 38627+0x4A8/5, 1.7.104:38627+0x4A8/5, 1.5.97:37673+0x3C0/5
            CombatHitHook::func = trampoline.write_call<5>(combatHitSite, CombatHitHook::thunk);

            logger::info(
                "Hooks: engine crit suppression hooked at SkyrimSE.exe+{:X}, combat hit hooked at SkyrimSE.exe+{:X}.",
                engineCritSite - base,
                combatHitSite - base);
        }

        const REL::Relocation<std::uintptr_t> spellMagnitude{ RELOCATION_ID(33278, 34053) };
        const auto magicSite = spellMagnitude.address() + 0x60;

        if (!IsCallSite(magicSite)) {
            logger::warn("Hooks: SkyrimSE.exe+{:X} is not a call instruction, magic criticals stay off.", magicSite - base);
            return;
        }

        // patchsite 34053+0x60/5, 1.7.104:34053+0x60/5, 1.5.97:33278+0x60/5
        SpellMagnitudeHook::func = SKSE::GetTrampoline().write_call<5>(magicSite, SpellMagnitudeHook::thunk);
        logger::info("Hooks: spell magnitude hooked at SkyrimSE.exe+{:X}.", magicSite - base);
    }
}
