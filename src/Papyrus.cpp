#include "PCH.h"
#include "Papyrus.h"

#include "Crit.h"
#include "Menu.h"
#include "Settings.h"
#include "logger.h"

namespace
{
    constexpr std::string_view SCRIPT_NAME = "CalibreCriticalOverhaulNative";

    float GetSetting(RE::StaticFunctionTag*, RE::BSFixedString a_key, float a_fallback)
    {
        return Settings::GetSetting(a_key.c_str(), a_fallback);
    }

    void SetSetting(RE::StaticFunctionTag*, RE::BSFixedString a_key, float a_value)
    {
        Settings::SaveSetting(a_key.c_str(), a_value);
        Crit::LoadTuning();
        Menu::MarkSettingsDirty();
    }

    bool Bind(RE::BSScript::IVirtualMachine* a_vm)
    {
        a_vm->RegisterFunction("GetSetting", SCRIPT_NAME, GetSetting);
        a_vm->RegisterFunction("SetSetting", SCRIPT_NAME, SetSetting);
        return true;
    }
}

namespace Papyrus
{
    void Register()
    {
        if (SKSE::GetPapyrusInterface()->Register(Bind)) {
            logger::info("Papyrus: functions bound to {}.", SCRIPT_NAME);
        } else {
            logger::error("Papyrus: binding failed.");
        }
    }
}
