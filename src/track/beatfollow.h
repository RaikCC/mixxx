#pragma once

#include "audio/frame.h"
#include "track/beats.h"

namespace mixxx {

/// What happens to the markers of a track - hotcues, loops, ETA notes, the
/// main cue, the downbeat - when its beatgrid is changed: a marker that sat
/// on a beat stays on that beat.
///
/// A marker that was placed with quantize on belongs to a beat line, not to
/// a place in the audio. If the grid is corrected, the line moves, and the
/// marker has to move with it; before this existed the markers stayed behind
/// and had to be moved by hand. A marker that was *not* on a beat (a main cue
/// on the first sound, a hotcue placed by ear) belongs to the audio and
/// stays.
///
/// "That beat" is the closest beat of the new grid, as long as it is less
/// than a quarter of a beat away. That covers what correcting a grid is:
/// moving it, a small change of tempo, each step of holding a key down. If
/// the closest new beat is further away, the grid was not corrected but
/// replaced (half or double tempo, another BPM typed in, a new analysis);
/// then it cannot be told which new line an old line has become, and the
/// marker stays where it is in the audio. (With a replaced grid some markers
/// will by chance lie within that quarter of a beat of a new line and are
/// taken there. They were quantized to a grid that did not fit the music,
/// so they did not mark a place in the audio that would be lost.)
///
/// Phrases are different, see PhraseLayout::snapAllToBeats(): their edges
/// always lie on beats.
namespace BeatFollow {

/// How far a position may be away from a beat to count as lying on it, in
/// frames. Positions that were put on a beat are that beat's position to the
/// last digit, or nearly so after having been shifted.
constexpr double kOnBeatToleranceFrames = 0.5;

/// See above: a marker follows a beat line that moved less than this
/// fraction of a beat, measured on the shorter of the old and the new beat.
constexpr double kMaxMoveBeats = 0.25;

/// Whether `position` lies on a beat of `pBeats`.
bool isOnBeat(const BeatsPointer& pBeats, audio::FramePos position);

/// Where a marker at `position` belongs after the beats of its track have
/// changed from `pOld` to `pNew`. Returns `position` itself if the marker
/// does not follow.
audio::FramePos follow(const BeatsPointer& pOld,
        const BeatsPointer& pNew,
        audio::FramePos position);

/// The same for the two ends of a loop: they follow together or not at all,
/// so the loop keeps its length in beats. Returns false, leaving both
/// untouched, if they do not follow.
bool followBoth(const BeatsPointer& pOld,
        const BeatsPointer& pNew,
        audio::FramePos* pStart,
        audio::FramePos* pEnd);

} // namespace BeatFollow

} // namespace mixxx
