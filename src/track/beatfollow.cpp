#include "track/beatfollow.h"

#include <algorithm>
#include <cmath>

namespace mixxx {

namespace BeatFollow {

namespace {

/// The length of the beat that starts at the beat at or behind `position`.
audio::FrameDiff_t beatLengthAt(const BeatsPointer& pBeats, audio::FramePos position) {
    return pBeats->iteratorFrom(position).beatLengthFrames();
}

} // namespace

bool isOnBeat(const BeatsPointer& pBeats, audio::FramePos position) {
    if (!pBeats || !position.isValid()) {
        return false;
    }
    const audio::FramePos closest = pBeats->findClosestBeat(position);
    return closest.isValid() && std::abs(closest - position) <= kOnBeatToleranceFrames;
}

audio::FramePos follow(const BeatsPointer& pOld,
        const BeatsPointer& pNew,
        audio::FramePos position) {
    if (!pNew || !isOnBeat(pOld, position)) {
        return position;
    }
    const audio::FramePos target = pNew->findClosestBeat(position);
    if (!target.isValid()) {
        return position;
    }
    const audio::FrameDiff_t beatLength = std::min(
            beatLengthAt(pOld, position), beatLengthAt(pNew, target));
    if (!(beatLength > 0) || std::abs(target - position) >= kMaxMoveBeats * beatLength) {
        return position;
    }
    return target;
}

bool followBoth(const BeatsPointer& pOld,
        const BeatsPointer& pNew,
        audio::FramePos* pStart,
        audio::FramePos* pEnd) {
    if (!pStart || !pEnd || !pStart->isValid() || !pEnd->isValid() ||
            !pNew || !isOnBeat(pOld, *pStart) || !isOnBeat(pOld, *pEnd)) {
        return false;
    }
    const audio::FramePos start = follow(pOld, pNew, *pStart);
    const audio::FramePos end = follow(pOld, pNew, *pEnd);
    // Followed means: sits on a beat of the new grid now. (A line that did
    // not move at all is followed as well.)
    if (!isOnBeat(pNew, start) || !isOnBeat(pNew, end) || start >= end) {
        return false;
    }
    *pStart = start;
    *pEnd = end;
    return true;
}

} // namespace BeatFollow

} // namespace mixxx
