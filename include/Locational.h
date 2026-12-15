#pragma once

#include <cstdint>
#include <string>

// Resolves hit body parts through Precision's pre-hit rigid-body callback with zero hot-path allocations or locks.
namespace Locational
{
    enum class Part : std::uint8_t
    {
        Unknown = 0,
        Head = 1,
        Torso = 2,
        Limb = 3
    };

    // Connects to Precision V1 on kDataLoaded; without Precision every hit resolves to Unknown.
    void Register();

    // Atomically consumes the body part struck on a_target so subsequent arrows or non-Precision hits never inherit a stale melee node.
    [[nodiscard]] Part PartFor(const RE::Actor* a_target) noexcept;

    // Clears any unconsumed hit token on save load or new game.
    void Reset() noexcept;

    [[nodiscard]] const char* PartName(Part a_part) noexcept;

    void SetNodeLogging(bool a_on) noexcept;
    [[nodiscard]] std::string LastNodeName();
    [[nodiscard]] bool Available() noexcept;
}
