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
    // outside the track
    EXPECT_FALSE(PhraseLayout::placeNew(
            phrases, kTrackEnd, kTrackEnd + 32 * kBeat, kTrackEnd, kBeat)
                         .isValid());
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

    // the first phrase stops at the start of the track
    range = PhraseLayout::move(phrases, *phrases.at(0), FramePos(-50 * kBeat), kTrackEnd);
    EXPECT_EQ(FramePos(0), range.start);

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
