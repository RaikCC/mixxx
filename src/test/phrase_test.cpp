#include "track/phrase.h"

#include <gtest/gtest.h>

#include <QSet>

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
