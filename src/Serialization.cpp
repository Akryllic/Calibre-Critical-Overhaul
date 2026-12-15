#include "PCH.h"
#include "Serialization.h"

#include <atomic>

#include "Crit.h"
#include "Diagnostics.h"
#include "Locational.h"
#include "Menu.h"
#include "logger.h"

namespace
{
    std::atomic_bool g_loadedSaveData{ false };
}

namespace Serialization
{
    void OnSave(SKSE::SerializationInterface*)
    {
        // Calibre stores modlist-wide tuning in CalibreCriticalOverhaul.ini and currently writes no per-save records.
    }

    void OnLoad(SKSE::SerializationInterface* a_intfc)
    {
        g_loadedSaveData.store(false, std::memory_order_relaxed);

        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;

        while (a_intfc->GetNextRecordInfo(type, version, length)) {
            if (type == RECORD_ID) {
                g_loadedSaveData.store(true, std::memory_order_relaxed);
            }
        }
    }

    // SKSE invokes Revert before every save load and on new game so stale session state cannot bleed across characters.
    void OnRevert(SKSE::SerializationInterface*)
    {
        g_loadedSaveData.store(false, std::memory_order_relaxed);
        Locational::Reset();
        Crit::ResetSessionStats();
        Menu::ResetSessionState();
        Diagnostics::ResetSessionState();
    }

    bool HasLoadedSaveData() noexcept
    {
        return g_loadedSaveData.load(std::memory_order_relaxed);
    }

    void Register()
    {
        auto* serialization = SKSE::GetSerializationInterface();
        if (!serialization) {
            logger::error("Serialization: no interface available.");
            return;
        }

        serialization->SetUniqueID(UNIQUE_ID);
        serialization->SetSaveCallback(OnSave);
        serialization->SetLoadCallback(OnLoad);
        serialization->SetRevertCallback(OnRevert);
        logger::info("Serialization: callbacks registered.");
    }
}
