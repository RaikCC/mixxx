#pragma once

#include <QList>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>
#include <memory>

#include "audio/frame.h"
#include "track/beats.h"
#include "util/db/dbid.h"

namespace mixxx {

/// The role a phrase plays in the arrangement of a track. The set, the names
/// and the default colours follow the 14 section types of djay Pro 6
/// ("TrackSense").
///
/// The numeric values are stored in the database (`track_phrases.type`), so
/// they must never be renumbered. Append new types at the end.
enum class PhraseType {
    Intro = 0,
    Outro = 1,
    Verse = 2,
    PreChorus = 3,
    Chorus = 4,
    PostChorus = 5,
    Bridge = 6,
    Break = 7,
    Instrumental = 8,
    Groove = 9,
    Breakdown = 10,
    Buildup = 11,
    Drop = 12,
    Trim = 13,
};

constexpr int kNumPhraseTypes = 14;

/// How a phrase came into existence. Only `Manual` is produced so far; the
/// value is stored so a later automatic analysis can tell its own phrases
/// from the ones the user placed or corrected by hand.
enum class PhraseSource {
    Manual = 0,
    Analyzed = 1,
};

/// Length of a newly placed phrase, in beats.
constexpr int kDefaultPhraseBeats = 32;

/// All phrase types in the order they are offered in menus (= djay's order).
const QList<PhraseType>& allPhraseTypes();

/// Maps a stored integer back to a type. Unknown values (e.g. written by a
/// newer version) fall back to `Intro` and set `*pOk` to false.
PhraseType phraseTypeFromInt(int value, bool* pOk = nullptr);

/// The type a newly placed phrase starts with, given the type that was chosen
/// last (for the first phrase after a start that is `Intro`): the same type
/// again, except after a drop, which is followed by a groove. A new phrase is
/// placed without asking; the type is changed afterwards if it is not right.
PhraseType phraseTypeForNewPhrase(PhraseType lastType);

/// The full name shown on the waveform and in menus, e.g. "Pre-Chorus".
/// Deliberately not translated: these are the terms DJs use, and they match
/// djay.
QString phraseTypeName(PhraseType type);

/// A short form for places that are too narrow for the full name, e.g. "PRE".
QString phraseTypeShortName(PhraseType type);

/// The colour of a phrase type as 0xRRGGBB.
unsigned int phraseTypeRgb(PhraseType type);

/// The length of the range in beats according to the beatgrid. Not rounded:
/// a phrase that was placed without quantization can cover a fraction of a
/// beat. Returns 0 if there is no beatgrid or the range is empty.
double phraseLengthInBeats(const BeatsPointer& pBeats,
        audio::FramePos startPosition,
        audio::FramePos endPosition);

/// The end position of a new phrase that starts at `startPosition`:
/// `kDefaultPhraseBeats` beats later, or, without a beatgrid,
/// `fallbackLengthFrames` later.
audio::FramePos phraseDefaultEnd(const BeatsPointer& pBeats,
        audio::FramePos startPosition,
        audio::FrameDiff_t fallbackLengthFrames);

} // namespace mixxx

/// A typed, coloured range of a track that marks one part of its arrangement
/// (intro, buildup, drop, ...). Phrases are placed by hand on the waveform.
///
/// Unlike the rejected phrase grid (one anchor plus a fixed 32 beat period,
/// see fork-docs/FORK.md, decision 9) every phrase carries its own start and
/// its own length, so inserted bars and odd lengths are no problem.
///
/// A phrase covers the half-open range [start, end). Phrases of one track
/// never overlap, gaps are allowed; see mixxx::PhraseLayout.
class Phrase : public QObject {
    Q_OBJECT

  public:
    Phrase() = delete;

    /// Load an existing phrase from the database.
    Phrase(
            DbId id,
            mixxx::PhraseType type,
            mixxx::audio::FramePos startPosition,
            mixxx::audio::FramePos endPosition,
            mixxx::PhraseSource source);

    /// Initialize a new phrase that has not been saved yet.
    Phrase(
            mixxx::PhraseType type,
            mixxx::audio::FramePos startPosition,
            mixxx::audio::FramePos endPosition,
            mixxx::PhraseSource source = mixxx::PhraseSource::Manual);

    ~Phrase() override = default;

    bool isDirty() const;
    DbId getId() const;

    mixxx::PhraseType getType() const;
    void setType(mixxx::PhraseType type);

    mixxx::audio::FramePos getStartPosition() const;
    mixxx::audio::FramePos getEndPosition() const;
    /// Sets both ends at once, so moving a phrase is a single update.
    /// Ignored unless both positions are valid and `start < end`.
    void setRange(mixxx::audio::FramePos startPosition,
            mixxx::audio::FramePos endPosition);

    mixxx::PhraseSource getSource() const;

  signals:
    void updated();

  private:
    void setDirty(bool dirty);
    void setId(DbId id);

    mutable QMutex m_mutex;

    bool m_bDirty;
    DbId m_dbId;
    mixxx::PhraseType m_type;
    mixxx::audio::FramePos m_startPosition;
    mixxx::audio::FramePos m_endPosition;
    mixxx::PhraseSource m_source;

    friend class Track;
    friend class PhrasesDAO;
};

class PhrasePointer : public std::shared_ptr<Phrase> {
  public:
    PhrasePointer() = default;
    explicit PhrasePointer(Phrase* pPhrase)
            : std::shared_ptr<Phrase>(pPhrase, deleteLater) {
    }

  private:
    static void deleteLater(Phrase* pPhrase);
};

namespace mixxx {

/// The rules that keep the phrases of one track free of overlaps while they
/// are placed, moved and resized. Pure functions over frame positions, so
/// they can be tested without a waveform.
///
/// All functions take the phrase being edited as `pIgnore`, so it does not
/// collide with itself. Pass nullptr when placing a new phrase.
namespace PhraseLayout {

struct Range {
    audio::FramePos start;
    audio::FramePos end;

    bool isValid() const {
        return start.isValid() && end.isValid() && start < end;
    }
};

/// Returns the phrase that covers `position`, or null.
PhrasePointer phraseAt(const QList<PhrasePointer>& phrases,
        audio::FramePos position);

/// The next point behind `position` at which a phrase starts or ends, i.e.
/// where the arrangement changes next. Invalid if there is none.
audio::FramePos nextBoundary(const QList<PhrasePointer>& phrases,
        audio::FramePos position);

/// The earliest position a phrase may start at. A phrase may reach in front
/// of the start of the track: a track often begins in the middle of a phrase,
/// and its first phrase is then only complete if it starts before the audio
/// does. As a bound it may reach as far in front as the track is long.
audio::FramePos earliestStart(audio::FramePos trackEnd);

/// The free space around `range`: from the end of the closest phrase in front
/// of it to the start of the closest phrase behind it, limited to
/// [earliestStart(trackEnd), trackEnd]. `range` itself has to be free, i.e. it must not overlap any
/// phrase other than `pIgnore`; otherwise the result is invalid.
Range freeSpaceAround(const QList<PhrasePointer>& phrases,
        const Phrase* pIgnore,
        Range range,
        audio::FramePos trackEnd);

/// The range of a new phrase at `startPosition`: `desiredEnd` shortened to the
/// next phrase or the end of the track. Invalid if `startPosition` lies inside
/// a phrase or less than `minLengthFrames` are free.
Range placeNew(const QList<PhrasePointer>& phrases,
        audio::FramePos startPosition,
        audio::FramePos desiredEnd,
        audio::FramePos trackEnd,
        audio::FrameDiff_t minLengthFrames);

/// Moves `phrase` so that it starts at `desiredStart`, keeping its length.
/// The phrase stops at its neighbours, at the end of the track and at
/// earliestStart(); it never jumps over another phrase.
Range move(const QList<PhrasePointer>& phrases,
        const Phrase& phrase,
        audio::FramePos desiredStart,
        audio::FramePos trackEnd);

/// Moves the start of `phrase` to `desiredStart`. The end stays; the start
/// stops at the previous phrase and keeps at least `minLengthFrames`.
Range resizeStart(const QList<PhrasePointer>& phrases,
        const Phrase& phrase,
        audio::FramePos desiredStart,
        audio::FramePos trackEnd,
        audio::FrameDiff_t minLengthFrames);

/// Moves the end of `phrase` to `desiredEnd`. The start stays; the end stops
/// at the next phrase and keeps at least `minLengthFrames`.
Range resizeEnd(const QList<PhrasePointer>& phrases,
        const Phrase& phrase,
        audio::FramePos desiredEnd,
        audio::FramePos trackEnd,
        audio::FrameDiff_t minLengthFrames);

// --- With a beatgrid: every edge on a beat ---
//
// As soon as a track has a beatgrid, the edges of its phrases lie on beats,
// always, whether quantize is on or not: a phrase is a whole number of beats
// long. The functions below are what the editor uses then; the ones above
// are for tracks without beats, where there is nothing to count.
//
// Every limit is applied in whole beats. A phrase that does not fit in
// front of the next phrase or the end of the track ends on the last beat
// that does - it is never cut off between two beats, which is how phrases
// of 30.9 beats came about. Behind the last phrase of a track there may
// thus remain less than a beat of audio without a phrase.
//
// "Beats" are the beats of the track's own grid, whatever kind it is; with a
// tempo that changes within the track a beat is not always the same number
// of frames long, but a phrase is still a whole number of them.
//
// A phrase whose other edge is not on a beat (from before this existed, or
// after the grid was replaced) keeps that edge until it is edited or the
// grid changes, see snapAllToBeats().

/// The number of beats between the beats closest to the two ends of the
/// range, at least 1.
int wholeBeats(const BeatsPointer& pBeats, const Range& range);

/// A new phrase near `position`: it starts on the beat closest to it and is
/// `beats` beats long, or as many as fit in front of the next phrase and the
/// end of the track. Invalid if `position` lies inside a phrase or not even
/// one beat fits.
Range placeNewOnBeats(const QList<PhrasePointer>& phrases,
        const BeatsPointer& pBeats,
        audio::FramePos position,
        int beats,
        audio::FramePos trackEnd);

/// Moves `phrase` so that it starts on the beat closest to `desiredStart`,
/// keeping its number of beats. Stops at its neighbours and at the ends like
/// move().
Range moveOnBeats(const QList<PhrasePointer>& phrases,
        const BeatsPointer& pBeats,
        const Phrase& phrase,
        audio::FramePos desiredStart,
        audio::FramePos trackEnd);

/// Moves the start of `phrase` to the beat closest to `desiredStart`. At
/// least one beat is kept.
Range resizeStartOnBeats(const QList<PhrasePointer>& phrases,
        const BeatsPointer& pBeats,
        const Phrase& phrase,
        audio::FramePos desiredStart,
        audio::FramePos trackEnd);

/// Moves the end of `phrase` to the beat closest to `desiredEnd`. At least
/// one beat is kept.
Range resizeEndOnBeats(const QList<PhrasePointer>& phrases,
        const BeatsPointer& pBeats,
        const Phrase& phrase,
        audio::FramePos desiredEnd,
        audio::FramePos trackEnd);

/// The ranges the phrases have to have for all their edges to lie on beats
/// of `pBeats`: every edge goes to the closest beat. Used when the beatgrid
/// of a track changes - the phrases follow it, a phrase of 32 beats stays a
/// phrase of 32 beats on the corrected grid. Returns one range per phrase,
/// in the order of `phrases`.
///
/// An end that would land behind the end of the track takes the beat in
/// front of it. A phrase that would end up without length keeps the range it
/// has.
QList<Range> snapAllToBeats(const QList<PhrasePointer>& phrases,
        const BeatsPointer& pBeats,
        audio::FramePos trackEnd);

} // namespace PhraseLayout

/// Pre-align: where a deck has to be right now so that it reaches `ownTarget`
/// at the moment another deck, which is at `otherPosition`, reaches
/// `otherBoundary`.
///
/// Measured in time: the other deck needs a certain number of seconds to its
/// boundary at its current playback speed, and this deck is placed that many
/// seconds in front of its target at its own speed. Both speeds are given in
/// track frames per second of real time, i.e. sample rate times rate ratio.
///
/// Deliberately not measured in beats. Counting beats only lands on the same
/// moment if both decks play at the same tempo, and then it gives the same
/// result as this. Measuring time also works across tempos, which is what
/// makes it possible to swap into a drop from a track of a different tempo.
///
/// The result may lie in front of the start of the track. Invalid if the
/// input is, or the other deck is already past its boundary.
audio::FramePos phrasePreAlignPosition(audio::FramePos ownTarget,
        double ownFramesPerSecond,
        audio::FramePos otherPosition,
        audio::FramePos otherBoundary,
        double otherFramesPerSecond);

/// The same for two points that are to lie on top of each other, like two
/// hotcues: also if the other deck has passed its point already. Then this
/// deck is placed just as many seconds behind its own.
audio::FramePos alignedPosition(audio::FramePos ownPoint,
        double ownFramesPerSecond,
        audio::FramePos otherPosition,
        audio::FramePos otherPoint,
        double otherFramesPerSecond);

/// Lining up the phrases of two decks in time.
///
/// Everything here is measured in seconds of real time from "now": a deck at
/// `position` that plays `framesPerSecond` track frames per second reaches a
/// point of its track after (point - position) / framesPerSecond seconds.
/// Two points on different decks "coincide" if they are reached at the same
/// moment. This is independent of the tempos of the two tracks and of what
/// part of them is on screen.
namespace PhraseAlignment {

/// What needs to be known about a deck: its phrases, where it is and how
/// fast it plays (sample rate times rate ratio).
struct Deck {
    QList<PhrasePointer> phrases;
    audio::FramePos position;
    double framesPerSecond{0.0};

    bool isValid() const {
        return position.isValid() && framesPerSecond > 0.0;
    }
    /// Negative for points the deck has already passed.
    double secondsUntil(audio::FramePos point) const {
        return (point - position) / framesPerSecond;
    }
};

/// The start of a phrase on one deck and the end of a phrase on another deck.
struct Match {
    PhrasePointer pStartPhrase; // on the deck that is lined up ("own")
    PhrasePointer pEndPhrase;   // on the deck it is lined up against ("other")
    /// How much later than the end the start is reached. Negative: earlier.
    double offsetSeconds{0.0};

    bool isValid() const {
        return pStartPhrase && pEndPhrase;
    }
};

/// Of all phrase starts of `own` and all phrase ends of `other` that `other`
/// has not reached yet, the pair that is closest to coinciding. Looks at the
/// whole of both tracks. Invalid if there is no such pair.
Match closestStartToEnd(const Deck& own, const Deck& other);

/// Where `own` has to be for the start and the end of `match` to coincide.
audio::FramePos alignedPosition(const Deck& own, const Deck& other, const Match& match);

/// Adds to `pPhrasesOfA` and `pPhrasesOfB` every phrase that has a successor
/// on the other deck: its end falls, within `toleranceSeconds`, on the start
/// of a phrase there. Only the phrase that ends is added, not the one that
/// starts - that one is added only if it has a successor of its own. Used to
/// highlight them: a highlighted phrase says "when I end, a phrase starts on
/// another deck".
void collectCoinciding(const Deck& a,
        const Deck& b,
        double toleranceSeconds,
        QSet<const Phrase*>* pPhrasesOfA,
        QSet<const Phrase*>* pPhrasesOfB);

} // namespace PhraseAlignment

} // namespace mixxx
