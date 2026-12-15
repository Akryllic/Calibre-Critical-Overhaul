#include "PCH.h"
#include "Locational.h"

#include <array>
#include <atomic>
#include <mutex>
#include <string_view>

#pragma warning(push)
#pragma warning(disable : 4189)  // unreferenced local in vendored third-party header at /W4
#include "Precision-API.h"
#pragma warning(pop)
#include "Crit.h"
#include "logger.h"

namespace
{
    using Part = Locational::Part;

    // Resolves the NiAVObject owning an hkpCollidable via signed ownerOffset (ersh1/Precision/src/Offsets.h:150, ersh1/Precision/src/Havok/ContactListener.cpp:398).
    REL::Relocation<RE::NiAVObject* (*)(const RE::hkpCollidable*)>
        GetNiObjectFromCollidable{ RELOCATION_ID(76160, 77988) };

    PRECISION_API::IVPrecision1* g_precision{ nullptr };

    struct ExactBone
    {
        std::string_view name;
        Part part;
    };

    // Vanilla humanoid ragdoll bone names from Core Impact Framework's BM_NPCs.json.
    constexpr std::array<ExactBone, 19> HUMANOID_BONES{ {
        { "NPC Head [Head]", Part::Head },
        { "NPC Neck [Neck]", Part::Head },
        { "NPC Spine [Spn0]", Part::Torso },
        { "NPC Spine1 [Spn1]", Part::Torso },
        { "NPC Spine2 [Spn2]", Part::Torso },
        { "NPC COM [COM ]", Part::Torso },
        { "NPC Pelvis [Pelv]", Part::Torso },
        { "NPC L UpperArm [LUar]", Part::Limb },
        { "NPC L Forearm [LLar]", Part::Limb },
        { "NPC L Hand [LHnd]", Part::Limb },
        { "NPC R UpperArm [RUar]", Part::Limb },
        { "NPC R Forearm [RLar]", Part::Limb },
        { "NPC R Hand [RHnd]", Part::Limb },
        { "NPC L Thigh [LThg]", Part::Limb },
        { "NPC L Calf [LClf]", Part::Limb },
        { "NPC L Foot [Lft ]", Part::Limb },
        { "NPC R Thigh [RThg]", Part::Limb },
        { "NPC R Calf [RClf]", Part::Limb },
        { "NPC R Foot [Rft ]", Part::Limb },
    } };

    // Fixed-capacity lock-free FNV-1a cache packing a non-zero 56-bit hash tag in high bits and (Part + 1) in low 8 bits.
    // Memoizes both hits and unknown misses by value rather than BSFixedString pointer so unloaded NIF strings can never alias a recycled address.
    constexpr std::size_t MEMO_SLOTS = 512;
    std::array<std::atomic<std::uint64_t>, MEMO_SLOTS> g_nodeMemo{};

    // FormID in bits [8..39] and Part in bits [0..7], consumed once by Crit::Apply via atomic exchange.
    std::atomic<std::uint64_t> g_lastHit{ 0 };

    std::atomic_bool g_logNodes{ false };
    std::mutex g_nodeLock;
    std::string g_lastNodeName;

    [[nodiscard]] constexpr std::uint64_t Pack(RE::FormID a_id, Part a_part) noexcept
    {
        return (static_cast<std::uint64_t>(a_id) << 8) | static_cast<std::uint8_t>(a_part);
    }

    [[nodiscard]] constexpr char AsciiLower(char a_ch) noexcept
    {
        return (a_ch >= 'A' && a_ch <= 'Z') ? static_cast<char>(a_ch + ('a' - 'A')) : a_ch;
    }

    [[nodiscard]] constexpr bool ContainsIgnoreCase(std::string_view a_haystack, std::string_view a_needle) noexcept
    {
        if (a_needle.empty() || a_haystack.size() < a_needle.size()) {
            return false;
        }
        const std::size_t limit = a_haystack.size() - a_needle.size();
        for (std::size_t i = 0; i <= limit; ++i) {
            std::size_t j = 0;
            while (j < a_needle.size() && AsciiLower(a_haystack[i + j]) == a_needle[j]) {
                ++j;
            }
            if (j == a_needle.size()) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] constexpr std::uint64_t HashNodeName(std::string_view a_node) noexcept
    {
        std::uint64_t hash = 14695981039346656037ULL;
        for (const unsigned char ch : a_node) {
            hash ^= ch;
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    // Classifies creature and modded ragdoll bones using Core Impact Framework's animal and creature naming tokens, including vanilla typos such as Scull, Forarm, and Caf.
    // Actors with AI disabled via tai clear kProcessMe, so Precision falls back to their bhkCharacterController root "skeleton.nif", which rightly resolves to Unknown (ersh1/Precision/src/Hooks.cpp:454, ersh1/Precision/src/Hooks.cpp:857-859).
    [[nodiscard]] Part ClassifyUncached(std::string_view a_node) noexcept
    {
        for (const auto& entry : HUMANOID_BONES) {
            if (entry.name == a_node) {
                return entry.part;
            }
        }

        for (const std::string_view head : { "head"sv, "neck"sv, "skull"sv, "scull"sv, "jaw"sv }) {
            if (ContainsIgnoreCase(a_node, head)) {
                return Part::Head;
            }
        }

        if (a_node.find("COM"sv) != std::string_view::npos) {
            return Part::Torso;
        }
        for (const std::string_view torso : { "spine"sv, "pelv"sv, "torso"sv, "ribcage"sv, "trunk"sv, "chest"sv }) {
            if (ContainsIgnoreCase(a_node, torso)) {
                return Part::Torso;
            }
        }

        for (const std::string_view limb : {
                 "arm"sv, "forarm"sv, "hand"sv, "palm"sv, "thigh"sv, "calf"sv, "caf"sv, "foot"sv,
                 "leg"sv, "ankle"sv, "hoof"sv, "toe"sv, "humerus"sv, "radius"sv, "metacarpus"sv,
                 "femur"sv, "tibia"sv, "cannon"sv, "phalan"sv, "finger"sv, "wing"sv, "claw"sv }) {
            if (ContainsIgnoreCase(a_node, limb)) {
                return Part::Limb;
            }
        }

        return Part::Unknown;
    }

    [[nodiscard]] Part PartOf(std::string_view a_node) noexcept
    {
        const std::uint64_t hash = HashNodeName(a_node);
        const std::uint64_t tag = (hash >> 8) | 1ULL;
        auto& slot = g_nodeMemo[hash & (MEMO_SLOTS - 1)];

        const std::uint64_t cached = slot.load(std::memory_order_relaxed);
        if ((cached >> 8) == tag) {
            return static_cast<Part>((cached & 0xFFu) - 1u);
        }

        const Part part = ClassifyUncached(a_node);
        const std::uint64_t encoded = (tag << 8) | (static_cast<std::uint64_t>(part) + 1ULL);
        slot.store(encoded, std::memory_order_relaxed);
        return part;
    }

    void RecordHit(const PRECISION_API::PrecisionHitData& a_hit)
    {
        if (!Crit::IsLocationalActive() && !g_logNodes.load(std::memory_order_relaxed)) {
            return;
        }
        auto* target = a_hit.target ? a_hit.target->As<RE::Actor>() : nullptr;
        if (!target || !a_hit.hitRigidBody) {
            return;
        }
        const auto* collidable = a_hit.hitRigidBody->GetCollidable();
        if (!collidable) {
            return;
        }
        const auto* node = GetNiObjectFromCollidable(collidable);
        if (!node) {
            return;
        }

        const std::string_view name(node->name.c_str(), node->name.size());
        if (name.empty()) {
            return;
        }

        // PendingHit::Run invokes pre-hit callbacks right before DealDamage on the same thread (ersh1/Precision/src/PendingHit.cpp:51,232).
        g_lastHit.store(Pack(target->GetFormID(), PartOf(name)), std::memory_order_release);

        if (g_logNodes.load(std::memory_order_relaxed)) {
            std::scoped_lock lock(g_nodeLock);
            g_lastNodeName.assign(name);
        }
    }
}

namespace Locational
{
    void Register()
    {
        // Request V1 rather than the V4 default so older installed Precision builds still answer.
        auto* api = static_cast<PRECISION_API::IVPrecision1*>(
            PRECISION_API::RequestPluginAPI(PRECISION_API::InterfaceVersion::V1));
        if (!api) {
            logger::info("Locational: Precision absent, hit locations stay unknown.");
            return;
        }

        const auto result = api->AddPreHitCallback(
            SKSE::GetPluginHandle(),
            [](const PRECISION_API::PrecisionHitData& a_hit) {
                RecordHit(a_hit);
                return PRECISION_API::PreHitCallbackReturn{};
            });

        if (result != PRECISION_API::APIResult::OK) {
            logger::warn("Locational: Precision refused the pre-hit callback, hit locations stay unknown.");
            return;
        }

        g_precision = api;
        logger::info("Locational: Precision hooked, hit locations available.");
    }

    Part PartFor(const RE::Actor* a_target) noexcept
    {
        if (!g_precision || !a_target) {
            return Part::Unknown;
        }
        const auto packed = g_lastHit.exchange(0, std::memory_order_acq_rel);
        if (static_cast<RE::FormID>(packed >> 8) != a_target->GetFormID()) {
            return Part::Unknown;
        }
        return static_cast<Part>(packed & 0xFFu);
    }

    void Reset() noexcept
    {
        g_lastHit.store(0, std::memory_order_relaxed);
    }

    const char* PartName(Part a_part) noexcept
    {
        switch (a_part) {
        case Part::Head: return "head";
        case Part::Torso: return "torso";
        case Part::Limb: return "limb";
        default: return "unknown";
        }
    }

    void SetNodeLogging(bool a_on) noexcept
    {
        g_logNodes.store(a_on, std::memory_order_relaxed);
    }

    std::string LastNodeName()
    {
        std::scoped_lock lock(g_nodeLock);
        return g_lastNodeName;
    }

    bool Available() noexcept
    {
        return g_precision != nullptr;
    }
}
