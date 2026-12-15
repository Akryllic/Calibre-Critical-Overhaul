#include "PCH.h"
#include "Menu.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <iterator>
#include <mutex>
#include <string>

#include <FUCK_API.h>

#include "CalibreAPI.h"
#include "Crit.h"
#include "Locational.h"
#include "Settings.h"
#include "Util.h"
#include "logger.h"

namespace
{
    constexpr ImVec4 GOOD{ 0.212f, 0.561f, 0.447f, 1.0f };
    constexpr ImVec4 BAD{ 0.831f, 0.216f, 0.451f, 1.0f };

    bool g_enabled{ true };
    bool g_npcCrits{ true };
    bool g_notify{ true };
    bool g_resist{ true };
    float g_resistFloor{ 10.0f };
    int g_limitMode{ 2 };
    float g_ceiling{ 50.0f };
    float g_critDamage{ 50.0f };
    float g_npcCritDamage{ 50.0f };
    bool g_locationalCrits{ true };
    float g_headChance{ 1.5f };
    float g_headDamage{ 1.5f };
    float g_torsoChance{ 1.0f };
    float g_torsoDamage{ 1.0f };
    float g_limbChance{ 1.0f };
    float g_limbDamage{ 0.7f };
    bool g_magicCrits{ false };
    float g_magicChance{ 5.0f };
    float g_magicShare{ 1.0f };

    std::atomic_bool g_settingsDirty{ false };
    std::mutex g_liveStatsLock;
    bool g_hasLiveStats{ false };
    CalibreActorCritStats g_liveStats{};

    // Ten weapon rows matching shipped INI defaults so ResetToDefaults restores original tuning without rereading disk.
    struct TypeRow
    {
        const char* label;
        const char* key;
        float defaultChance;
        float defaultShare;
        float chance{};
        float share{};
        std::string chanceLabel{};
        std::string shareLabel{};
        std::string chanceKey{};
        std::string shareKey{};
    };
    std::array<TypeRow, 10> g_rows{ {
        { "Dagger", "Dagger", 10.0f, 0.8f },
        { "Sword", "Sword", 7.0f, 1.0f },
        { "Unarmed", "Unarmed", 7.0f, 1.0f },
        { "War Axe", "WarAxe", 6.0f, 1.1f },
        { "Mace", "Mace", 5.0f, 1.3f },
        { "Greatsword", "Greatsword", 5.0f, 1.3f },
        { "Battleaxe", "Battleaxe", 5.0f, 1.3f },
        { "Warhammer", "Warhammer", 4.0f, 1.6f },
        { "Bow", "Bow", 5.0f, 1.2f },
        { "Crossbow", "Crossbow", 8.0f, 1.1f },
    } };

    // FLICK renders off the game thread, so live perk queries dispatch onto the main thread via SKSE TaskInterface.
    void RequestLiveStats()
    {
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([]() {
                CalibreActorCritStats next{};
                next.apiVersion = CALIBRE_API_VERSION;
                auto* player = Util::Player();
                if (player) {
                    Crit::QueryActorStats(player, next);
                }
                std::scoped_lock lock(g_liveStatsLock);
                g_hasLiveStats = (player != nullptr);
                g_liveStats = next;
            });
        }
    }

    void SaveFlag(std::string_view a_iniKey, bool a_value)
    {
        logger::info("Menu: {} = {}", a_iniKey, a_value);
        Settings::SaveSetting(a_iniKey, a_value ? 1.0f : 0.0f);
        Crit::LoadTuning();
    }

    // Persisting on IsItemDeactivatedAfterEdit rather than on change, as Lumina/Lumina-StartUp/src/Menu.cpp:62-65 does.
    // I'm not naming names, but if you save on change you are a bad person and you should feel bad
    // FLICK's slider takes no clamp flag, so a typed in value gets clamped here
    void Slider(
        const char* a_label,
        float* a_value,
        std::string_view a_iniKey,
        float a_min,
        float a_max,
        const char* a_format,
        const char* a_help = nullptr)
    {
        float value = std::clamp(*a_value, a_min, a_max);
        if (FUCK::SliderFloat(a_label, &value, a_min, a_max, a_format)) {
            *a_value = std::clamp(value, a_min, a_max);
        }
        if (FUCK::IsItemDeactivatedAfterEdit()) {
            logger::info("Menu: {} = {}", a_iniKey, *a_value);
            Settings::SaveSetting(a_iniKey, *a_value);
            Crit::LoadTuning();
        }
        if (a_help) {
            FUCK::SetTooltip(a_help);
        }
    }

    // Help goes in a hover tooltip, because SameLine after a FLICK checkbox lands outside the window.
    void Toggle(
        const char* a_label,
        bool* a_value,
        std::string_view a_iniKey,
        const char* a_help)
    {
        if (FUCK::Checkbox(a_label, a_value)) {
            SaveFlag(a_iniKey, *a_value);
        }
        if (a_help) {
            FUCK::SetTooltip(a_help);
        }
    }

    void ResetToDefaults()
    {
        auto guard = Settings::Lock();

        g_enabled = true;
        g_npcCrits = true;
        g_notify = true;
        g_resist = true;
        g_critDamage = 50.0f;
        g_npcCritDamage = 50.0f;
        g_locationalCrits = true;
        g_headChance = 1.5f;
        g_headDamage = 1.5f;
        g_torsoChance = 1.0f;
        g_torsoDamage = 1.0f;
        g_limbChance = 1.0f;
        g_limbDamage = 0.7f;
        g_magicCrits = false;
        g_magicChance = 5.0f;
        g_magicShare = 1.0f;
        g_resistFloor = 10.0f;
        g_limitMode = 2;
        g_ceiling = 50.0f;

        Settings::SaveSetting("Enabled", 1.0f);
        Settings::SaveSetting("NpcCrits", 1.0f);
        Settings::SaveSetting("NotifyOnCrit", 1.0f);
        Settings::SaveSetting("CritResist", 1.0f);
        Settings::SaveSetting("CritDamage", 50.0f);
        Settings::SaveSetting("NpcCritDamage", 50.0f);
        Settings::SaveSetting("LocationalCrits", 1.0f);
        Settings::SaveSetting("HeadChance", 1.5f);
        Settings::SaveSetting("HeadDamage", 1.5f);
        Settings::SaveSetting("TorsoChance", 1.0f);
        Settings::SaveSetting("TorsoDamage", 1.0f);
        Settings::SaveSetting("LimbChance", 1.0f);
        Settings::SaveSetting("LimbDamage", 0.7f);
        Settings::SaveSetting("MagicCrits", 0.0f);
        Settings::SaveSetting("MagicCritChance", 5.0f);
        Settings::SaveSetting("MagicCritShare", 1.0f);
        Settings::SaveSetting("CritResistFloor", 10.0f);
        Settings::SaveSetting("ChanceLimit", 2.0f);
        Settings::SaveSetting("ChanceCeiling", 50.0f);
        for (auto& row : g_rows) {
            row.chance = row.defaultChance;
            row.share = row.defaultShare;
            Settings::SaveSetting(row.chanceKey, row.chance);
            Settings::SaveSetting(row.shareKey, row.share);
        }
        Crit::LoadTuning();
        logger::info("Menu: every setting reset to its default");
    }

    void LoadFromSettings()
    {
        auto guard = Settings::Lock();

        g_enabled = Settings::GetSetting("Enabled", 1.0f) != 0.0f;
        g_npcCrits = Settings::GetSetting("NpcCrits", 1.0f) != 0.0f;
        g_critDamage = Settings::GetSetting("CritDamage", 50.0f);
        g_npcCritDamage = Settings::GetSetting("NpcCritDamage", 50.0f);
        g_locationalCrits = Settings::GetSetting("LocationalCrits", 1.0f) != 0.0f;
        g_headChance = Settings::GetSetting("HeadChance", 1.5f);
        g_headDamage = Settings::GetSetting("HeadDamage", 1.5f);
        g_torsoChance = Settings::GetSetting("TorsoChance", 1.0f);
        g_torsoDamage = Settings::GetSetting("TorsoDamage", 1.0f);
        g_limbChance = Settings::GetSetting("LimbChance", 1.0f);
        g_limbDamage = Settings::GetSetting("LimbDamage", 0.7f);
        g_magicCrits = Settings::GetSetting("MagicCrits", 0.0f) != 0.0f;
        g_magicChance = Settings::GetSetting("MagicCritChance", 5.0f);
        g_magicShare = Settings::GetSetting("MagicCritShare", 1.0f);
        g_notify = Settings::GetSetting("NotifyOnCrit", 1.0f) != 0.0f;
        g_resist = Settings::GetSetting("CritResist", 1.0f) != 0.0f;
        g_resistFloor = Settings::GetSetting("CritResistFloor", 10.0f);
        // The combo has three entries, so a hand edited INI cannot point past the end.
        g_limitMode = std::clamp(static_cast<int>(Settings::GetSetting("ChanceLimit", 2.0f)), 0, 2);
        g_ceiling = Settings::GetSetting("ChanceCeiling", 50.0f);
        // Built once here so the page never allocates label strings per frame.
        for (auto& row : g_rows) {
            row.chanceLabel = std::string(row.label) + " Chance";
            row.shareLabel = std::string(row.label) + " Damage";
            row.chanceKey = std::string(row.key) + "Chance";
            row.shareKey = std::string(row.key) + "Share";
            row.chance = Settings::GetSetting(row.chanceKey, row.defaultChance);
            row.share = Settings::GetSetting(row.shareKey, row.defaultShare);
        }
    }

    class SettingsPage : public FUCK::ITool
    {
    public:
        const char* Name() const override
        {
            return "Critical Overhaul";
        }

        const char* Group() const override
        {
            return "Calibre";
        }

        void Draw() override
        {
            if (g_settingsDirty.exchange(false, std::memory_order_acquire)) {
                LoadFromSettings();
            }

            FUCK::SeparatorText("Critical Hits");

            Toggle(
                "Enable Critical Hits",
                &g_enabled,
                "Enabled",
                "Enables percentage-based critical hits that scale with landed damage.");

            const bool off = !g_enabled;
            FUCK::BeginDisabled(off);

            Slider(
                "Critical Damage",
                &g_critDamage,
                "CritDamage",
                0.0f,
                200.0f,
                "%.0f%%",
                "Bonus damage added on a player critical hit, calculated as a percentage of landed damage including tempering, perks, and enchantments.");

            FUCK::SeparatorText("Enemies");

            Toggle(
                "Enemy Critical Hits",
                &g_npcCrits,
                "NpcCrits",
                "Allows enemies to land critical hits using their own weapon chances and perks.");

            FUCK::BeginDisabled(!g_npcCrits);
            Slider(
                "Enemy Critical Damage",
                &g_npcCritDamage,
                "NpcCritDamage",
                0.0f,
                200.0f,
                "%.0f%%",
                "Bonus damage added when an enemy lands a critical hit.");
            FUCK::EndDisabled();

            FUCK::SeparatorText("Locational Criticals");

            Toggle(
                "Enable Locational Criticals",
                &g_locationalCrits,
                "LocationalCrits",
                "Multiplies critical hit chance and bonus damage by the body part struck when Precision is installed.");
            FUCK::TextDisabledWrapped(
                "%s",
                Locational::Available()
                    ? "Precision: Active"
                    : "Precision: Not detected (multipliers stay at 1.0x)");

            FUCK::BeginDisabled(!g_locationalCrits);
            Slider(
                "Head Chance",
                &g_headChance,
                "HeadChance",
                0.0f,
                3.0f,
                "x%.2f",
                "Critical hit chance multiplier on head strikes.");
            Slider(
                "Head Damage",
                &g_headDamage,
                "HeadDamage",
                0.0f,
                3.0f,
                "x%.2f",
                "Critical bonus damage multiplier on head strikes.");
            Slider(
                "Torso Chance",
                &g_torsoChance,
                "TorsoChance",
                0.0f,
                3.0f,
                "x%.2f",
                "Critical hit chance multiplier on torso strikes.");
            Slider(
                "Torso Damage",
                &g_torsoDamage,
                "TorsoDamage",
                0.0f,
                3.0f,
                "x%.2f",
                "Critical bonus damage multiplier on torso strikes.");
            Slider(
                "Limb Chance",
                &g_limbChance,
                "LimbChance",
                0.0f,
                3.0f,
                "x%.2f",
                "Critical hit chance multiplier on arm and leg strikes.");
            Slider(
                "Limb Damage",
                &g_limbDamage,
                "LimbDamage",
                0.0f,
                3.0f,
                "x%.2f",
                "Critical bonus damage multiplier on arm and leg strikes.");
            FUCK::EndDisabled();

            FUCK::SeparatorText("Magic");

            Toggle(
                "Spell Critical Hits",
                &g_magicCrits,
                "MagicCrits",
                "Allows fire-and-forget spells and powers to land critical hits. Concentration spells are excluded.");

            FUCK::BeginDisabled(!g_magicCrits);
            Slider(
                "Spell Critical Chance",
                &g_magicChance,
                "MagicCritChance",
                0.0f,
                100.0f,
                "%.0f%%",
                "Base critical hit chance for fire-and-forget spells.");
            Slider(
                "Spell Critical Damage",
                &g_magicShare,
                "MagicCritShare",
                0.0f,
                3.0f,
                "x%.2f",
                "Multiplier applied to Critical Damage when a spell lands a critical hit.");
            FUCK::EndDisabled();

            FUCK::SeparatorText("Critical Resistance");

            Toggle(
                "Critical Resistance Perks",
                &g_resist,
                "CritResist",
                "Allows defensive perks from supported perk overhauls to reduce incoming critical bonus damage.");

            FUCK::BeginDisabled(!g_resist);
            Slider(
                "Minimum Damage Floor",
                &g_resistFloor,
                "CritResistFloor",
                0.0f,
                100.0f,
                "%.0f%%",
                "Lowest share of critical bonus damage that remains after resistance perks stack, preventing full immunity.");
            FUCK::EndDisabled();

            FUCK::SeparatorText("Chance Scaling");

            const char* limits[] = { "Uncapped", "Hard Cap", "Diminishing Returns" };
            if (FUCK::Combo("Critical Chance Scaling", &g_limitMode, limits, static_cast<int>(std::size(limits)))) {
                logger::info("Menu: ChanceLimit = {}", g_limitMode);
                Settings::SaveSetting("ChanceLimit", static_cast<float>(g_limitMode));
                Crit::LoadTuning();
            }
            FUCK::SetTooltip(
                "Controls how high total critical hit chance can climb when weapon, perk, and locational bonuses stack.");

            FUCK::BeginDisabled(g_limitMode == 0);
            Slider(
                "Chance Cap",
                &g_ceiling,
                "ChanceCeiling",
                5.0f,
                100.0f,
                "%.0f%%",
                "Maximum critical hit chance under Hard Cap, or the upper limit approached under Diminishing Returns.");
            FUCK::EndDisabled();

            FUCK::SeparatorText("Weapon Classes");

            for (auto& row : g_rows) {
                Slider(
                    row.chanceLabel.c_str(),
                    &row.chance,
                    row.chanceKey,
                    0.0f,
                    100.0f,
                    "%.0f%%",
                    "Base critical hit chance for this weapon class.");
                Slider(
                    row.shareLabel.c_str(),
                    &row.share,
                    row.shareKey,
                    0.0f,
                    3.0f,
                    "x%.2f",
                    "Multiplier applied to Critical Damage for this weapon class.");
            }

            FUCK::EndDisabled();

            FUCK::SeparatorText("Notifications");

            Toggle(
                "Critical Hit Notifications",
                &g_notify,
                "NotifyOnCrit",
                "Displays the Critical Strike message and notifies listening mods when you land a critical hit.");

            FUCK::SeparatorText("Status");

            if (g_enabled) {
                FUCK::TextColoredWrapped(GOOD, "%s", "Status: Active");
            } else {
                FUCK::TextColoredWrapped(BAD, "%s", "Status: Disabled");
            }
            FUCK::TextWrapped("Criticals This Session: %d", Crit::CritCount());

            if (FUCK::Button("Refresh Live Stats")) {
                RequestLiveStats();
            }
            {
                std::scoped_lock lock(g_liveStatsLock);
                if (g_hasLiveStats) {
                    FUCK::TextWrapped(
                        "Equipped Chance: %.1f%%  |  Bonus Damage: +%.0f%%  |  Incoming Multiplier: x%.2f",
                        g_liveStats.effectiveCritChancePct,
                        g_liveStats.effectiveCritDamageShare * 100.0f,
                        g_liveStats.incomingCritResistMult);
                }
            }

            if (FUCK::Button("Reset to Defaults")) {
                ResetToDefaults();
            }
        }
    };

    SettingsPage g_settingsPage;
}

namespace Menu
{
    void Register()
    {
        // Connected under the plugin's own name, then registered once (ItzIvy05/Show-Player-In-Inventory/src/SettingsUI.cpp:735-741).
        if (!FUCK::Connect(SKSE::GetPluginName().data())) {
            logger::info("Menu: FLICK not connected, no menu registered.");
            return;
        }

        LoadFromSettings();

        FUCK::RegisterTool(&g_settingsPage);
        logger::info("Menu: registered the FLICK page.");
    }

    void MarkSettingsDirty() noexcept
    {
        g_settingsDirty.store(true, std::memory_order_release);
    }

    void ResetSessionState() noexcept
    {
        std::scoped_lock lock(g_liveStatsLock);
        g_hasLiveStats = false;
        g_liveStats = CalibreActorCritStats{};
    }
}
