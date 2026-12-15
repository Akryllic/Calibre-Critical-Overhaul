#include "PCH.h"

#include "Crit.h"
#include "Diagnostics.h"
#include "Events.h"
#include "Hooks.h"
#include "Locational.h"
#include "Menu.h"
#include "Papyrus.h"
#include "Serialization.h"
#include "Settings.h"
#include "logger.h"

namespace
{
    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message) {
            return;
        }

        switch (a_message->type) {
        case SKSE::MessagingInterface::kPostLoad:
            break;

        // Forms exist once kDataLoaded arrives; load INI tuning before resolving optional APIs and call-site hooks.
        case SKSE::MessagingInterface::kDataLoaded:
            Settings::Load();
            Crit::LoadTuning();
            Crit::Register();
            Locational::Register();
            Hooks::Install();
            Menu::Register();
            Diagnostics::Register();
            break;

        case SKSE::MessagingInterface::kPreLoadGame:
            Locational::Reset();
            break;

        // Saves and new games rebuild actor animation graphs, so sinks and transient hit state reset on both messages.
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            Events::OnGameLoaded();
            break;

        default:
            break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    SetupLog();
    logger::info("Plugin loaded");

    // Reserve trampoline space once for all three 5-byte write_call hooks and keep SetupLog's sink intact (ItzIvy05/GoToBed/src/plugin.cpp:15).
    SKSE::Init(a_skse, { .log = false, .trampoline = true, .trampolineSize = 1 << 7 });

    Serialization::Register();
    Papyrus::Register();

    const auto messaging = SKSE::GetMessagingInterface();
    if (!messaging || !messaging->RegisterListener(OnMessage)) {
        logger::critical("Failed to register SKSE messaging listener.");
        return false;
    }

    return true;
}
