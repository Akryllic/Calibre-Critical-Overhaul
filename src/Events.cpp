#include "PCH.h"
#include "Events.h"

#include <algorithm>
#include <atomic>

#include "Crit.h"
#include "Diagnostics.h"
#include "Locational.h"
#include "Menu.h"
#include "Util.h"
#include "logger.h"

namespace
{
    std::atomic_bool g_sinkAttached{ false };
    std::atomic<std::int32_t> g_tagLogRemaining{ 0 };
    RE::BSFixedString g_tagGraphDeleting{};

    class AnimationSink : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
    {
    public:
        static AnimationSink* GetSingleton()
        {
            static AnimationSink instance;
            return &instance;
        }

        RE::BSEventNotifyControl ProcessEvent(
            const RE::BSAnimationGraphEvent* a_event,
            RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
        {
            if (!a_event) {
                return RE::BSEventNotifyControl::kContinue;
            }

            auto left = g_tagLogRemaining.load(std::memory_order_relaxed);
            while (left > 0) {
                if (g_tagLogRemaining.compare_exchange_weak(
                        left, left - 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                    logger::info("anim: \"{}\" | {} left", a_event->tag.c_str(), left - 1);
                    if (left == 1) {
                        if (auto* tasks = SKSE::GetTaskInterface()) {
                            tasks->AddTask([]() {
                                if (g_tagLogRemaining.load(std::memory_order_acquire) <= 0) {
                                    Events::DetachAnimationSink();
                                }
                            });
                        }
                    }
                    break;
                }
            }

            // Comparing interned BSFixedStrings is a single pointer check rather than _strnicmp (CommonLibSSE-NG/include/RE/B/BSFixedString.h:139).
            if (a_event->tag == g_tagGraphDeleting) {
                g_sinkAttached.store(false, std::memory_order_relaxed);
                return RE::BSEventNotifyControl::kContinue;
            }

            return RE::BSEventNotifyControl::kContinue;
        }
    };
}

namespace Events
{
    // Per graph rather than Actor::AddAnimationGraphEventSink, which adds only to graphs.front() and returns false when already registered.
    bool AttachAnimationSink()
    {
        auto* player = Util::Player();
        if (!player) {
            return false;
        }

        RE::BSAnimationGraphManagerPtr manager;
        player->GetAnimationGraphManager(manager);
        if (!manager) {
            return false;
        }

        if (g_tagGraphDeleting.empty()) {
            g_tagGraphDeleting = "GraphDeleting";
        }

        std::size_t attached = 0;
        for (const auto& graph : manager->graphs) {
            if (!graph) {
                continue;
            }
            auto* source = graph->GetEventSource<RE::BSAnimationGraphEvent>();
            if (!source) {
                continue;
            }
            source->RemoveEventSink(AnimationSink::GetSingleton());
            source->AddEventSink(AnimationSink::GetSingleton());
            ++attached;
        }

        if (attached == 0) {
            return false;
        }

        g_sinkAttached.store(true, std::memory_order_relaxed);
        logger::info("Events: debug animation sink attached to {} graph(s).", attached);
        return true;
    }

    void DetachAnimationSink()
    {
        g_sinkAttached.store(false, std::memory_order_release);

        auto* player = Util::Player();
        if (!player) {
            return;
        }

        RE::BSAnimationGraphManagerPtr manager;
        player->GetAnimationGraphManager(manager);
        if (!manager) {
            return;
        }

        for (const auto& graph : manager->graphs) {
            if (!graph) {
                continue;
            }
            if (auto* source = graph->GetEventSource<RE::BSAnimationGraphEvent>()) {
                source->RemoveEventSink(AnimationSink::GetSingleton());
            }
        }
        logger::info("Events: debug animation sink detached.");
    }

    void OnGameLoaded()
    {
        g_sinkAttached.store(false, std::memory_order_relaxed);
        g_tagLogRemaining.store(0, std::memory_order_release);
        Locational::Reset();
        Crit::ResetSessionStats();
        Menu::ResetSessionState();
        Diagnostics::ResetSessionState();
        logger::info("Events: per-session state cleared for the loaded game.");
    }

    void StartTagLog(std::int32_t a_count) noexcept
    {
        const auto clamped = std::max<std::int32_t>(0, a_count);
        g_tagLogRemaining.store(clamped, std::memory_order_release);
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([]() {
                if (g_tagLogRemaining.load(std::memory_order_acquire) > 0) {
                    AttachAnimationSink();
                } else {
                    DetachAnimationSink();
                }
            });
        }
    }
}
