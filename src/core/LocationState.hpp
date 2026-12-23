// SPDX-License-Identifier: MIT
#pragma once

namespace fezbeky
{

// Whether a video's file can be reached.
enum class LocationState
{
    Present,
    Offline, // its drive is not mounted
    NotFound // its drive is here, but its video folder isn't: renamed or moved, or not yet
};

} // namespace fezbeky
