#include "track/phrase.h"

#include <gtest/gtest.h>

#include <QSet>
#include <QVector>
#include <cmath>

#include "track/beats.h"
#include "track/bpm.h"

using mixxx::audio::FramePos;
namespace PhraseLayout = mixxx::PhraseLayout;

namespace {

const auto kSampleRate = mixxx::audio::SampleRate(44100);
// 120 BPM at 44.1 kHz: one beat is exactly 22050 frames.
constexpr double kBeat = 22050.0;
const FramePos kTrackEnd = FramePos(400 * kBeat);

mixxx::BeatsPointer makeBeats() {
    return mixxx::Beats::fromConstTempo(
            kSampleRate, FramePos(0), mixxx::Bpm(120.0));
}

PhrasePointer makePhrase(double startBeat, double endBeat) {
    return PhrasePointer(new Phrase(mixxx::PhraseType::Drop,
            FramePos(startBeat * kBeat),
            FramePos(endBeat * kBeat)));
}

} // namespace

TEST(PhraseTest, typeTableIsConsistent) {
    const QList<mixxx::PhraseType>& types = mixxx::allPhraseTypes();
    ASSERT_EQ(mixxx::kNumPhraseTypes, types.size());
    QSet<QString> names;
    QSet<QString> shortNames;
    for (int i = 0; i < types.size(); ++i) {
        // The stored integer of every type maps back to the same type.
        bool ok = false;
        EXPECT_EQ(types.at(i), mixxx::phraseTypeFromInt(static_cast<int>(types.at(i)), &ok));
        EXPECT_TRUE(ok);
        EXPECT_FALSE(mixxx::phraseTypeName(types.at(i)).isEmpty());
        names.insert(mixxx::phraseTypeName(types.at(i)));
        shortNames.insert(mixxx::phraseTypeShortName(types.at(i)));
    }
    // No two types share a name or an abbreviation.
    EXPECT_EQ(mixxx::kNumPhraseTypes, names.size());
    EXPECT_EQ(mixxx::kNumPhraseTypes, shortNames.size());
    // Intro and Outro share one colour, as in djay.
    EXPECT_EQ(mixxx::phraseTypeRgb(mixxx::PhraseType::Intro),
            mixxx::phraseTypeRgb(mixxx::PhraseType::Outro));

    bool ok = true;
    EXPECT_EQ(mixxx::PhraseType::Intro, mixxx::phraseTypeFromInt(999, &ok));
    EXPECT_FALSE(ok);
}

TEST(PhraseTest, lengthInBeats) {
    const mixxx::BeatsPointer pBeats = makeBeats();
    EXPECT_DOUBLE_EQ(32.0,
            mixxx::phraseLengthInBeats(pBeats, FramePos(8 * kBeat), FramePos(40 * kBeat)));
    // Both ends between two beats.
    EXPECT_NEAR(31.5,
            mixxx::phraseLengthInBeats(pBeats, FramePos(8.25 * kBeat), FramePos(39.75 * kBeat)),
            1e-6);
    // Shorter than a beat, inside one beat.
    EXPECT_NEAR(0.5,
            mixxx::phraseLengthInBeats(pBeats, FramePos(8.25 * kBeat), FramePos(8.75 * kBeat)),
            1e-6);
    EXPECT_DOUBLE_EQ(0.0,
            mixxx::phraseLengthInBeats(nullptr, FramePos(0), FramePos(kBeat)));
    EXPECT_DOUBLE_EQ(0.0,
            mixxx::phraseLengthInBeats(pBeats, FramePos(kBeat), FramePos(kBeat)));
}

TEST(PhraseTest, defaultEndIs32Beats) {
    const mixxx::BeatsPointer pBeats = makeBeats();
    EXPECT_EQ(FramePos(40 * kBeat),
            mixxx::phraseDefaultEnd(pBeats, FramePos(8 * kBeat), 1000));
    // Without a beatgrid the fallback length applies.
    EXPECT_EQ(FramePos(8 * kBeat + 1000),
            mixxx::phraseDefaultEnd(nullptr, FramePos(8 * kBeat), 1000));
}

TEST(PhraseTest, setRangeRejectsInvalidRanges) {
    const PhrasePointer pPhrase = makePhrase(0, 32);
    pPhrase->setRange(FramePos(100), FramePos(100));
    EXPECT_EQ(FramePos(0), pPhrase->getStartPosition());
    pPhrase->setRange(FramePos(200), FramePos(100));
    EXPECT_EQ(FramePos(0), pPhrase->getStartPosition());
    pPhrase->setRange(FramePos(), FramePos(100));
    EXPECT_EQ(FramePos(0), pPhrase->getStartPosition());
    pPhrase->setRange(FramePos(kBeat), FramePos(2 * kBeat));
    EXPECT_EQ(FramePos(kBeat), pPhrase->getStartPosition());
    EXPECT_EQ(FramePos(2 * kBeat), pPhrase->getEndPosition());
}

TEST(PhraseLayoutTest, phraseAtUsesHalfOpenRanges) {
    const QList<PhrasePointer> phrases{makePhrase(0, 32), makePhrase(32, 64)};
    EXPECT_EQ(phrases.at(0), PhraseLayout::phraseAt(phrases, FramePos(0)));
    EXPECT_EQ(phrases.at(0), PhraseLayout::phraseAt(phrases, FramePos(32 * kBeat - 1)));
    // The border belongs to the phrase that starts there.
    EXPECT_EQ(phrases.at(1), PhraseLayout::phraseAt(phrases, FramePos(32 * kBeat)));
    EXPECT_FALSE(PhraseLayout::phraseAt(phrases, FramePos(64 * kBeat)));
}

TEST(PhraseLayoutTest, placeNewInFreeSpace) {
    const QList<PhrasePointer> phrases{makePhrase(64, 96)};
    const auto range = PhraseLayout::placeNew(
            phrases, FramePos(0), FramePos(32 * kBeat), kTrackEnd, kBeat);
    ASSERT_TRUE(range.isValid());
    EXPECT_EQ(FramePos(0), range.start);
    EXPECT_EQ(FramePos(32 * kBeat), range.end);
}

TEST(PhraseLayoutTest, placeNewIsShortenedToTheNextPhrase) {
    const QList<PhrasePointer> phrases{makePhrase(64, 96)};
    const auto range = PhraseLayout::placeNew(
            phrases, FramePos(48 * kBeat), FramePos(80 * kBeat), kTrackEnd, kBeat);
    ASSERT_TRUE(range.isValid());
    EXPECT_EQ(FramePos(48 * kBeat), range.start);
    EXPECT_EQ(FramePos(64 * kBeat), range.end);
}

TEST(PhraseLayoutTest, placeNewIsShortenedToTheTrackEnd) {
    const auto range = PhraseLayout::placeNew(
            {}, FramePos(390 * kBeat), FramePos(422 * kBeat), kTrackEnd, kBeat);
    ASSERT_TRUE(range.isValid());
    EXPECT_EQ(kTrackEnd, range.end);
}

TEST(PhraseLayoutTest, placeNewFailsInsideAPhraseOrWithoutRoom) {
    const QList<PhrasePointer> phrases{makePhrase(64, 96)};
    // inside
    EXPECT_FALSE(PhraseLayout::placeNew(
            phrases, FramePos(70 * kBeat), FramePos(102 * kBeat), kTrackEnd, kBeat)
                         .isValid());
    // exactly on its start
    EXPECT_FALSE(PhraseLayout::placeNew(
            phrases, FramePos(64 * kBeat), FramePos(96 * kBeat), kTrackEnd, kBeat)
                         .isValid());
    // less than the minimum length in front of it
    EXPECT_FALSE(PhraseLayout::placeNew(
            phrases, FramePos(63.5 * kBeat), FramePos(95.5 * kBeat), kTrackEnd, kBeat)
                         .isValid());
    // exactly on its end is free again
    EXPECT_TRUE(PhraseLayout::placeNew(
            phrases, FramePos(96 * kBeat), FramePos(128 * kBeat), kTrackEnd, kBeat)
                        .isValid());
    // behind the track
    EXPECT_FALSE(PhraseLayout::placeNew(
            phrases, kTrackEnd, kTrackEnd + 32 * kBeat, kTrackEnd, kBeat)
                         .isValid());
    // too far in front of it
    EXPECT_FALSE(PhraseLayout::placeNew(
            phrases, FramePos(-401 * kBeat), FramePos(-369 * kBeat), kTrackEnd, kBeat)
                         .isValid());
}

TEST(PhraseLayoutTest, phrasesMayReachInFrontOfTheTrack) {
    // A track that begins in the middle of a phrase: the phrase is placed
    // 8 beats in front of the audio and is complete that way.
    QList<PhrasePointer> phrases{makePhrase(24, 56)};
    const auto placed = PhraseLayout::placeNew(
            phrases, FramePos(-8 * kBeat), FramePos(24 * kBeat), kTrackEnd, kBeat);
    ASSERT_TRUE(placed.isValid());
    EXPECT_EQ(FramePos(-8 * kBeat), placed.start);
    EXPECT_EQ(FramePos(24 * kBeat), placed.end);

    // The start of an existing phrase can be pulled in front of the track.
    phrases = {makePhrase(0, 24), makePhrase(24, 56)};
    const auto resized = PhraseLayout::resizeStart(
            phrases, *phrases.at(0), FramePos(-8 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(-8 * kBeat), resized.start);
    EXPECT_EQ(FramePos(24 * kBeat), resized.end);

    // The beatgrid continues in front of the track, so the phrase still
    // counts 32 beats and quantizing still finds a beat there.
    const mixxx::BeatsPointer pBeats = makeBeats();
    EXPECT_NEAR(32.0,
            mixxx::phraseLengthInBeats(pBeats, FramePos(-8 * kBeat), FramePos(24 * kBeat)),
            1e-6);
    EXPECT_EQ(FramePos(-8 * kBeat), pBeats->findClosestBeat(FramePos(-7.9 * kBeat)));
    EXPECT_EQ(FramePos(-8 * kBeat),
            mixxx::phraseDefaultEnd(pBeats, FramePos(-40 * kBeat), 1000));
}

TEST(PhraseLayoutTest, moveStopsAtNeighboursAndTrackEnds) {
    const QList<PhrasePointer> phrases{
            makePhrase(0, 32), makePhrase(48, 80), makePhrase(100, 132)};
    const Phrase& middle = *phrases.at(1);

    // free move inside the gap
    auto range = PhraseLayout::move(phrases, middle, FramePos(40 * kBeat), kTrackEnd);
    EXPECT_EQ(FramePos(40 * kBeat), range.start);
    EXPECT_EQ(FramePos(72 * kBeat), range.end);

    // stops at the previous phrase, keeps its length
    range = PhraseLayout::move(phrases, middle, FramePos(10 * kBeat), kTrackEnd);
    EXPECT_EQ(FramePos(32 * kBeat), range.start);
    EXPECT_EQ(FramePos(64 * kBeat), range.end);

    // stops at the next phrase, does not jump over it
    range = PhraseLayout::move(phrases, middle, FramePos(200 * kBeat), kTrackEnd);
    EXPECT_EQ(FramePos(68 * kBeat), range.start);
    EXPECT_EQ(FramePos(100 * kBeat), range.end);

    // the first phrase may be moved in front of the start of the track ...
    range = PhraseLayout::move(phrases, *phrases.at(0), FramePos(-50 * kBeat), kTrackEnd);
    EXPECT_EQ(FramePos(-50 * kBeat), range.start);
    EXPECT_EQ(FramePos(-18 * kBeat), range.end);
    // ... but not further than the track is long
    range = PhraseLayout::move(phrases, *phrases.at(0), FramePos(-900 * kBeat), kTrackEnd);
    EXPECT_EQ(PhraseLayout::earliestStart(kTrackEnd), range.start);
    EXPECT_EQ(FramePos(-400 * kBeat), range.start);

    // the last phrase stops at the end of the track
    range = PhraseLayout::move(phrases, *phrases.at(2), FramePos(900 * kBeat), kTrackEnd);
    EXPECT_EQ(kTrackEnd, range.end);
    EXPECT_EQ(FramePos(368 * kBeat), range.start);
}

TEST(PhraseLayoutTest, moveBetweenAdjoiningNeighboursKeepsThePhraseInPlace) {
    const QList<PhrasePointer> phrases{
            makePhrase(0, 32), makePhrase(32, 64), makePhrase(64, 96)};
    const auto range = PhraseLayout::move(
            phrases, *phrases.at(1), FramePos(50 * kBeat), kTrackEnd);
    EXPECT_EQ(FramePos(32 * kBeat), range.start);
    EXPECT_EQ(FramePos(64 * kBeat), range.end);
}

TEST(PhraseLayoutTest, resizeStopsAtNeighboursAndKeepsTheMinimumLength) {
    const QList<PhrasePointer> phrases{
            makePhrase(0, 32), makePhrase(48, 80), makePhrase(100, 132)};
    const Phrase& middle = *phrases.at(1);

    // start: free, stopped by the previous phrase, stopped by the minimum
    auto range = PhraseLayout::resizeStart(
            phrases, middle, FramePos(40 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(40 * kBeat), range.start);
    EXPECT_EQ(FramePos(80 * kBeat), range.end);
    range = PhraseLayout::resizeStart(
            phrases, middle, FramePos(5 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(32 * kBeat), range.start);
    range = PhraseLayout::resizeStart(
            phrases, middle, FramePos(95 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(79 * kBeat), range.start);
    EXPECT_EQ(FramePos(80 * kBeat), range.end);

    // end: free, stopped by the next phrase, stopped by the minimum
    range = PhraseLayout::resizeEnd(
            phrases, middle, FramePos(90 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(48 * kBeat), range.start);
    EXPECT_EQ(FramePos(90 * kBeat), range.end);
    range = PhraseLayout::resizeEnd(
            phrases, middle, FramePos(120 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(100 * kBeat), range.end);
    range = PhraseLayout::resizeEnd(
            phrases, middle, FramePos(10 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(FramePos(49 * kBeat), range.end);

    // the last phrase stops at the end of the track
    range = PhraseLayout::resizeEnd(
            phrases, *phrases.at(2), FramePos(900 * kBeat), kTrackEnd, kBeat);
    EXPECT_EQ(kTrackEnd, range.end);
}

TEST(PhraseLayoutTest, nextBoundaryIsTheNextStartOrEnd) {
    const QList<PhrasePointer> phrases{makePhrase(0, 32), makePhrase(48, 80)};
    // inside a phrase: its end
    EXPECT_EQ(FramePos(32 * kBeat), PhraseLayout::nextBoundary(phrases, FramePos(10 * kBeat)));
    // in a gap: the start of the next phrase
    EXPECT_EQ(FramePos(48 * kBeat), PhraseLayout::nextBoundary(phrases, FramePos(40 * kBeat)));
    // exactly on a boundary: the one after it
    EXPECT_EQ(FramePos(48 * kBeat), PhraseLayout::nextBoundary(phrases, FramePos(32 * kBeat)));
    // in front of the first phrase
    EXPECT_EQ(FramePos(0), PhraseLayout::nextBoundary(phrases, FramePos(-5 * kBeat)));
    // behind the last phrase, or without phrases
    EXPECT_FALSE(PhraseLayout::nextBoundary(phrases, FramePos(80 * kBeat)).isValid());
    EXPECT_FALSE(PhraseLayout::nextBoundary({}, FramePos(0)).isValid());
}

TEST(PhraseTest, preAlignPositionIsMeasuredInTime) {
    // The other deck needs 10 s to its boundary: 480000 frames at 48 kHz.
    // The own deck plays 8 % faster than its 44.1 kHz, so it covers
    // 10 * 44100 * 1.08 frames of its track in that time.
    const FramePos position = mixxx::phrasePreAlignPosition(
            FramePos(2000000),
            44100.0 * 1.08,
            FramePos(100000),
            FramePos(100000 + 480000),
            48000.0);
    ASSERT_TRUE(position.isValid());
    EXPECT_NEAR(2000000 - 10 * 44100.0 * 1.08, position.value(), 1e-3);

    // The same tempo on both decks: the same distance in frames, and with it
    // the same number of beats.
    const FramePos same = mixxx::phrasePreAlignPosition(
            FramePos(64 * kBeat), 44100.0, FramePos(19.5 * kBeat), FramePos(32 * kBeat), 44100.0);
    ASSERT_TRUE(same.isValid());
    EXPECT_NEAR(51.5 * kBeat, same.value(), 1e-3);

    // The target can be closer to the start of the track than the distance:
    // the result then lies in front of the track.
    const FramePos early = mixxx::phrasePreAlignPosition(
            FramePos(4 * kBeat), 44100.0, FramePos(19.5 * kBeat), FramePos(32 * kBeat), 44100.0);
    ASSERT_TRUE(early.isValid());
    EXPECT_NEAR(-8.5 * kBeat, early.value(), 1e-3);

    // Past the boundary, or nonsense speeds: no result.
    EXPECT_FALSE(mixxx::phrasePreAlignPosition(
            FramePos(2000000), 44100.0, FramePos(500), FramePos(400), 44100.0)
                         .isValid());
    EXPECT_FALSE(mixxx::phrasePreAlignPosition(
            FramePos(2000000), 0.0, FramePos(100), FramePos(400), 44100.0)
                         .isValid());
    EXPECT_FALSE(mixxx::phrasePreAlignPosition(
            FramePos(2000000), 44100.0, FramePos(100), FramePos(400), 0.0)
                         .isValid());
}

namespace {
mixxx::PhraseAlignment::Deck makeDeck(const QList<PhrasePointer>& phrases,
        double positionBeats,
        double framesPerSecond = 44100.0) {
    mixxx::PhraseAlignment::Deck deck;
    deck.phrases = phrases;
    deck.position = FramePos(positionBeats * kBeat);
    deck.framesPerSecond = framesPerSecond;
    return deck;
}
} // namespace

TEST(PhraseAlignmentTest, closestStartToEndLooksAtTheWholeTrack) {
    // The other deck is in its first phrase, 12 beats (6 s) in front of its end.
    const auto other = makeDeck({makePhrase(0, 32), makePhrase(32, 64)}, 20);
    // The own deck: its starts are 2, 34 and 130 beats away. Against the ends
    // 12 and 44 beats away, the start 2 beats away and the one 34 beats away
    // are both 10 beats early; the pair with the earlier end is found first.
    const auto own = makeDeck({makePhrase(32, 64), makePhrase(64, 96), makePhrase(160, 192)}, 30);
    const auto match = mixxx::PhraseAlignment::closestStartToEnd(own, other);
    ASSERT_TRUE(match.isValid());
    EXPECT_EQ(own.phrases.at(0), match.pStartPhrase);
    EXPECT_EQ(other.phrases.at(0), match.pEndPhrase);
    // start in 2 beats = 1 s, end in 12 beats = 6 s
    EXPECT_NEAR(-5.0, match.offsetSeconds, 1e-9);

    // A start far away from the play position lines up with a far end.
    const auto farOwn = makeDeck({makePhrase(140.5, 172)}, 96);
    const auto farMatch = mixxx::PhraseAlignment::closestStartToEnd(farOwn, other);
    ASSERT_TRUE(farMatch.isValid());
    // own start in 44.5 beats; other ends in 12 and 44 beats
    EXPECT_EQ(other.phrases.at(1), farMatch.pEndPhrase);
    EXPECT_NEAR(0.25, farMatch.offsetSeconds, 1e-9);
}

TEST(PhraseAlignmentTest, closestStartToEndIgnoresEndsAlreadyPassed) {
    const auto other = makeDeck({makePhrase(0, 32)}, 40);
    const auto own = makeDeck({makePhrase(0, 32)}, 0);
    EXPECT_FALSE(mixxx::PhraseAlignment::closestStartToEnd(own, other).isValid());
    // Nor with a deck that has no speed, or no phrases.
    EXPECT_FALSE(mixxx::PhraseAlignment::closestStartToEnd(
            makeDeck({makePhrase(0, 32)}, 0, 0.0), makeDeck({makePhrase(0, 32)}, 0))
                         .isValid());
    EXPECT_FALSE(mixxx::PhraseAlignment::closestStartToEnd(
            makeDeck({}, 0), makeDeck({makePhrase(0, 32)}, 0))
                         .isValid());
}

TEST(PhraseAlignmentTest, alignedPositionMakesTheMatchExactAcrossTempos) {
    // The other deck plays 10 % faster, the own deck 20 % slower.
    const auto other = makeDeck({makePhrase(0, 32)}, 20, 44100.0 * 1.1);
    auto own = makeDeck({makePhrase(64, 96)}, 50, 44100.0 * 0.8);
    auto match = mixxx::PhraseAlignment::closestStartToEnd(own, other);
    ASSERT_TRUE(match.isValid());
    EXPECT_GT(std::abs(match.offsetSeconds), 0.1);

    own.position = mixxx::PhraseAlignment::alignedPosition(own, other, match);
    ASSERT_TRUE(own.position.isValid());
    match = mixxx::PhraseAlignment::closestStartToEnd(own, other);
    ASSERT_TRUE(match.isValid());
    EXPECT_NEAR(0.0, match.offsetSeconds, 1e-9);
}

TEST(PhraseAlignmentTest, collectCoincidingMarksOnlyThePhraseThatEnds) {
    // Deck a: 0-32, 32-64. Deck b is 32 beats behind in its own track, so
    // a's end 32 falls on b's start 0.
    const auto a = makeDeck({makePhrase(0, 32), makePhrase(32, 64), makePhrase(200, 232)}, 40);
    const auto b = makeDeck({makePhrase(0, 32), makePhrase(40, 50)}, 8);
    QSet<const Phrase*> ofA;
    QSet<const Phrase*> ofB;
    mixxx::PhraseAlignment::collectCoinciding(a, b, 0.015, &ofA, &ofB);
    // a: end 32 is -8 beats away; b: start 0 is -8 beats away -> a's first
    // phrase has a successor on b. b's first phrase is that successor and is
    // not marked for it.
    // a: end 64 is 24 beats away; b: start 40 is 32 beats away -> no.
    // b: end 32 is 24 beats away; a: start ... 32 is -8, 200 is 160 -> no.
    EXPECT_TRUE(ofA.contains(a.phrases.at(0).get()));
    EXPECT_FALSE(ofB.contains(b.phrases.at(0).get()));
    EXPECT_FALSE(ofA.contains(a.phrases.at(1).get()));
    EXPECT_FALSE(ofA.contains(a.phrases.at(2).get()));
    EXPECT_FALSE(ofB.contains(b.phrases.at(1).get()));

    // Slightly outside the tolerance: nothing.
    QSet<const Phrase*> noneA;
    QSet<const Phrase*> noneB;
    const auto shifted = makeDeck(b.phrases, 8.1);
    mixxx::PhraseAlignment::collectCoinciding(a, shifted, 0.015, &noneA, &noneB);
    EXPECT_TRUE(noneA.isEmpty());
    EXPECT_TRUE(noneB.isEmpty());
}

TEST(PhraseAlignmentTest, collectCoincidingMarksTheSuccessorIfItHasOneItself) {
    // a's 0-32 ends on b's start 0, and b's 0-32 in turn ends on a's start 64
    // (a is 32 beats ahead): both have a successor on the other deck.
    const auto a = makeDeck({makePhrase(0, 32), makePhrase(64, 96)}, 40);
    const auto b = makeDeck({makePhrase(0, 32)}, 8);
    QSet<const Phrase*> ofA;
    QSet<const Phrase*> ofB;
    mixxx::PhraseAlignment::collectCoinciding(a, b, 0.015, &ofA, &ofB);
    EXPECT_TRUE(ofA.contains(a.phrases.at(0).get()));
    EXPECT_TRUE(ofB.contains(b.phrases.at(0).get()));
    // a's last phrase is a successor only.
    EXPECT_FALSE(ofA.contains(a.phrases.at(1).get()));
}

TEST(PhraseTest, typeForNewPhraseFollowsTheLastTypeExceptAfterADrop) {
    // The same type again ...
    EXPECT_EQ(mixxx::PhraseType::Intro,
            mixxx::phraseTypeForNewPhrase(mixxx::PhraseType::Intro));
    EXPECT_EQ(mixxx::PhraseType::Buildup,
            mixxx::phraseTypeForNewPhrase(mixxx::PhraseType::Buildup));
    EXPECT_EQ(mixxx::PhraseType::Groove,
            mixxx::phraseTypeForNewPhrase(mixxx::PhraseType::Groove));
    // ... except after a drop, which is followed by a groove.
    EXPECT_EQ(mixxx::PhraseType::Groove,
            mixxx::phraseTypeForNewPhrase(mixxx::PhraseType::Drop));
}

// --- With a beatgrid: every edge on a beat ---

namespace {

/// 133 BPM with the first beat off zero: a beat is 19894.7368... frames, and
/// the end of the track (as nearly always) is not on a beat.
constexpr double kFirstBeat133 = 11074.0;
constexpr double kBeat133 = 44100.0 * 60.0 / 133.0;
/// 500.4 beats behind the first one.
const FramePos kTrackEnd133 = FramePos(kFirstBeat133 + 500.4 * kBeat133);

mixxx::BeatsPointer makeBeats133() {
    return mixxx::Beats::fromConstTempo(
            kSampleRate, FramePos(kFirstBeat133), mixxx::Bpm(133.0));
}

FramePos beat133(int n) {
    return makeBeats133()->findNBeatsFromPosition(FramePos(kFirstBeat133), n);
}

PhrasePointer makePhrase133(int startBeat, int endBeat) {
    return PhrasePointer(new Phrase(mixxx::PhraseType::Drop,
            beat133(startBeat),
            beat133(endBeat)));
}

/// How far `position` is from the closest beat, in frames.
double offBeat(const mixxx::BeatsPointer& pBeats, FramePos position) {
    return std::abs(pBeats->findClosestBeat(position) - position);
}

/// A grid whose tempo changes: 64 beats at 120 BPM (22050 frames each) from
/// frame 4410 on, then 140 BPM (18900 frames each).
mixxx::BeatsPointer makeBeatsWithTempoChange() {
    QVector<FramePos> positions;
    double position = 4410;
    for (int i = 0; i < 64; ++i) {
        positions.append(FramePos(position));
        position += 22050;
    }
    for (int i = 0; i < 65; ++i) {
        positions.append(FramePos(position));
        position += 18900;
    }
    return mixxx::Beats::fromBeatPositions(kSampleRate, positions);
}

/// Beat `n` of that grid.
FramePos tempoChangeBeat(int n) {
    return FramePos(n <= 64 ? 4410.0 + n * 22050.0
                            : 4410.0 + 64 * 22050.0 + (n - 64) * 18900.0);
}

} // namespace

TEST(PhraseOnBeatsTest, ANewPhraseStartsOnTheClosestBeatAndIs32BeatsLong) {
    const auto pBeats = makeBeats133();
    // Clicked a third of a beat behind beat 64, quantize or not.
    const auto range = PhraseLayout::placeNewOnBeats(
            {}, pBeats, beat133(64) + 0.33 * kBeat133, 32, kTrackEnd133);
    ASSERT_TRUE(range.isValid());
    EXPECT_NEAR(beat133(64).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(96).value(), range.end.value(), 1e-6);
    EXPECT_EQ(32, PhraseLayout::wholeBeats(pBeats, range));
}

TEST(PhraseOnBeatsTest, ANewPhraseAtTheTrackEndEndsOnTheLastBeatThatFits) {
    const auto pBeats = makeBeats133();
    // 20.4 beats of track are left behind beat 480.
    const auto range = PhraseLayout::placeNewOnBeats(
            {}, pBeats, beat133(480) + 100, 32, kTrackEnd133);
    ASSERT_TRUE(range.isValid());
    EXPECT_NEAR(beat133(480).value(), range.start.value(), 1e-6);
    // Not cut off at the end of the track, 20.4 beats long, but 20.
    EXPECT_NEAR(beat133(500).value(), range.end.value(), 1e-6);
    EXPECT_LE(range.end, kTrackEnd133);
    // Behind that phrase, in the 0.4 beats that are left of the track,
    // there is no room for another one.
    const QList<PhrasePointer> phrases{makePhrase133(480, 500)};
    EXPECT_FALSE(PhraseLayout::placeNewOnBeats(
            phrases, pBeats, beat133(500) + 100, 32, kTrackEnd133)
                         .isValid());
}

TEST(PhraseOnBeatsTest, ANewPhraseStopsAtTheNextPhraseAndFillsAGapFromItsFirstBeat) {
    const auto pBeats = makeBeats133();
    const QList<PhrasePointer> phrases{makePhrase133(0, 32), makePhrase133(48, 80)};
    // In the gap of 16 beats, clicked closest to beat 32 (the end of the
    // first phrase): starts there, ends at the next phrase.
    auto range = PhraseLayout::placeNewOnBeats(
            phrases, pBeats, beat133(32) + 0.2 * kBeat133, 32, kTrackEnd133);
    ASSERT_TRUE(range.isValid());
    EXPECT_NEAR(beat133(32).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(48).value(), range.end.value(), 1e-6);
    // Clicked in the last beat of the gap, closest to the start of the next
    // phrase: the phrase takes that last beat.
    range = PhraseLayout::placeNewOnBeats(
            phrases, pBeats, beat133(48) - 0.2 * kBeat133, 32, kTrackEnd133);
    ASSERT_TRUE(range.isValid());
    EXPECT_NEAR(beat133(47).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(48).value(), range.end.value(), 1e-6);
    // Inside a phrase: nothing.
    EXPECT_FALSE(PhraseLayout::placeNewOnBeats(
            phrases, pBeats, beat133(60), 32, kTrackEnd133)
                         .isValid());
}

TEST(PhraseOnBeatsTest, NeighboursThatAreOffTheBeatsLimitInWholeBeats) {
    const auto pBeats = makeBeats133();
    // Phrases from before the grid was corrected: 368 frames beside it.
    const PhrasePointer pBefore(new Phrase(
            mixxx::PhraseType::Drop, beat133(0) + 368, beat133(32) + 368));
    const PhrasePointer pBehind(new Phrase(
            mixxx::PhraseType::Drop, beat133(64) + 368, beat133(96) + 368));
    const auto range = PhraseLayout::placeNewOnBeats(
            {pBefore, pBehind}, pBeats, beat133(40), 32, kTrackEnd133);
    ASSERT_TRUE(range.isValid());
    // It does not start on the off-beat end of its neighbour but on the
    // first beat behind it.
    EXPECT_NEAR(beat133(40).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(64).value(), range.end.value(), 1e-6);
    EXPECT_LT(offBeat(pBeats, range.start), 1e-6);
    EXPECT_LT(offBeat(pBeats, range.end), 1e-6);
}

TEST(PhraseOnBeatsTest, MovingKeepsTheNumberOfBeatsAndStopsOnBeats) {
    const auto pBeats = makeBeats133();
    const QList<PhrasePointer> phrases{
            makePhrase133(0, 32), makePhrase133(48, 80), makePhrase133(100, 132)};
    const Phrase& middle = *phrases.at(1);
    // Anywhere between two beats goes to the closest one.
    auto range = PhraseLayout::moveOnBeats(
            phrases, pBeats, middle, beat133(40) + 0.4 * kBeat133, kTrackEnd133);
    EXPECT_NEAR(beat133(40).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(72).value(), range.end.value(), 1e-6);
    // Stops at the neighbours.
    range = PhraseLayout::moveOnBeats(phrases, pBeats, middle, beat133(10), kTrackEnd133);
    EXPECT_NEAR(beat133(32).value(), range.start.value(), 1e-6);
    range = PhraseLayout::moveOnBeats(phrases, pBeats, middle, beat133(200), kTrackEnd133);
    EXPECT_NEAR(beat133(100).value(), range.end.value(), 1e-6);
    EXPECT_EQ(32, PhraseLayout::wholeBeats(pBeats, range));
    // The last phrase stops with its end on the last beat of the track.
    range = PhraseLayout::moveOnBeats(
            phrases, pBeats, *phrases.at(2), beat133(490), kTrackEnd133);
    EXPECT_NEAR(beat133(500).value(), range.end.value(), 1e-6);
    EXPECT_NEAR(beat133(468).value(), range.start.value(), 1e-6);
}

TEST(PhraseOnBeatsTest, MovingAPhraseOfOddLengthMakesItWholeBeats) {
    // What came about on "Nogge - Be Gone": cut off at the end of the track,
    // 30.9 beats. Moved, it becomes 31 beats on the beats.
    const auto pBeats = makeBeats133();
    const PhrasePointer pOdd(new Phrase(mixxx::PhraseType::Trim,
            beat133(100),
            beat133(100) + 30.9 * kBeat133));
    const auto range = PhraseLayout::moveOnBeats(
            {pOdd}, pBeats, *pOdd, beat133(200) + 300, kTrackEnd133);
    EXPECT_NEAR(beat133(200).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(231).value(), range.end.value(), 1e-6);
}

TEST(PhraseOnBeatsTest, ResizingPutsTheEdgeOnABeatAndKeepsOneBeat) {
    const auto pBeats = makeBeats133();
    const QList<PhrasePointer> phrases{
            makePhrase133(0, 32), makePhrase133(48, 80), makePhrase133(100, 132)};
    const Phrase& middle = *phrases.at(1);

    auto range = PhraseLayout::resizeEndOnBeats(
            phrases, pBeats, middle, beat133(90) - 0.3 * kBeat133, kTrackEnd133);
    EXPECT_NEAR(beat133(48).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(90).value(), range.end.value(), 1e-6);
    // Stops at the next phrase, keeps at least one beat.
    range = PhraseLayout::resizeEndOnBeats(
            phrases, pBeats, middle, beat133(120), kTrackEnd133);
    EXPECT_NEAR(beat133(100).value(), range.end.value(), 1e-6);
    range = PhraseLayout::resizeEndOnBeats(
            phrases, pBeats, middle, beat133(10), kTrackEnd133);
    EXPECT_NEAR(beat133(49).value(), range.end.value(), 1e-6);

    range = PhraseLayout::resizeStartOnBeats(
            phrases, pBeats, middle, beat133(40) + 0.3 * kBeat133, kTrackEnd133);
    EXPECT_NEAR(beat133(40).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(80).value(), range.end.value(), 1e-6);
    range = PhraseLayout::resizeStartOnBeats(
            phrases, pBeats, middle, beat133(5), kTrackEnd133);
    EXPECT_NEAR(beat133(32).value(), range.start.value(), 1e-6);
    range = PhraseLayout::resizeStartOnBeats(
            phrases, pBeats, middle, beat133(95), kTrackEnd133);
    EXPECT_NEAR(beat133(79).value(), range.start.value(), 1e-6);

    // The end of the last phrase stops on the last beat of the track.
    range = PhraseLayout::resizeEndOnBeats(
            phrases, pBeats, *phrases.at(2), beat133(900), kTrackEnd133);
    EXPECT_NEAR(beat133(500).value(), range.end.value(), 1e-6);
}

TEST(PhraseOnBeatsTest, APhraseMayStillStartInFrontOfTheTrack) {
    const auto pBeats = makeBeats133();
    const auto range = PhraseLayout::placeNewOnBeats(
            {}, pBeats, beat133(-8) + 200, 32, kTrackEnd133);
    ASSERT_TRUE(range.isValid());
    EXPECT_NEAR(beat133(-8).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(beat133(24).value(), range.end.value(), 1e-6);
}

// With a tempo that changes inside the track a beat is not always the same
// number of frames. A phrase is a number of beats all the same.
TEST(PhraseOnBeatsTest, WithAChangingTempoAPhraseIsStillAWholeNumberOfBeats) {
    const auto pBeats = makeBeatsWithTempoChange();
    ASSERT_TRUE(pBeats);
    ASSERT_FALSE(pBeats->hasConstantTempo());
    const FramePos trackEnd = tempoChangeBeat(200) + 5000;

    // 32 beats from beat 48 on: 16 slow ones and 16 fast ones.
    const auto range = PhraseLayout::placeNewOnBeats(
            {}, pBeats, tempoChangeBeat(48) + 3000, 32, trackEnd);
    ASSERT_TRUE(range.isValid());
    EXPECT_NEAR(tempoChangeBeat(48).value(), range.start.value(), 1e-6);
    EXPECT_NEAR(tempoChangeBeat(80).value(), range.end.value(), 1e-6);
    EXPECT_EQ(32, PhraseLayout::wholeBeats(pBeats, range));

    // Moved into the fast part it is shorter in frames, but still 32 beats.
    const PhrasePointer pPhrase(new Phrase(mixxx::PhraseType::Drop, range.start, range.end));
    const auto moved = PhraseLayout::moveOnBeats(
            {pPhrase}, pBeats, *pPhrase, tempoChangeBeat(100) + 2000, trackEnd);
    EXPECT_NEAR(tempoChangeBeat(100).value(), moved.start.value(), 1e-6);
    EXPECT_NEAR(tempoChangeBeat(132).value(), moved.end.value(), 1e-6);
    EXPECT_LT(moved.end - moved.start, range.end - range.start);
    EXPECT_EQ(32, PhraseLayout::wholeBeats(pBeats, moved));

    // Resizing counts in the beats that are there.
    const auto resized = PhraseLayout::resizeEndOnBeats(
            {pPhrase}, pBeats, *pPhrase, tempoChangeBeat(70) + 9000, trackEnd);
    EXPECT_NEAR(tempoChangeBeat(70).value(), resized.end.value(), 1e-6);
    EXPECT_EQ(22, PhraseLayout::wholeBeats(pBeats, resized));
}

TEST(PhraseOnBeatsTest, SnapAllPutsEveryEdgeOnTheClosestBeat) {
    const auto pBeats = makeBeats133();
    // 27 phrases 368 frames beside the grid, as on "Nero".
    const QList<PhrasePointer> phrases{
            PhrasePointer(new Phrase(mixxx::PhraseType::Intro,
                    beat133(0) + 368,
                    beat133(32) + 368)),
            PhrasePointer(new Phrase(mixxx::PhraseType::Drop,
                    beat133(32) + 368,
                    beat133(64) + 368)),
            // Cut off at the end of the track, 20.4 beats.
            PhrasePointer(new Phrase(mixxx::PhraseType::Trim,
                    beat133(480) + 368,
                    kTrackEnd133)),
    };
    const auto ranges = PhraseLayout::snapAllToBeats(phrases, pBeats, kTrackEnd133);
    ASSERT_EQ(3, ranges.size());
    EXPECT_NEAR(beat133(0).value(), ranges.at(0).start.value(), 1e-6);
    EXPECT_NEAR(beat133(32).value(), ranges.at(0).end.value(), 1e-6);
    // Phrases that touched still touch.
    EXPECT_EQ(ranges.at(0).end, ranges.at(1).start);
    EXPECT_NEAR(beat133(64).value(), ranges.at(1).end.value(), 1e-6);
    // The end stays inside the track: beat 500, not beat 501 (if that were
    // the closest) and not the end of the track.
    EXPECT_NEAR(beat133(480).value(), ranges.at(2).start.value(), 1e-6);
    EXPECT_NEAR(beat133(500).value(), ranges.at(2).end.value(), 1e-6);
}

TEST(PhraseOnBeatsTest, SnapAllKeepsAnEndInsideTheTrack) {
    const auto pBeats = makeBeats133();
    // A track that ends at beat 500.7, and a phrase that ends at beat 500.6:
    // the closest beat would be 501, which lies behind the end of the track.
    const FramePos trackEnd = beat133(500) + 0.7 * kBeat133;
    const FramePos end = beat133(500) + 0.6 * kBeat133;
    const QList<PhrasePointer> phrases{
            PhrasePointer(new Phrase(mixxx::PhraseType::Trim, beat133(480), end))};
    const auto ranges = PhraseLayout::snapAllToBeats(phrases, pBeats, trackEnd);
    EXPECT_NEAR(beat133(500).value(), ranges.at(0).end.value(), 1e-6);
}
