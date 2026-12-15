#pragma once

#include "CalibreAPI.h"

namespace Api
{
    [[nodiscard]] bool HasPreModifiers() noexcept;
    [[nodiscard]] bool HasPostCallbacks() noexcept;

    void DispatchPreCrit(CalibrePreCritContext& a_context) noexcept;
    void DispatchPostCrit(const CalibrePostCritEvent& a_event) noexcept;
}
