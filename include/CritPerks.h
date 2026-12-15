#pragma once

// Evaluates weapon critical perk entry points (EP 1 guaranteed crits, EP 2 multiplicative crit damage, and PEPE incoming crit resistance).
namespace CritPerks
{
    void Register();

    [[nodiscard]] bool HasGuaranteedCritEntry(
        RE::Actor* a_aggressor,
        RE::TESObjectWEAP* a_weapon,
        RE::Actor* a_target);

    [[nodiscard]] float EvalMultiplicativeCritDamage(
        RE::Actor* a_aggressor,
        RE::TESObjectWEAP* a_weapon,
        RE::Actor* a_target);

    [[nodiscard]] float EvalIncomingCritResist(
        RE::Actor* a_victim,
        RE::Actor* a_aggressor,
        RE::TESForm* a_source,
        bool a_resistEnabled,
        float a_resistFloor);
}
