#pragma once

#include "logger.h"

namespace Util
{
    [[nodiscard]] inline RE::Actor* Player()
    {
        return RE::PlayerCharacter::GetSingleton();
    }

    [[nodiscard]] inline bool HasPerk(RE::Actor* a_actor, RE::BGSPerk* a_perk)
    {
        return a_actor && a_perk && a_actor->HasPerk(a_perk);
    }

    [[nodiscard]] inline std::string Who(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return "none";
        }
        if (const auto* base = a_actor->GetActorBase(); base && base->GetName()) {
            if (const std::string name = base->GetName(); !name.empty()) {
                return name;
            }
        }
        return std::format("{:08X}", a_actor->GetFormID());
    }

    // Applies a spell immediately without crime, projectile travel, or combat-hit events.
    inline void CastOn(RE::SpellItem* a_spell, RE::Actor* a_caster, RE::TESObjectREFR* a_target)
    {
        if (!a_spell || !a_caster) {
            return;
        }

        if (auto* caster = a_caster->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
            caster->CastSpellImmediate(
                a_spell,
                false,
                a_target ? a_target : a_caster,
                1.0f,
                false,
                0.0f,
                a_caster);
        }
    }

    inline bool SetActorValueChecked(RE::Actor* a_actor, RE::ActorValue a_av, float a_value, const char* a_why)
    {
        if (!a_actor || a_av == RE::ActorValue::kNone) {
            return false;
        }

        auto* owner = a_actor->AsActorValueOwner();
        owner->SetActorValue(a_av, a_value);

        const float readback = owner->GetActorValue(a_av);
        if (std::abs(readback - a_value) > 0.001f) {
            logger::error("{}: write failed on {}, asked {} got {}", a_why, Who(a_actor), a_value, readback);
            return false;
        }
        return true;
    }

    [[nodiscard]] inline bool ActorMatchesList(RE::Actor* a_actor, RE::BGSListForm* a_list)
    {
        if (!a_actor || !a_list) {
            return false;
        }

        if (auto* race = a_actor->GetRace(); race && a_list->HasForm(race)) {
            return true;
        }
        if (auto* base = a_actor->GetActorBase(); base && a_list->HasForm(base)) {
            return true;
        }
        if (a_list->HasForm(a_actor)) {
            return true;
        }

        bool matched = false;
        a_list->ForEachForm([&](RE::TESForm* a_form) {
            if (auto* keyword = a_form->As<RE::BGSKeyword>(); keyword && a_actor->HasKeyword(keyword)) {
                matched = true;
            } else if (auto* faction = a_form->As<RE::TESFaction>();
                       faction && a_actor->IsInFaction(faction)) {
                matched = true;
            }
            return !matched ? RE::BSContainer::ForEachResult::kContinue
                            : RE::BSContainer::ForEachResult::kStop;
        });
        return matched;
    }
}
