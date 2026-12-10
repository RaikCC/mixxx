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

TEST_F(PhraseProgramStepsTest, TheFirstStepIsNotArmedWhileItsDeckLoops) {
    EXPECT_FALSE(steps().isFirstArmed());
    steps().add(m_sGroup1, m_pTrack1, m_pA, m_sGroup2, m_pTrack2, m_pX);
    EXPECT_TRUE(steps().isFirstArmed());
    m_pChannel1->getEngineBuffer()->setLoop(
            FramePos(frames(29.0)), FramePos(frames(31.0)), true);
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
    EXPECT_FALSE(steps().isFirstArmed());
}
