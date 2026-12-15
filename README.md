# Calibre - Critical Overhaul

SKSE plugin (`CommonLibSSE-NG`, C++23) that replaces Skyrim's flat weapon-record critical damage addition with post-armour landed-damage critical scaling across `1.5.97`, `1.6.1170`, and `1.7.104` from a single DLL.

## Architecture

| File | Responsibility |
|---|---|
| `src/plugin.cpp` | SKSE lifecycle, trampoline sizing, and `kDataLoaded` initialization order |
| `src/Hooks.cpp` | Three 5-byte `0xE8` `write_call<5>` hooks (`IsCallSite`-verified): vanilla crit suppression, post-armour combat-hit application, and fire-and-forget spell magnitude |
| `src/Crit.cpp`, `src/CritPerks.cpp` | Per-weapon critical chance and damage share, multiplicative `EP 2` perk evaluation, `Critical Charge` guaranteed-crit preservation, diminishing-returns chance limit, and optional PEPE critical resistance |
| `src/Locational.cpp` | Optional Precision V1 pre-hit body-part resolution (`Head`, `Torso`, `Limb`) with lock-free FNV-1a node memoization and single-hit atomic consumption |
| `include/CalibreAPI.h`, `src/Api.cpp` | Versioned, lock-free `extern "C"` interop surface (`CALIBRE_API_VERSION = 1`) resolved via `GetModuleHandleW` + `GetProcAddress` |
| `src/Settings.cpp`, `data/SKSE/Plugins/CalibreCriticalOverhaul.ini` | Comment-preserving INI loader and writer |
| `src/Menu.cpp`, `src/Diagnostics.cpp` | Optional FLICK settings and diagnostic pages with main-thread task snapshots (effective permanent + temporary Health, Magicka, and Stamina pools) |
| `src/Papyrus.cpp` | `CalibreCriticalOverhaulNative` native bindings (`GetSetting`, `SetSetting`) |

## Compatibility Patches

The release FOMOD includes optional ESL-flagged compatibility patches generated deterministically in xEdit:

* **`Calibre - Paths of Empyrean.esp`**: neutralizes the hidden `+3%` base melee critical chance perk, reconciles flat `EP 2` additions and high multiplicative crit-damage perks (`Way of the Monk`, `Trick Shot`, `Striking Snake`, and all 24 `Apex Hunter` creature perks) for Calibre's landed-damage share, and wires `Perfect Defense` (Heavy Armor 75) to `GROUP__CalibreCritResist` (`0.50x` incoming critical bonus while wearing a full Heavy Armor set).
* **`Calibre - Adamant.esp`**: replaces Adamant 5.x's `EP 51` spell-proc critical perks across One-Handed, Two-Handed, and Archery with native `EP 1` critical chance and `EP 2` critical damage multipliers tuned for Calibre (preserving Bow-only Archery gating), and wires `Impenetrable` (Heavy Armor) to `GROUP__CalibreCritResist` (`0.50x` incoming critical bonus while wearing a Heavy chestpiece).

## Requirements

* [CMake](https://cmake.org/) 3.24+
* [vcpkg](https://github.com/microsoft/vcpkg) (`VCPKG_ROOT` set)
* [CommonLibSSE-NG](https://github.com/CharmedBaryon/CommonLibSSE-NG) (`COMMONLIB_SSE_FOLDER` set)
* Visual Studio 2022 (MSVC C++23 toolset)

## Building

```powershell
Set-Location "C:\Development\Calibre"
& .\build.bat release configure
```

Outputs `CalibreCriticalOverhaul.dll` and `data/SKSE/Plugins/CalibreCriticalOverhaul.ini`.

## Credits

* [CharmedBaryon](https://github.com/CharmedBaryon/CommonLibSSE-NG) and the CommonLibSSE-NG contributors
* [Ershin](https://github.com/ersh1/Precision) for Precision and `Precision-API.h`
* [NoahBoddie](https://github.com/NoahBoddie/perk-entry-point-extender) for Perk Entry Point Extender and `PerkEntryPointExtenderAPI.h`
* [Fuzzlesz](https://github.com/Fuzzlesz/FUCK_API) for FLICK (`FUCK_API.h`, GPL-3.0)
