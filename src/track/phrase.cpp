#include "track/phrase.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "moc_phrase.cpp"
#include "util/assert.h"
#include "util/compatibility/qmutex.h"

namespace mixxx {

namespace {

struct PhraseTypeInfo {
    PhraseType type;
    const char* name;
    const char* shortName;
    unsigned int rgb;
};

// The colours are djay Pro 6's defaults (Settings > Appearance > Sections),
// measured from the screenshot in Algoriddim's manual. Intro and Outro share
// one blue there, and here.
//
// Indexed by the numeric value of the type, see phraseTypeInfo().
constexpr PhraseTypeInfo kPhraseTypes[kNumPhraseTypes] = {
        {PhraseType::Intro, "Intro", "IN", 0x007AFB},
        {PhraseType::Outro, "Outro", "OUT", 0x007AFB},
        {PhraseType::Verse, "Verse", "VS", 0x009872},
        {PhraseType::PreChorus, "Pre-Chorus", "PRE", 0xC16400},
        {PhraseType::Chorus, "Chorus", "CH", 0xD1476D},
        {PhraseType::PostChorus, "Post-Chorus", "POST", 0xB457AB},
        {PhraseType::Bridge, "Bridge", "BR", 0x9569BB},
        {PhraseType::Break, "Break", "BK", 0x718294},
        {PhraseType::Instrumental, "Instrumental", "INST", 0x18A0BE},
        {PhraseType::Groove, "Groove", "GRV", 0x00A7A6},
        {PhraseType::Breakdown, "Breakdown", "BD", 0x8A805F},
        {PhraseType::Buildup, "Buildup", "BU", 0xE27D0E},
        {PhraseType::Drop, "Drop", "DR", 0x6A4DFF},
        {PhraseType::Trim, "Trim", "TR", 0x7D8086},
};

const PhraseTypeInfo& phraseTypeInfo(PhraseType type) {
    const int index = static_cast<int>(type);
    VERIFY_OR_DEBUG_ASSERT(index >= 0 && index < kNumPhraseTypes) {
        return kPhraseTypes[0];
    }
    DEBUG_ASSERT(kPhraseTypes[index].type == type);
    return kPhraseTypes[index];
}

} // namespace

const QList<PhraseType>& allPhraseTypes() {
    static const QList<PhraseType> types = []() {
        QList<PhraseType> list;
        list.reserve(kNumPhraseTypes);
        for (const auto& info : kPhraseTypes) {
            list.append(info.type);
        }
        return list;
    }();
    return types;
}

PhraseType phraseTypeFromInt(int value, bool* pOk) {
    const bool ok = value >= 0 && value < kNumPhraseTypes;
    if (pOk) {
        *pOk = ok;
    }
    return ok ? static_cast<PhraseType>(value) : PhraseType::Intro;
}

PhraseType phraseTypeForNewPhrase(PhraseType lastType) {
    return lastType == PhraseType::Drop ? PhraseType::Groove : lastType;
}

QString phraseTypeName(PhraseType type) {
    return QString::fromLatin1(phraseTypeInfo(type).name);
}

QString phraseTypeShortName(PhraseType type) {
    return QString::fromLatin1(phraseTypeInfo(type).shortName);
}

unsigned int phraseTypeRgb(PhraseType type) {
    return phraseTypeInfo(type).rgb;
}

double phraseLengthInBeats(const BeatsPointer& pBeats,
        audio::FramePos startPosition,
        audio::FramePos endPosition) {
    if (!pBeats || !startPosition.isValid() || !endPosition.isValid() ||
            endPosition <= startPosition) {
        return 0.0;
    }
    // Whole beats between the first beat at or behind each end, corrected by
    // the fraction of a beat each end lies in front of "its" beat.
    auto itStart = pBeats->iteratorFrom(startPosition);
    auto itEnd = pBeats->iteratorFrom(endPosition);
    double beats = itEnd - itStart;
    if (*itStart != startPosition) {
        const auto prev = std::prev(itStart);
        const audio::FrameDiff_t beatLength = prev.beatLengthFrames();
        if (beatLength > 0) {
            beats += (*itStart - startPosition) / beatLength;
        }
    }
    if (*itEnd != endPosition) {
        const auto prev = std::prev(itEnd);
        const audio::FrameDiff_t beatLength = prev.beatLengthFrames();
        if (beatLength > 0) {
            beats -= (*itEnd - endPosition) / beatLength;
        }
    }
    return std::max(beats, 0.0);
}

audio::FramePos phraseDefaultEnd(const BeatsPointer& pBeats,
        audio::FramePos startPosition,
        audio::FrameDiff_t fallbackLengthFrames) {
    if (!startPosition.isValid()) {
        return {};
    }
    if (pBeats) {
        const audio::FramePos end = pBeats->findNBeatsFromPosition(
                startPosition, kDefaultPhraseBeats);
        if (end.isValid() && end > startPosition) {
            return end;
        }
    }
    return startPosition + fallbackLengthFrames;
}

namespace PhraseLayout {

PhrasePointer phraseAt(const QList<PhrasePointer>& phrases,
        audio::FramePos position) {
    if (!position.isValid()) {
        return {};
    }
    for (const auto& pPhrase : phrases) {
        if (pPhrase->getStartPosition() <= position &&
                position < pPhrase->getEndPosition()) {
            return pPhrase;
        }
    }
    return {};
}

audio::FramePos nextBoundary(const QList<PhrasePointer>& phrases,
        audio::FramePos position) {
    audio::FramePos boundary;
    if (!position.isValid()) {
        return boundary;
    }
    const auto consider = [&](audio::FramePos candidate) {
        if (candidate > position && (!boundary.isValid() || candidate < boundary)) {
            boundary = candidate;
        }
    };
    for (const auto& pPhrase : phrases) {
        consider(pPhrase->getStartPosition());
        consider(pPhrase->getEndPosition());
    }
    return boundary;
}

audio::FramePos earliestStart(audio::FramePos trackEnd) {
    if (!trackEnd.isValid() || trackEnd <= audio::kStartFramePos) {
        return audio::kStartFramePos;
    }
    return audio::kStartFramePos - (trackEnd - audio::kStartFramePos);
}

Range freeSpaceAround(const QList<PhrasePointer>& phrases,
        const Phrase* pIgnore,
        Range range,
        audio::FramePos trackEnd) {
    if (!range.isValid()) {
        return {};
    }
    audio::FramePos lower = std::min(earliestStart(trackEnd), range.start);
    // A phrase that already reaches past the end of the track (e.g. after the
    // file was replaced by a shorter one) keeps the room it occupies.
    audio::FramePos upper = trackEnd.isValid() ? std::max(trackEnd, range.end) : range.end;
    for (const auto& pPhrase : phrases) {
        if (pPhrase.get() == pIgnore) {
            continue;
        }
        const audio::FramePos start = pPhrase->getStartPosition();
        const audio::FramePos end = pPhrase->getEndPosition();
        if (end <= range.start) {
            lower = std::max(lower, end);
        } else if (start >= range.end) {
            upper = std::min(upper, start);
        } else {
            return {}; // `range` is not free
        }
    }
    return Range{lower, upper};
}

Range placeNew(const QList<PhrasePointer>& phrases,
        audio::FramePos startPosition,
        audio::FramePos desiredEnd,
        audio::FramePos trackEnd,
        audio::FrameDiff_t minLengthFrames) {
    if (!startPosition.isValid() || !desiredEnd.isValid() || !trackEnd.isValid() ||
            startPosition < earliestStart(trackEnd) || startPosition >= trackEnd) {
        return {};
    }
    audio::FramePos upper = trackEnd;
    for (const auto& pPhrase : phrases) {
        const audio::FramePos start = pPhrase->getStartPosition();
        const audio::FramePos end = pPhrase->getEndPosition();
        if (end <= startPosition) {
            continue; // in front of the new phrase
        }
        if (start <= startPosition) {
            return {}; // the new phrase would start inside this one
        }
        upper = std::min(upper, start);
    }
    const audio::FramePos end = std::min(desiredEnd, upper);
    if (end - startPosition < minLengthFrames) {
        return {};
    }
    return Range{startPosition, end};
}

Range move(const QList<PhrasePointer>& phrases,
        const Phrase& phrase,
        audio::FramePos desiredStart,
        audio::FramePos trackEnd) {
    const Range current{phrase.getStartPosition(), phrase.getEndPosition()};
    const Range space = freeSpaceAround(phrases, &phrase, current, trackEnd);
    if (!desiredStart.isValid() || !space.isValid()) {
        return current;
    }
    const audio::FrameDiff_t length = current.end - current.start;
    const audio::FramePos lastStart = space.end - length;
    if (lastStart < space.start) {
        return current;
    }
    const audio::FramePos start =
            std::min(std::max(desiredStart, space.start), lastStart);
    return Range{start, start + length};
}

Range resizeStart(const QList<PhrasePointer>& phrases,
        const Phrase& phrase,
        audio::FramePos desiredStart,
        audio::FramePos trackEnd,
        audio::FrameDiff_t minLengthFrames) {
    const Range current{phrase.getStartPosition(), phrase.getEndPosition()};
    const Range space = freeSpaceAround(phrases, &phrase, current, trackEnd);
    if (!desiredStart.isValid() || !space.isValid()) {
        return current;
    }
    // Never forces a phrase that is already shorter than the minimum to grow.
    const audio::FramePos lastStart =
            std::max(current.start, current.end - minLengthFrames);
    const audio::FramePos start =
            std::min(std::max(desiredStart, space.start), lastStart);
    return Range{start, current.end};
}

Range resizeEnd(const QList<PhrasePointer>& phrases,
        const Phrase& phrase,
        audio::FramePos desiredEnd,
        audio::FramePos trackEnd,
        audio::FrameDiff_t minLengthFrames) {
    const Range current{phrase.getStartPosition(), phrase.getEndPosition()};
    const Range space = freeSpaceAround(phrases, &phrase, current, trackEnd);
    if (!desiredEnd.isValid() || !space.isValid()) {
        return current;
    }
    const audio::FramePos firstEnd =
            std::min(current.end, current.start + minLengthFrames);
    const audio::FramePos end =
            std::max(std::min(desiredEnd, space.end), firstEnd);
    return Range{current.start, end};
}

} // namespace PhraseLayout

audio::FramePos phrasePreAlignPosition(audio::FramePos ownTarget,
        double ownFramesPerSecond,
        audio::FramePos otherPosition,
        audio::FramePos otherBoundary,
        double otherFramesPerSecond) {
    if (!ownTarget.isValid() || !otherPosition.isValid() ||
            !otherBoundary.isValid() || otherBoundary <= otherPosition ||
            ownFramesPerSecond <= 0 || otherFramesPerSecond <= 0) {
        return {};
    }
    const double seconds = (otherBoundary - otherPosition) / otherFramesPerSecond;
    return ownTarget - seconds * ownFramesPerSecond;
}

namespace PhraseAlignment {

Match closestStartToEnd(const Deck& own, const Deck& other) {
    Match best;
    if (!own.isValid() || !other.isValid()) {
        return best;
    }
    double bestDistance = 0.0;
    for (const auto& pEndPhrase : other.phrases) {
        const double endSeconds = other.secondsUntil(pEndPhrase->getEndPosition());
        if (endSeconds <= 0.0) {
            continue; // already passed, nothing can be lined up with it any more
        }
        for (const auto& pStartPhrase : own.phrases) {
            const double offset =
                    own.secondsUntil(pStartPhrase->getStartPosition()) - endSeconds;
            const double distance = std::abs(offset);
            if (!best.isValid() || distance < bestDistance) {
                best.pStartPhrase = pStartPhrase;
                best.pEndPhrase = pEndPhrase;
                best.offsetSeconds = offset;
                bestDistance = distance;
            }
        }
    }
    return best;
}

audio::FramePos alignedPosition(const Deck& own, const Deck& other, const Match& match) {
    if (!own.isValid() || !other.isValid() || !match.isValid()) {
        return {};
    }
    return phrasePreAlignPosition(match.pStartPhrase->getStartPosition(),
            own.framesPerSecond,
            other.position,
            match.pEndPhrase->getEndPosition(),
            other.framesPerSecond);
}

namespace {
// Adds the pairs in which a phrase of `ends` ends where a phrase of `starts`
// starts.
void collectEndsOnStarts(const Deck& ends,
        const Deck& starts,
        double toleranceSeconds,
        QSet<const Phrase*>* pPhrasesOfEnds,
        QSet<const Phrase*>* pPhrasesOfStarts) {
    for (const auto& pEndPhrase : ends.phrases) {
        const double endSeconds = ends.secondsUntil(pEndPhrase->getEndPosition());
        for (const auto& pStartPhrase : starts.phrases) {
            const double startSeconds =
                    starts.secondsUntil(pStartPhrase->getStartPosition());
            if (std::abs(startSeconds - endSeconds) <= toleranceSeconds) {
                pPhrasesOfEnds->insert(pEndPhrase.get());
                pPhrasesOfStarts->insert(pStartPhrase.get());
            }
        }
    }
}
} // namespace

void collectCoinciding(const Deck& a,
        const Deck& b,
        double toleranceSeconds,
        QSet<const Phrase*>* pPhrasesOfA,
        QSet<const Phrase*>* pPhrasesOfB) {
    if (!a.isValid() || !b.isValid() || !pPhrasesOfA || !pPhrasesOfB) {
        return;
    }
    collectEndsOnStarts(a, b, toleranceSeconds, pPhrasesOfA, pPhrasesOfB);
    collectEndsOnStarts(b, a, toleranceSeconds, pPhrasesOfB, pPhrasesOfA);
}

} // namespace PhraseAlignment

} // namespace mixxx

//static
void PhrasePointer::deleteLater(Phrase* pPhrase) {
    if (pPhrase) {
        pPhrase->deleteLater();
    }
}

Phrase::Phrase(
        DbId id,
        mixxx::PhraseType type,
        mixxx::audio::FramePos startPosition,
        mixxx::audio::FramePos endPosition,
        mixxx::PhraseSource source)
        : m_bDirty(false), // clear flag after loading from database
          m_dbId(id),
          m_type(type),
          m_startPosition(startPosition),
          m_endPosition(endPosition),
          m_source(source) {
    DEBUG_ASSERT(m_dbId.isValid());
}

Phrase::Phrase(
        mixxx::PhraseType type,
        mixxx::audio::FramePos startPosition,
        mixxx::audio::FramePos endPosition,
        mixxx::PhraseSource source)
        : m_bDirty(true), // not yet in database, needs to be saved
          m_type(type),
          m_startPosition(startPosition),
          m_endPosition(endPosition),
          m_source(source) {
    DEBUG_ASSERT(!m_dbId.isValid());
}

bool Phrase::isDirty() const {
    const auto lock = lockMutex(&m_mutex);
    return m_bDirty;
}

void Phrase::setDirty(bool dirty) {
    const auto lock = lockMutex(&m_mutex);
    m_bDirty = dirty;
}

DbId Phrase::getId() const {
    const auto lock = lockMutex(&m_mutex);
    return m_dbId;
}

void Phrase::setId(DbId id) {
    const auto lock = lockMutex(&m_mutex);
    m_dbId = id;
    // Neither mark as dirty nor emit updated(): this is only called after
    // inserting the phrase into the database; the id is not visible elsewhere.
}

mixxx::PhraseType Phrase::getType() const {
    const auto lock = lockMutex(&m_mutex);
    return m_type;
}

void Phrase::setType(mixxx::PhraseType type) {
    auto lock = lockMutex(&m_mutex);
    if (m_type == type) {
        return;
    }
    m_type = type;
    m_bDirty = true;
    lock.unlock();
    emit updated();
}

mixxx::audio::FramePos Phrase::getStartPosition() const {
    const auto lock = lockMutex(&m_mutex);
    return m_startPosition;
}

mixxx::audio::FramePos Phrase::getEndPosition() const {
    const auto lock = lockMutex(&m_mutex);
    return m_endPosition;
}

void Phrase::setRange(mixxx::audio::FramePos startPosition,
        mixxx::audio::FramePos endPosition) {
    if (!startPosition.isValid() || !endPosition.isValid() ||
            startPosition >= endPosition) {
        return;
    }
    auto lock = lockMutex(&m_mutex);
    if (m_startPosition == startPosition && m_endPosition == endPosition) {
        return;
    }
    m_startPosition = startPosition;
    m_endPosition = endPosition;
    m_bDirty = true;
    lock.unlock();
    emit updated();
}

mixxx::PhraseSource Phrase::getSource() const {
    const auto lock = lockMutex(&m_mutex);
    return m_source;
}
