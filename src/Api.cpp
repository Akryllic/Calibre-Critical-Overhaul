#include "PCH.h"

#define CALIBRE_API_EXPORTS
#include "CalibreAPI.h"

#include "ApiInternal.h"
#include "Crit.h"
#include "logger.h"

#include <array>
#include <atomic>

namespace
{
    std::array<std::atomic<CalibrePreCritCallback>, CALIBRE_API_MAX_LISTENERS> g_preCallbacks{};
    std::atomic<std::uint32_t> g_preCount{ 0 };

    std::array<std::atomic<CalibrePostCritCallback>, CALIBRE_API_MAX_LISTENERS> g_postCallbacks{};
    std::atomic<std::uint32_t> g_postCount{ 0 };

    // Registration runs during SKSE startup (kPostLoad/kDataLoaded), while combat threads read lock-free via acquire loads.
    // CAS slot claiming prevents lost updates even if two plugins register concurrently without sharing a mutex.
    template <class CallbackFn>
    [[nodiscard]] CalibreApiResult RegisterInTable(
        std::uint32_t a_apiVersion,
        CallbackFn a_callback,
        std::array<std::atomic<CallbackFn>, CALIBRE_API_MAX_LISTENERS>& a_table,
        std::atomic<std::uint32_t>& a_count,
        const char* a_label) noexcept
    {
        if (a_apiVersion != CALIBRE_API_VERSION) {
            return kCalibreApi_VersionMismatch;
        }
        if (!a_callback) {
            return kCalibreApi_InvalidArg;
        }

        for (;;) {
            const std::uint32_t count = a_count.load(std::memory_order_acquire);
            for (std::uint32_t i = 0; i < count && i < CALIBRE_API_MAX_LISTENERS; ++i) {
                if (a_table[i].load(std::memory_order_acquire) == a_callback) {
                    return kCalibreApi_AlreadyRegistered;
                }
            }
            if (count >= CALIBRE_API_MAX_LISTENERS) {
                logger::warn("API: {} table full ({} listeners).", a_label, CALIBRE_API_MAX_LISTENERS);
                return kCalibreApi_TableFull;
            }

            CallbackFn expected = nullptr;
            if (a_table[count].compare_exchange_strong(
                    expected, a_callback, std::memory_order_release, std::memory_order_relaxed)) {
                a_count.fetch_add(1u, std::memory_order_release);
                logger::info("API: registered {} listener #{}.", a_label, count + 1u);
                return kCalibreApi_OK;
            }
        }
    }
}

namespace Api
{
    bool HasPreModifiers() noexcept
    {
        return g_preCount.load(std::memory_order_acquire) != 0u;
    }

    bool HasPostCallbacks() noexcept
    {
        return g_postCount.load(std::memory_order_acquire) != 0u;
    }

    void DispatchPreCrit(CalibrePreCritContext& a_context) noexcept
    {
        const std::uint32_t count = g_preCount.load(std::memory_order_acquire);
        for (std::uint32_t i = 0; i < count && i < CALIBRE_API_MAX_LISTENERS; ++i) {
            if (const auto fn = g_preCallbacks[i].load(std::memory_order_acquire)) {
                fn(std::addressof(a_context));
            }
        }
    }

    void DispatchPostCrit(const CalibrePostCritEvent& a_event) noexcept
    {
        const std::uint32_t count = g_postCount.load(std::memory_order_acquire);
        for (std::uint32_t i = 0; i < count && i < CALIBRE_API_MAX_LISTENERS; ++i) {
            if (const auto fn = g_postCallbacks[i].load(std::memory_order_acquire)) {
                fn(std::addressof(a_event));
            }
        }
    }
}

extern "C"
{
    CalibreApiResult __cdecl Calibre_RegisterPreCritModifier(
        std::uint32_t a_apiVersion,
        CalibrePreCritCallback a_callback) noexcept
    {
        return RegisterInTable(a_apiVersion, a_callback, g_preCallbacks, g_preCount, "pre-crit");
    }

    CalibreApiResult __cdecl Calibre_RegisterPostCritCallback(
        std::uint32_t a_apiVersion,
        CalibrePostCritCallback a_callback) noexcept
    {
        return RegisterInTable(a_apiVersion, a_callback, g_postCallbacks, g_postCount, "post-crit");
    }

    CalibreApiResult __cdecl Calibre_QueryActorCritStats(
        std::uint32_t a_apiVersion,
        RE::Actor* a_actor,
        CalibreActorCritStats* a_outStats) noexcept
    {
        if (a_apiVersion != CALIBRE_API_VERSION) {
            return kCalibreApi_VersionMismatch;
        }
        if (!a_actor || !a_outStats) {
            return kCalibreApi_InvalidArg;
        }

        *a_outStats = CalibreActorCritStats{};
        a_outStats->apiVersion = CALIBRE_API_VERSION;
        Crit::QueryActorStats(a_actor, *a_outStats);
        return kCalibreApi_OK;
    }
}
