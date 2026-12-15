#pragma once

#include <cstdint>

namespace Events
{
    // Attaches the debug animation graph sink on demand when tag logging is armed.
    bool AttachAnimationSink();

    // Detaches the debug animation graph sink once tag logging completes so normal play incurs zero graph dispatches.
    void DetachAnimationSink();

    // Resets per-session hit and UI state on kPostLoadGame and kNewGame.
    void OnGameLoaded();

    void StartTagLog(std::int32_t a_count) noexcept;
}
