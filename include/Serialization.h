#pragma once

#include <cstdint>

// SKSE co-save lifecycle registration (ItzIvy05/TearsofKyne/src/Serialization.cpp:15).
namespace Serialization
{
    inline constexpr std::uint32_t UNIQUE_ID = 'CLBR';
    inline constexpr std::uint32_t RECORD_ID = 'DATA';
    inline constexpr std::uint32_t RECORD_VERSION = 1;

    void Register();

    void OnSave(SKSE::SerializationInterface* a_intfc);
    void OnLoad(SKSE::SerializationInterface* a_intfc);
    void OnRevert(SKSE::SerializationInterface* a_intfc);

    [[nodiscard]] bool HasLoadedSaveData() noexcept;
}
