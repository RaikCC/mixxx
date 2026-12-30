#pragma once

/// How the programmed jumps between phrases (engine/phraseprogram.h) get along
/// with an active loop on the deck. All positions in frames, the deck plays
/// forward.
///
/// A loop holds the deck that has got into it: nothing takes it out before the
/// loop is switched off. A loop that is still ahead of the deck, or that lies
/// behind it, has no say.
///
/// Where the jump goes does not matter for whether it is carried out. What
/// becomes of the loop is the same as with a jump to a hotcue, see
/// LoopingControl::notifySeek(): it stays on if the target lies in front of it
/// or in it, and is switched off if the target lies behind it.
namespace ProgramJumpLoop {

/// The edges of a loop and those of the phrases usually lie on the same beats,
/// but may have been worked out in different ways.
inline constexpr double kToleranceFrames = 1.0;

/// Whether a deck at `position` gets to `trigger` without being in the loop.
/// The start of the loop itself is still outside of it, if the deck comes from
/// in front of the loop. With every round the deck may be reported a fraction
/// of a frame behind the end; it is in the loop nevertheless.
inline bool reachesTrigger(
        double position, double trigger, double loopStart, double loopEnd) {
    return position > loopEnd + kToleranceFrames ||
            (position < loopStart && trigger <= loopStart + kToleranceFrames);
}

/// `target`, or the edge of the loop it is meant to lie on.
inline double snapToLoopEdge(double target, double loopStart, double loopEnd) {
    if (target > loopStart - kToleranceFrames && target < loopStart + kToleranceFrames) {
        return loopStart;
    }
    if (target > loopEnd - kToleranceFrames && target < loopEnd + kToleranceFrames) {
        return loopEnd;
    }
    return target;
}

} // namespace ProgramJumpLoop
