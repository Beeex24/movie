#pragma once

// Internal helpers shared by the edit:: implementation files (not installed).

#include "destiny/model/TimelineEdit.h"

namespace destiny::model::edit::detail {

/// The clip with `id` if it exists and its track is not locked.
EditResult modifiableClip(Timeline& tl, const ClipId& id, Clip** out);

} // namespace destiny::model::edit::detail
