#pragma once

#include "logger.h"

// Resolves forms by editor ID first and falls back to plugin-relative FormID when editor IDs are stripped.
namespace Forms
{
    inline std::size_t g_resolved{ 0 };
    inline std::size_t g_missing{ 0 };

    template <class T>
    [[nodiscard]] T* Resolve(std::string_view a_editorID, RE::FormID a_localID, std::string_view a_plugin)
    {
        T* out = RE::TESForm::LookupByEditorID<T>(a_editorID);

        if (!out) {
            if (auto* data = RE::TESDataHandler::GetSingleton()) {
                out = data->LookupForm<T>(a_localID, a_plugin);
            }
        }

        if (out) {
            ++g_resolved;
        } else {
            ++g_missing;
            logger::warn("Form {} ({:06X} in {}) not found.", a_editorID, a_localID, a_plugin);
        }
        return out;
    }

    inline void ReportResolution(std::string_view a_who)
    {
        logger::info("{}: {} forms resolved, {} missing.", a_who, g_resolved, g_missing);
    }
}
