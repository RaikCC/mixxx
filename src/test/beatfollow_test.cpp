#include "track/beatfollow.h"

#include <QTest>
#include <gtest/gtest.h>
#include <cmath>

#include "control/controlobject.h"
#include "engine/enginebuffer.h"
#include "test/mockedenginebackendtest.h"
#include "track/beats.h"
#include "track/bpm.h"
#include "track/cue.h"
#include "track/note.h"
#include "track/phrase.h"
#include "track/track.h"

using mixxx::audio::FramePos;
namespace BeatFollow = mixxx::BeatFollow;

namespace {

const mixxx::audio::SampleRate kSampleRate(44100);

mixxx::BeatsPointer grid(double firstBeat, double bpm) {
    return mixxx::Beats::fromConstTempo(kSampleRate, FramePos(firstBeat), mixxx::Bpm(bpm));
}

/// 133 BPM: a beat is 19894.7368... frames, not a whole number.
const double kBeat133 = 44100.0 * 60.0 / 133.0;

/// The beat `n` beats behind the first beat of `pBeats`.
FramePos beat(const mixxx::BeatsPointer& pBeats, double firstBeat, int n) {
    return pBeats->findNBeatsFromPosition(FramePos(firstBeat), n);
}

} // namespace

// What a grid correction is: the grid is moved a little.
TEST(BeatFollowTest, AMarkerOnABeatFollowsItsBeat) {
    const auto pOld = grid(11445, 133);
    const auto pNew = grid(11074, 133);
    for (const int n : {0, 1, 32, 480, 1000}) {
        const FramePos followed = BeatFollow::follow(pOld, pNew, beat(pOld, 11445, n));
        EXPECT_NEAR(beat(pNew, 11074, n).value(), followed.value(), 1e-6) << "beat " << n;
        EXPECT_TRUE(BeatFollow::isOnBeat(pNew, followed));
    }
}

TEST(BeatFollowTest, AMarkerThatWasNotOnABeatStaysWhereItIs) {
    const auto pOld = grid(11445, 133);
    const auto pNew = grid(11074, 133);
    // A main cue on the first sound, 522 frames behind a beat.
    const FramePos byEar(11967);
    EXPECT_EQ(byEar, BeatFollow::follow(pOld, pNew, byEar));
    // An invalid position stays invalid.
    EXPECT_FALSE(BeatFollow::follow(pOld, pNew, FramePos()).isValid());
}

TEST(BeatFollowTest, ASmallChangeOfTempoTakesEveryMarkerAlong) {
    // 133 -> 133.01 BPM: at beat 800 the lines have drifted apart by 1.2 ms
    // more than at beat 0, far less than a quarter of a beat.
    const auto pOld = grid(1000, 133.0);
    const auto pNew = grid(1000, 133.01);
    for (const int n : {0, 100, 800}) {
        const FramePos followed = BeatFollow::follow(pOld, pNew, beat(pOld, 1000, n));
        EXPECT_NEAR(beat(pNew, 1000, n).value(), followed.value(), 1e-6) << "beat " << n;
    }
}

TEST(BeatFollowTest, AGridThatIsReplacedLeavesTheMarkersInTheAudio) {
    const auto pOld = grid(1000, 133.0);
    // Moved by half a beat: it cannot be told which way the lines went.
    const auto pHalfBeat = grid(1000 + std::round(kBeat133 / 2), 133.0);
    const FramePos marker = beat(pOld, 1000, 64);
    EXPECT_EQ(marker, BeatFollow::follow(pOld, pHalfBeat, marker));
    // Moved by 0.3 beats: further than a quarter.
    const auto pFar = grid(1000 + std::round(0.3 * kBeat133), 133.0);
    EXPECT_EQ(marker, BeatFollow::follow(pOld, pFar, marker));
    // Half the tempo: the marker on an odd beat is between two new beats.
    const auto pHalfTempo = grid(1000, 66.5);
    const FramePos odd = beat(pOld, 1000, 65);
    EXPECT_EQ(odd, BeatFollow::follow(pOld, pHalfTempo, odd));
    // Another tempo altogether: the lines have nothing to do with each
    // other any more. Old beat 10 lies half way between two new beats and
    // stays. (A marker that happens to lie closer than a quarter of a beat
    // to one of the new lines is taken there; it was put on a line of a
    // grid that did not fit the music, so no place in the audio was meant.)
    const auto pOtherTempo = grid(1000, 140.0);
    const FramePos between = beat(pOld, 1000, 10);
    EXPECT_EQ(between, BeatFollow::follow(pOld, pOtherTempo, between));
}

TEST(BeatFollowTest, DoubleTempoKeepsEveryLine) {
    const auto pOld = grid(1000, 133.0);
    const auto pDouble = grid(1000, 266.0);
    const FramePos marker = beat(pOld, 1000, 65);
    EXPECT_NEAR(marker.value(), BeatFollow::follow(pOld, pDouble, marker).value(), 1e-6);
}

TEST(BeatFollowTest, TheEndsOfALoopFollowTogetherOrNotAtAll) {
    const auto pOld = grid(11445, 133);
    const auto pNew = grid(11074, 133);
    FramePos start = beat(pOld, 11445, 96);
    FramePos end = beat(pOld, 11445, 128);
    ASSERT_TRUE(BeatFollow::followBoth(pOld, pNew, &start, &end));
    EXPECT_NEAR(beat(pNew, 11074, 96).value(), start.value(), 1e-6);
    EXPECT_NEAR(beat(pNew, 11074, 128).value(), end.value(), 1e-6);

    // A loop with one end off the beats belongs to the audio.
    FramePos start2 = beat(pOld, 11445, 96);
    FramePos end2 = beat(pOld, 11445, 128) + 700;
    const FramePos start2Before = start2;
    const FramePos end2Before = end2;
    EXPECT_FALSE(BeatFollow::followBoth(pOld, pNew, &start2, &end2));
    EXPECT_EQ(start2Before, start2);
    EXPECT_EQ(end2Before, end2);
}

TEST(BeatFollowTest, WorksOnAGridWhoseTempoChanges) {
    // 8 beats at 120 BPM (22050 frames each), then 140 BPM (18900 frames).
    QVector<FramePos> positions;
    double position = 4410;
    for (int i = 0; i < 8; ++i) {
        positions.append(FramePos(position));
        position += 22050;
    }
    for (int i = 0; i < 9; ++i) {
        positions.append(FramePos(position));
        position += 18900;
    }
    const auto pOld = mixxx::Beats::fromBeatPositions(kSampleRate, positions);
    ASSERT_TRUE(pOld);
    const auto pNew = *pOld->tryTranslate(-300);
    // In the slow part, in the fast part and behind the last marker.
    for (const double marker : {4410.0 + 3 * 22050, 4410.0 + 8 * 22050 + 4 * 18900,
                 4410.0 + 8 * 22050 + 30 * 18900}) {
        ASSERT_TRUE(BeatFollow::isOnBeat(pOld, FramePos(marker))) << marker;
        EXPECT_NEAR(marker - 300,
                BeatFollow::follow(pOld, pNew, FramePos(marker)).value(),
                1e-6);
    }
}

// --- the whole thing on a track in a deck ---

class BeatFollowTrackTest : public MockedEngineBackendTest {
  protected:
    void SetUp() override {
        MockedEngineBackendTest::SetUp();
        ControlObject::set(ConfigKey(m_sGroup1, "track_samples"),
                FramePos(150000000).toEngineSamplePos());
        ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 0.0);
        m_sampleRate = m_pTrack1->getSampleRate();
        m_pOldBeats = mixxx::Beats::fromConstTempo(
                m_sampleRate, FramePos(11445), mixxx::Bpm(133.0));
        m_pTrack1->trySetBeats(m_pOldBeats);
        ProcessBuffer();
    }

    FramePos oldBeat(int n) const {
        return m_pOldBeats->findNBeatsFromPosition(FramePos(11445), n);
    }

    /// Where beat `n` is on the grid the track has now.
    FramePos beatNow(int n) const {
        const mixxx::BeatsPointer pBeats = m_pTrack1->getBeats();
        return pBeats->findNBeatsFromPosition(pBeats->findClosestBeat(oldBeat(0)), n);
    }

    CuePointer hotcue(int number) const {
        for (const auto& pCue : m_pTrack1->getCuePoints()) {
            if (pCue->getHotCue() == number) {
                return pCue;
            }
        }
        return {};
    }

    void translateGrid(double frames) {
        m_pTrack1->trySetBeats(*m_pTrack1->getBeats()->tryTranslate(frames));
        ProcessBuffer();
    }

    mixxx::audio::SampleRate m_sampleRate;
    mixxx::BeatsPointer m_pOldBeats;
};

TEST_F(BeatFollowTrackTest, HotcuesLoopsNotesAndPhrasesFollowACorrectedGrid) {
    // A hotcue on a beat, one placed by ear, a loop on a hotcue, the main
    // cue on the first sound, the downbeat, a note on a beat, two phrases.
    m_pTrack1->createAndAddCue(mixxx::CueType::HotCue, 0, oldBeat(32), FramePos());
    m_pTrack1->createAndAddCue(mixxx::CueType::HotCue, 1, oldBeat(64) + 5000, FramePos());
    m_pTrack1->createAndAddCue(mixxx::CueType::Loop, 2, oldBeat(96), oldBeat(128));
    m_pTrack1->setMainCuePosition(FramePos(11967));
    m_pTrack1->setDownbeatPosition(oldBeat(4));
    const NotePointer pNote(new Note(oldBeat(160), QStringLiteral("> next"), TrackId()));
    m_pTrack1->setNotes({pNote});
    const PhrasePointer pFirst(new Phrase(mixxx::PhraseType::Intro, oldBeat(0), oldBeat(32)));
    const PhrasePointer pSecond(new Phrase(mixxx::PhraseType::Drop, oldBeat(32), oldBeat(64)));
    m_pTrack1->setPhrases({pFirst, pSecond});
    ProcessBuffer();

    // What Raik did on "Nogge - Be Gone": the grid 371 frames earlier.
    translateGrid(-371);

    EXPECT_NEAR(oldBeat(32).value() - 371, hotcue(0)->getPosition().value(), 1e-6);
    // Placed by ear: stays in the audio.
    EXPECT_EQ(oldBeat(64) + 5000, hotcue(1)->getPosition());
    EXPECT_NEAR(oldBeat(96).value() - 371, hotcue(2)->getPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(128).value() - 371, hotcue(2)->getEndPosition().value(), 1e-6);
    EXPECT_EQ(FramePos(11967), m_pTrack1->getMainCuePosition());
    EXPECT_NEAR(oldBeat(4).value() - 371, m_pTrack1->getDownbeatPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(160).value() - 371, pNote->getPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(0).value() - 371, pFirst->getStartPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(32).value() - 371, pFirst->getEndPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(64).value() - 371, pSecond->getEndPosition().value(), 1e-6);
    // The phrases are still 32 beats long and touch each other.
    EXPECT_EQ(32, mixxx::PhraseLayout::wholeBeats(m_pTrack1->getBeats(),
                          {pFirst->getStartPosition(), pFirst->getEndPosition()}));
    EXPECT_EQ(pFirst->getEndPosition(), pSecond->getStartPosition());
    // The deck shows the hotcue where the track has it.
    EXPECT_NEAR(hotcue(0)->getPosition().toEngineSamplePos(),
            ControlObject::get(ConfigKey(m_sGroup1, "hotcue_1_position")),
            1e-6);
}

TEST_F(BeatFollowTrackTest, UndoPutsEverythingBack) {
    m_pTrack1->createAndAddCue(mixxx::CueType::HotCue, 0, oldBeat(32), FramePos());
    const PhrasePointer pPhrase(new Phrase(mixxx::PhraseType::Drop, oldBeat(32), oldBeat(64)));
    m_pTrack1->setPhrases({pPhrase});
    ProcessBuffer();

    // Changes in quick succession count as one for undo.
    QTest::qSleep(900);
    translateGrid(-371);
    ASSERT_NEAR(oldBeat(32).value() - 371, hotcue(0)->getPosition().value(), 1e-6);
    ASSERT_TRUE(m_pTrack1->canUndoBeatsChange());
    m_pTrack1->undoBeatsChange();
    ProcessBuffer();

    EXPECT_NEAR(oldBeat(32).value(), hotcue(0)->getPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(32).value(), pPhrase->getStartPosition().value(), 1e-6);
    EXPECT_NEAR(oldBeat(64).value(), pPhrase->getEndPosition().value(), 1e-6);
}

TEST_F(BeatFollowTrackTest, ALockedGridMovesNothing) {
    m_pTrack1->createAndAddCue(mixxx::CueType::HotCue, 0, oldBeat(32), FramePos());
    m_pTrack1->setBpmLocked(true);
    ProcessBuffer();
    translateGrid(-371);
    EXPECT_EQ(oldBeat(32), hotcue(0)->getPosition());
    EXPECT_EQ(oldBeat(0), m_pTrack1->getBeats()->findClosestBeat(oldBeat(0)));
}

TEST_F(BeatFollowTrackTest, ManySmallStepsAddUp) {
    // Holding "grid earlier" down: every step is followed.
    m_pTrack1->createAndAddCue(mixxx::CueType::HotCue, 0, oldBeat(480), FramePos());
    const PhrasePointer pPhrase(new Phrase(mixxx::PhraseType::Drop, oldBeat(448), oldBeat(480)));
    m_pTrack1->setPhrases({pPhrase});
    ProcessBuffer();
    for (int i = 0; i < 40; ++i) {
        translateGrid(-441); // 10 ms each, 0.4 s in all: more than a beat
    }
    EXPECT_NEAR(oldBeat(480).value() - 40 * 441, hotcue(0)->getPosition().value(), 1e-4);
    EXPECT_NEAR(oldBeat(448).value() - 40 * 441, pPhrase->getStartPosition().value(), 1e-4);
    EXPECT_NEAR(oldBeat(480).value() - 40 * 441, pPhrase->getEndPosition().value(), 1e-4);
}

TEST_F(BeatFollowTrackTest, TheActiveLoopFollowsAndSoDoesTheLoopSavedOnAHotcue) {
    // A saved loop that is the active one: the engine keeps its own copy of
    // the loop and writes it back to the hotcue whenever the loop changes.
    m_pTrack1->createAndAddCue(mixxx::CueType::Loop, 2, oldBeat(96), oldBeat(128));
    ProcessBuffer();
    ControlObject::set(ConfigKey(m_sGroup1, "hotcue_3_gotoandloop"), 1.0);
    ProcessBuffer();
    ControlObject::set(ConfigKey(m_sGroup1, "hotcue_3_gotoandloop"), 0.0);
    ProcessBuffer();
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
    ASSERT_DOUBLE_EQ(oldBeat(96).toEngineSamplePos(),
            ControlObject::get(ConfigKey(m_sGroup1, "loop_start_position")));

    translateGrid(-371);

    const double start = oldBeat(96).value() - 371;
    const double end = oldBeat(128).value() - 371;
    EXPECT_NEAR(start * 2,
            ControlObject::get(ConfigKey(m_sGroup1, "loop_start_position")),
            1e-5);
    EXPECT_NEAR(end * 2,
            ControlObject::get(ConfigKey(m_sGroup1, "loop_end_position")),
            1e-5);
    EXPECT_NEAR(start, hotcue(2)->getPosition().value(), 1e-6);
    EXPECT_NEAR(end, hotcue(2)->getEndPosition().value(), 1e-6);
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));

    // Halving the loop afterwards works on the corrected loop: it must not
    // bring the place on the old grid back.
    ControlObject::set(ConfigKey(m_sGroup1, "loop_halve"), 1.0);
    ProcessBuffer();
    EXPECT_NEAR(start, hotcue(2)->getPosition().value(), 1e-6);
    EXPECT_NEAR(start + 16 * kBeat133, hotcue(2)->getEndPosition().value(), 1e-4);
}
