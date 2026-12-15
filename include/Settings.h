#pragma once

#include <mutex>
#include <string_view>

// INI-backed settings shared across characters; all reads and writes serialize on one recursive mutex for FLICK and Papyrus thread safety.
namespace Settings
{
    void Load();

    [[nodiscard]] float GetSetting(std::string_view a_key, float a_fallback);

    // Updates the in-memory table and rewrites the INI key in place while preserving comments and key order.
    void SaveSetting(std::string_view a_key, float a_value);

    [[nodiscard]] std::unique_lock<std::recursive_mutex> Lock();
}
