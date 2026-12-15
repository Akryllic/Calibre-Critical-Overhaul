#pragma once

namespace Menu
{
    // Connects to FLICK on kDataLoaded when installed; without FLICK the plugin runs directly from the INI.
    void Register();

    // Signals FLICK's render thread to reload cached slider values after an external Papyrus SetSetting call.
    void MarkSettingsDirty() noexcept;

    // Clears cached player stat readouts across save loads and new games.
    void ResetSessionState() noexcept;
}
