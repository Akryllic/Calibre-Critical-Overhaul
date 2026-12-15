#include "PCH.h"
#include "Diagnostics.h"

#include <algorithm>
#include <mutex>

#include <FUCK_API.h>

#include "CalibreAPI.h"
#include "Crit.h"
#include "Events.h"
#include "Locational.h"
#include "Util.h"
#include "logger.h"

namespace
{
    constexpr ImVec4 GOOD{ 0.212f, 0.561f, 0.447f, 1.0f };
    constexpr ImVec4 BAD{ 0.831f, 0.216f, 0.451f, 1.0f };

    struct PlayerSnapshot
    {
        bool valid{ false };
        RE::FormID formID{ 0 };
        bool is3DLoaded{ false };
        bool inCombat{ false };
        float health{ 0.0f };
        float healthMax{ 0.0f };
        float magicka{ 0.0f };
        float magickaMax{ 0.0f };
        float stamina{ 0.0f };
        float staminaMax{ 0.0f };
        CalibreActorCritStats critStats{};
    };

    std::mutex g_snapshotLock;
    PlayerSnapshot g_snapshot{};
    int g_tagLogCount{ 40 };
    int g_hitLogCount{ 20 };

    // FLICK draws off the game thread, so RE::PlayerCharacter and perk queries run on the main thread via SKSE TaskInterface.
    void RequestPlayerSnapshot()
    {
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([]() {
                PlayerSnapshot next{};
                if (auto* player = Util::Player()) {
                    next.valid = true;
                    next.formID = player->GetFormID();
                    next.is3DLoaded = player->Is3DLoaded();
                    next.inCombat = player->IsInCombat();
                    if (auto* owner = player->AsActorValueOwner()) {
                        // Temporary modifiers hold ability pool bonuses such as racial stats, matching Actor::GetActorValueMax (CommonLibSSE-NG/src/RE/A/Actor.cpp:358-362).
                        const auto maxPool = [&](RE::ActorValue a_av) {
                            return owner->GetPermanentActorValue(a_av) +
                                   player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, a_av);
                        };
                        next.health = owner->GetActorValue(RE::ActorValue::kHealth);
                        next.healthMax = maxPool(RE::ActorValue::kHealth);
                        next.magicka = owner->GetActorValue(RE::ActorValue::kMagicka);
                        next.magickaMax = maxPool(RE::ActorValue::kMagicka);
                        next.stamina = owner->GetActorValue(RE::ActorValue::kStamina);
                        next.staminaMax = maxPool(RE::ActorValue::kStamina);
                    }
                    next.critStats.apiVersion = CALIBRE_API_VERSION;
                    Crit::QueryActorStats(player, next.critStats);
                }
                std::scoped_lock lock(g_snapshotLock);
                g_snapshot = next;
            });
        }
    }

    // Release builds start at info (logger.h); raising the runtime level lets bugs be traced without a rebuild.
    void DrawLogging()
    {
        const auto level = spdlog::get_level();

        const auto levelButton = [&](const char* a_label, spdlog::level::level_enum a_level) {
            if (level == a_level) {
                FUCK::TextColored(GOOD, "%s", a_label);
            } else if (FUCK::Button(a_label)) {
                spdlog::set_level(a_level);
                spdlog::flush_on(a_level);
                logger::info("Log level set to {}.", a_label);
            }
        };

        FUCK::Text("%s", "Log Level");
        FUCK::SameLine();
        levelButton("Info", spdlog::level::info);
        FUCK::SameLine();
        levelButton("Debug", spdlog::level::debug);
        FUCK::SameLine();
        levelButton("Trace", spdlog::level::trace);
    }

    void DrawAnimationTags()
    {
        FUCK::SeparatorText("Animation Tags");

        if (FUCK::SliderInt("Tags to Log", &g_tagLogCount, 10, 200)) {
            g_tagLogCount = std::clamp(g_tagLogCount, 10, 200);
        }
        FUCK::SetTooltip("Logs the next N animation graph events emitted by the player.");
        if (FUCK::Button("Start Tag Log##tags")) {
            const auto count = static_cast<std::int32_t>(g_tagLogCount);
            Events::StartTagLog(count);
        }
    }

    void DrawHitLog()
    {
        FUCK::SeparatorText("Hit Log");

        if (FUCK::SliderInt("Hits to Log", &g_hitLogCount, 1, 100)) {
            g_hitLogCount = std::clamp(g_hitLogCount, 1, 100);
        }
        FUCK::SetTooltip("Logs detailed fields for the next N attacks; normal play writes no per-hit lines.");
        FUCK::TextWrapped("Criticals This Session: %d", Crit::CritCount());
        FUCK::TextWrapped("Precision: %s", Locational::Available() ? "Active" : "Not detected");

        const auto left = Crit::HitLogRemaining();
        if (FUCK::Button(left > 0 ? "Stop Hit Log##hitlog" : "Start Hit Log##hitlog")) {
            Crit::StartHitLog(left > 0 ? 0 : g_hitLogCount);
        }
        if (left > 0) {
            FUCK::SameLine();
            FUCK::TextColored(GOOD, "%d remaining", left);
        }
    }

    void DrawPlayerState()
    {
        FUCK::SeparatorText("Player Snapshot");

        if (FUCK::Button("Refresh Snapshot")) {
            RequestPlayerSnapshot();
        }

        PlayerSnapshot snap{};
        {
            std::scoped_lock lock(g_snapshotLock);
            snap = g_snapshot;
        }

        if (!snap.valid) {
            FUCK::TextColoredWrapped(BAD, "%s", "No player snapshot captured yet.");
            return;
        }

        FUCK::TextWrapped("Form ID: %08X", snap.formID);
        FUCK::TextWrapped("3D Loaded: %s", snap.is3DLoaded ? "Yes" : "No");
        FUCK::TextWrapped("In Combat: %s", snap.inCombat ? "Yes" : "No");
        FUCK::TextWrapped("Health: %.0f / %.0f", snap.health, snap.healthMax);
        FUCK::TextWrapped("Magicka: %.0f / %.0f", snap.magicka, snap.magickaMax);
        FUCK::TextWrapped("Stamina: %.0f / %.0f", snap.stamina, snap.staminaMax);
        FUCK::TextWrapped(
            "Critical Stats: %.1f%% chance  |  +%.0f%% bonus  |  x%.2f incoming",
            snap.critStats.effectiveCritChancePct,
            snap.critStats.effectiveCritDamageShare * 100.0f,
            snap.critStats.incomingCritResistMult);
    }

    class DebugPage : public FUCK::ITool
    {
    public:
        const char* Name() const override
        {
            return "Critical Overhaul Debug";
        }

        const char* Group() const override
        {
            return "Calibre";
        }

        void Draw() override
        {
            DrawLogging();
            DrawHitLog();
            DrawPlayerState();
            DrawAnimationTags();
        }
    };

    DebugPage g_debugPage;
}

namespace Diagnostics
{
    void Register()
    {
        if (!FUCK::GetInterface()) {
            return;
        }

        FUCK::RegisterTool(&g_debugPage);
        logger::info("Diagnostics: registered the FLICK debug page.");
    }

    void ResetSessionState() noexcept
    {
        std::scoped_lock lock(g_snapshotLock);
        g_snapshot = PlayerSnapshot{};
    }
}
