#include "waveform/phraseprogramsteps.h"

#include <gtest/gtest.h>

#include "control/controlobject.h"
#include "engine/enginebuffer.h"
#include "engine/phraseprogram.h"
#include "mixer/playerinfo.h"
#include "test/mockedenginebackendtest.h"
#include "track/phrase.h"

using mixxx::audio::FramePos;

/// The GUI side of the programme steps: phrases instead of positions.
class PhraseProgramStepsTest : public MockedEngineBackendTest {
  protected:
    void SetUp() override {
        PhraseProgram::instance().resetForTest();
        MockedEngineBackendTest::SetUp();
        m_sampleRate = m_pTrack1->getSampleRate().value();
        const double trackSamples = FramePos(150000000).toEngineSamplePos();
        ControlObject::set(ConfigKey(m_sGroup1, "track_samples"), trackSamples);
        ControlObject::set(ConfigKey(m_sGroup2, "track_samples"), trackSamples);
        ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 0.0);
        ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 0.0);
        // The decks of the fixture do not announce their tracks themselves.
        PlayerInfo::instance().setTrackInfo(m_sGroup1, m_pTrack1);
        PlayerInfo::instance().setTrackInfo(m_sGroup2, m_pTrack2);

        m_pA = makePhrase(28.0, 30.0);
        m_pB = makePhrase(30.0, 40.0);
        m_pTrack1->setPhrases({m_pA, m_pB});
        m_pX = makePhrase(50.0, 60.0);
        m_pY = makePhrase(60.0, 70.0);
        m_pTrack2->setPhrases({m_pX, m_pY});

        ProcessBuffer();
        steps().clear();
        ProcessBuffer();
        PhraseProgram::Event event;
        while (PhraseProgram::instance().takeEvent(&event)) {
        }
    }

    void TearDown() override {
        steps().clear();
        PlayerInfo::instance().setTrackInfo(m_sGroup1, TrackPointer());
        PlayerInfo::instance().setTrackInfo(m_sGroup2, TrackPointer());
        MockedEngineBackendTest::TearDown();
        PhraseProgram::instance().resetForTest();
    }

    static PhraseProgramSteps& steps() {
        return PhraseProgramSteps::instance();
    }

    PhrasePointer makePhrase(double startSeconds, double endSeconds) const {
        return PhrasePointer(new Phrase(mixxx::PhraseType::Drop,
                FramePos(startSeconds * m_sampleRate),
                FramePos(endSeconds * m_sampleRate)));
    }

    double frames(double seconds) const {
        return seconds * m_sampleRate;
    }

    void seek(EngineDeck* pChannel, double position) {
        pChannel->getEngineBuffer()->queueNewPlaypos(
                FramePos(position), EngineBuffer::SEEK_EXACT);
        ProcessBuffer();
    }

    double position(EngineDeck* pChannel) {
        return pChannel->getEngineBuffer()->getExactPlayPos().value();
    }

    /// Plays deck 1 from `fromSeconds` for `seconds`.
    void playDeck1(double fromSeconds, double seconds) {
        seek(m_pChannel1, frames(fromSeconds));
        ControlObject::set(ConfigKey(m_sGroup1, "play"), 1.0);
        const int buffers = static_cast<int>(frames(seconds) / (kProcessBufferSize / 2));
        for (int i = 0; i < buffers; ++i) {
            ProcessBuffer();
        }
        ControlObject::set(ConfigKey(m_sGroup1, "play"), 0.0);
        ProcessBuffer();
    }

    double m_sampleRate{};
    // Deck 1: A 28-30 s, B 30-40 s. Deck 2: X 50-60 s, Y 60-70 s.
    PhrasePointer m_pA;
    PhrasePointer m_pB;
    PhrasePointer m_pX;
    PhrasePointer m_pY;
};

TEST_F(PhraseProgramStepsTest, StepsAreNumberedInTheOrderTheyWereAdded) {
    EXPECT_TRUE(steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX));
    EXPECT_TRUE(steps().add(m_sGroup2, m_pTrack2, m_pX, m_sGroup1, m_pTrack1, m_pB));
    // The same phrase as trigger and target: plays it once more.
    EXPECT_TRUE(steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup1, m_pTrack1, m_pB));
    ASSERT_EQ(3, steps().steps().size());

    EXPECT_EQ(QList<int>({1}), steps().triggerNumbers(m_pA.get()));
    EXPECT_EQ(QList<int>({1}), steps().targetNumbers(m_pX.get()));
    EXPECT_EQ(QList<int>({2}), steps().triggerNumbers(m_pX.get()));
    EXPECT_EQ(QList<int>({2, 3}), steps().targetNumbers(m_pB.get()));
    EXPECT_EQ(QList<int>({3}), steps().triggerNumbers(m_pB.get()));
    EXPECT_TRUE(steps().triggerNumbers(m_pY.get()).isEmpty());

    ProcessBuffer();
    EXPECT_EQ(3, PhraseProgram::instance().stepCountForTest());
}

TEST_F(PhraseProgramStepsTest, AddRefusesWhatIsNotAPhraseOfADeck) {
    const PhrasePointer pStray = makePhrase(1.0, 2.0);
    EXPECT_FALSE(steps().add(m_sGroup1, m_pTrack1, pStray, m_sGroup2, m_pTrack2, m_pX));
    EXPECT_FALSE(steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, PhrasePointer()));
    EXPECT_FALSE(steps().add(QStringLiteral("[Sampler1]"),
            m_pTrack1,
            m_pA,
            m_sGroup2,
            m_pTrack2,
            m_pX));
    EXPECT_TRUE(steps().steps().isEmpty());
}

TEST_F(PhraseProgramStepsTest, RightClickRemovesTheTriggeredStepFirst) {
    // X triggers step 2 and is the target of step 1.
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup2, m_pTrack2, m_pX, m_sGroup1, m_pTrack1, m_pB);

    // The first click removes the step X triggers, whole: B loses its mark.
    EXPECT_TRUE(steps().removeOneAt(m_pX.get()));
    ASSERT_EQ(1, steps().steps().size());
    EXPECT_TRUE(steps().triggerNumbers(m_pX.get()).isEmpty());
    EXPECT_TRUE(steps().targetNumbers(m_pB.get()).isEmpty());
    EXPECT_EQ(QList<int>({1}), steps().targetNumbers(m_pX.get()));

    // The second removes the step that jumps to X, with its trigger on A.
    EXPECT_TRUE(steps().removeOneAt(m_pX.get()));
    EXPECT_TRUE(steps().steps().isEmpty());
    EXPECT_TRUE(steps().triggerNumbers(m_pA.get()).isEmpty());

    // Nothing left: no effect.
    EXPECT_FALSE(steps().removeOneAt(m_pX.get()));

    ProcessBuffer();
    EXPECT_EQ(0, PhraseProgram::instance().stepCountForTest());
}

TEST_F(PhraseProgramStepsTest, RightClickOnAPhraseThatIsOnlyATargetRemovesThatStep) {
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup2, m_pTrack2, m_pY);
    EXPECT_TRUE(steps().removeOneAt(m_pY.get()));
    ASSERT_EQ(1, steps().steps().size());
    EXPECT_EQ(m_pA, steps().steps().first().pTrigger);
    // Not part of a step.
    EXPECT_FALSE(steps().removeOneAt(m_pB.get()));
}

TEST_F(PhraseProgramStepsTest, AFiredStepIsGoneAndTheRestMovesUp) {
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup2, m_pTrack2, m_pY);
    EXPECT_EQ(QList<int>({2}), steps().triggerNumbers(m_pB.get()));

    // Deck 1 plays over the end of A.
    playDeck1(29.0, 1.3);
    ASSERT_EQ(1, steps().steps().size());
    EXPECT_EQ(QList<int>({1}), steps().triggerNumbers(m_pB.get()));
    EXPECT_EQ(QList<int>({1}), steps().targetNumbers(m_pY.get()));
    EXPECT_TRUE(steps().triggerNumbers(m_pA.get()).isEmpty());
    // Deck 2 was started at X.
    EXPECT_GT(position(m_pChannel2), frames(50.0));
    EXPECT_LT(position(m_pChannel2), frames(52.0));
}

TEST_F(PhraseProgramStepsTest, AStepFollowsAPhraseThatIsMoved) {
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    ProcessBuffer();
    // A now ends at 35 s instead of 30 s, X starts at 55 s instead of 50 s.
    m_pTrack1->setPhrases({m_pA});
    m_pA->setRange(FramePos(frames(28.0)), FramePos(frames(35.0)));
    m_pX->setRange(FramePos(frames(55.0)), FramePos(frames(60.0)));
    ASSERT_EQ(1, steps().steps().size());

    // The old end does nothing any more ...
    playDeck1(29.0, 1.3);
    EXPECT_EQ(1, steps().steps().size());
    // ... the new one fires, to the new start.
    playDeck1(34.0, 1.3);
    EXPECT_TRUE(steps().steps().isEmpty());
    EXPECT_GT(position(m_pChannel2), frames(55.0));
    EXPECT_LT(position(m_pChannel2), frames(57.0));
}

TEST_F(PhraseProgramStepsTest, DeletingAPhraseRemovesItsSteps) {
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup2, m_pTrack2, m_pY);
    m_pTrack2->setPhrases({m_pY});
    ASSERT_EQ(1, steps().steps().size());
    EXPECT_EQ(m_pB, steps().steps().first().pTrigger);
    ProcessBuffer();
    EXPECT_EQ(1, PhraseProgram::instance().stepCountForTest());
}

TEST_F(PhraseProgramStepsTest, ATrackThatLeavesItsDeckTakesItsStepsAlong) {
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup1, m_pTrack1, m_pA);
    PlayerInfo::instance().setTrackInfo(m_sGroup2, TrackPointer());
    ASSERT_EQ(1, steps().steps().size());
    EXPECT_EQ(m_pB, steps().steps().first().pTrigger);
}

TEST_F(PhraseProgramStepsTest, ClearRemovesEverything) {
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup2, m_pTrack2, m_pY);
    ProcessBuffer();
    ASSERT_EQ(2, PhraseProgram::instance().stepCountForTest());
    steps().clear();
    EXPECT_TRUE(steps().steps().isEmpty());
    ProcessBuffer();
    EXPECT_EQ(0, PhraseProgram::instance().stepCountForTest());
}

TEST_F(PhraseProgramStepsTest, TheFirstStepIsNotArmedWhileALoopHoldsItsDeck) {
    EXPECT_FALSE(steps().isFirstArmed());
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    ProcessBuffer();
    EXPECT_TRUE(steps().isFirstArmed());
    // The end of A is at 30 s, the deck is in front of it. A loop that
    // catches the deck before it gets there:
    EngineBuffer* pBuffer = m_pChannel1->getEngineBuffer();
    pBuffer->setLoop(FramePos(frames(29.0)), FramePos(frames(31.0)), true);
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
    ProcessBuffer();
    EXPECT_FALSE(steps().isFirstArmed());
    // A loop on the next phrase does not matter ...
    pBuffer->setLoop(FramePos(frames(30.0)), FramePos(frames(40.0)), true);
    ProcessBuffer();
    EXPECT_TRUE(steps().isFirstArmed());
    // ... until the deck is in it. The steps are looked at before the decks
    // are processed, so it takes a buffer to see where the seek went.
    seek(m_pChannel1, frames(32.0));
    ProcessBuffer();
    EXPECT_FALSE(steps().isFirstArmed());
    ControlObject::set(ConfigKey(m_sGroup1, "loop_enabled"), 0.0);
    ProcessBuffer();
    EXPECT_TRUE(steps().isFirstArmed());
}

// Lining two phrases up (Ctrl + click on the strip) removes the steps that
// would move one of the two decks before they have landed.
TEST_F(PhraseProgramStepsTest, AlignRemovesTheStepsThatWouldFireOnTheWay) {
    const PhrasePointer pW = makePhrase(40.0, 50.0);
    m_pTrack2->setPhrases({pW, m_pX, m_pY});

    // Deck 1 is at 25 s and plays on to the end of B (40 s); deck 2 is put
    // at 45 s and plays on to the start of Y (60 s).
    // On the way on deck 1: the end of A.
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup1, m_pTrack1, m_pB);
    // On the way on deck 2: the end of W - also if it moves the other deck.
    steps().add(m_sGroup2, m_pTrack2, pW, m_sGroup1, m_pTrack1, m_pA);
    // The end of B itself, jumping on deck 1: that is what was programmed
    // for this moment and has nothing to do with deck 2.
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup1, m_pTrack1, m_pA);
    // The end of B itself, sending deck 2 somewhere else: deck 2 has just
    // been lined up to play Y now.
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup2, m_pTrack2, m_pX);
    // The end of X is the start of Y. Jumping on deck 2: Y would not play.
    steps().add(m_sGroup2, m_pTrack2, m_pX, m_sGroup2, m_pTrack2, pW);
    // The same end, moving deck 1: stays.
    steps().add(m_sGroup2, m_pTrack2, m_pX, m_sGroup1, m_pTrack1, m_pA);
    // Behind the point: stays.
    steps().add(m_sGroup2, m_pTrack2, m_pY, m_sGroup1, m_pTrack1, m_pA);
    ASSERT_EQ(7, steps().steps().size());

    EXPECT_EQ(4,
            steps().removeForAlign(m_sGroup1,
                    m_pB.get(),
                    frames(25.0),
                    m_sGroup2,
                    m_pY.get(),
                    frames(45.0)));

    const auto& left = steps().steps();
    ASSERT_EQ(3, left.size());
    EXPECT_EQ(m_pB, left.at(0).pTrigger);
    EXPECT_EQ(m_pA, left.at(0).pTarget);
    EXPECT_EQ(m_pX, left.at(1).pTrigger);
    EXPECT_EQ(m_pA, left.at(1).pTarget);
    EXPECT_EQ(m_pY, left.at(2).pTrigger);
    // The engine has dropped the same ones.
    ProcessBuffer();
    EXPECT_EQ(3, PhraseProgram::instance().stepCountForTest());
}

// The same for two hotcues, which may sit on the edge of a phrase or not.
TEST_F(PhraseProgramStepsTest, AligningHotcuesRemovesTheStepsOnTheWay) {
    // Deck 1 is at 25 s, its hotcue is at 35 s; deck 2 is put at 45 s, its
    // hotcue is at 55 s.
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup1, m_pTrack1, m_pB);
    // The end of B lies behind the hotcue.
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup1, m_pTrack1, m_pA);
    ASSERT_EQ(2, steps().steps().size());
    EXPECT_EQ(1,
            steps().removeForAlign(m_sGroup1,
                    frames(35.0),
                    frames(25.0),
                    m_sGroup2,
                    frames(55.0),
                    frames(45.0)));
    ASSERT_EQ(1, steps().steps().size());
    EXPECT_EQ(m_pB, steps().steps().first().pTrigger);
}

TEST_F(PhraseProgramStepsTest, AligningPassedHotcuesRemovesNothing) {
    // Both decks are 3 s behind their hotcue. There is nothing on the way, not
    // even a step whose trigger is the place of the hotcue itself (the end of
    // A), nor one that is still to come (the end of B).
    const double endOfA = m_pA->getEndPosition().value();
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    steps().add(m_sGroup1, m_pTrack1, m_pB, m_sGroup2, m_pTrack2, m_pX);
    EXPECT_EQ(0,
            steps().removeForAlign(m_sGroup1,
                    endOfA,
                    endOfA + frames(3.0),
                    m_sGroup2,
                    frames(50.0),
                    frames(53.0)));
    EXPECT_EQ(2, steps().steps().size());
}

TEST_F(PhraseProgramStepsTest, AlignLeavesStepsBehindTheDecksAndOnOtherDecksAlone) {
    // Deck 1 is at 31 s, behind the end of A, heading for the end of B.
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup1, m_pTrack1, m_pB);
    // Deck 2 is put at 55 s, heading for the start of Y; the end of Y lies
    // behind that.
    steps().add(m_sGroup2, m_pTrack2, m_pY, m_sGroup2, m_pTrack2, m_pX);

    EXPECT_EQ(0,
            steps().removeForAlign(m_sGroup1,
                    m_pB.get(),
                    frames(31.0),
                    m_sGroup2,
                    m_pY.get(),
                    frames(55.0)));
    EXPECT_EQ(2, steps().steps().size());
}
