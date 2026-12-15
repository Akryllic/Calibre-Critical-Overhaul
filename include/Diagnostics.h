#pragma once

namespace Diagnostics
{
    // Registers the FLICK Debug page on kDataLoaded after Menu::Register connects the interface.
    void Register();

    // Clears cached player debug snapshots across save loads and new games.
    void ResetSessionState() noexcept;
}
