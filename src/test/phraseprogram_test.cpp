#include "engine/phraseprogram.h"

#include <gtest/gtest.h>

#include "test/sawtoothenginetest.h"
#include "track/beats.h"
#include "track/bpm.h"

using mixxx::audio::FramePos;
using namespace sawtoothtest;

namespace {
constexpr int kDeck1 = 0;
constexpr int kDeck2 = 1;
} // namespace

/// Programmed jumps between phrases (PhraseProgram), run on the real engine
/// with a real track: the jumps are carried out by the code that reads the
/// audio, which the mocked engine of other tests does not have. The steps are
/// given as positions here; the GUI side that derives them from phrases is
/// tested in phraseprogramsteps_test.cpp.
class PhraseProgramTest : public SawtoothEngineTest {
  protected:
    void SetUp() override {
        PhraseProgram::instance().resetForTest();
        SawtoothEngineTest::SetUp();
        // The steps the freshly loaded tracks made the engine drop.
        drainEvents();
    }

    void TearDown() override {
        SawtoothEngineTest::TearDown();
        PhraseProgram::instance().resetForTest();
    }

    void drainEvents() {
        PhraseProgram::Event event;
        while (PhraseProgram::instance().takeEvent(&event)) {
        }
    }

    /// How far in front of an end the tests put a deck to let it play over
    /// that end. More than half a second: a deck that a jump put closer has
    /// not "played" the phrase, see LandingInFrontOfAnEndByAJumpDoesNotFire.
    double runUp() const {
        return frames(0.7);
    }


    quint32 addStep(int triggerDeck, double triggerEnd, int targetDeck, double targetStart) {
        PhraseProgram::Step step;
        step.id = ++m_lastId;
        step.triggerDeck = triggerDeck;
        step.triggerEnd = triggerEnd;
        step.targetDeck = targetDeck;
        step.targetStart = targetStart;
        EXPECT_TRUE(PhraseProgram::instance().addStep(step));
        // The engine takes it over at the next callback.
        ProcessBuffer();
        return step.id;
    }

    int stepCount() {
        return PhraseProgram::instance().stepCountForTest();
    }

    /// Processes buffers until deck 1 has passed `point`, at most `maxSeconds`
    /// of them.
    void playDeck1Past(double point, double maxSeconds = 3.0) {
        const int maxBuffers = static_cast<int>(
                maxSeconds * m_sampleRate / (kProcessBufferSize / 2));
        for (int i = 0; i < maxBuffers && position(m_pChannel1) < point; ++i) {
            ProcessBuffer();
        }
        ASSERT_GE(position(m_pChannel1), point);
    }

    /// For tests that try several things in a row: stops both decks, switches
    /// their loops off and puts deck 1 to `position`.
    void startOver(double position) {
        for (const QString& group : {m_sGroup1, m_sGroup2}) {
            ControlObject::set(ConfigKey(group, "play"), 0.0);
            ControlObject::set(ConfigKey(group, "loop_enabled"), 0.0);
        }
        ProcessBuffer();
        seek(m_pChannel1, position);
    }

    void setLoop(EngineDeck* pChannel, double start, double end) {
        pChannel->getEngineBuffer()->setLoop(FramePos(start), FramePos(end), true);
        ASSERT_TRUE(isLooping(pChannel->getGroup()));
    }

    bool isLooping(const QString& group) {
        return ControlObject::get(ConfigKey(group, "loop_enabled")) > 0.0;
    }

    /// Plays for a time and remembers how long that was in whole buffers.
    void playSeconds(double seconds) {
        const double bufferSeconds = kProcessBufferSize / 2 / m_sampleRate;
        const int buffers = static_cast<int>(seconds / bufferSeconds);
        for (int i = 0; i < buffers; ++i) {
            ProcessBuffer();
        }
        m_playedSeconds = buffers * bufferSeconds;
    }

    double playedSeconds() const {
        return m_playedSeconds;
    }

    double m_playedSeconds{0.0};
    quint32 m_lastId{0};
};


TEST_F(PhraseProgramTest, ProgrammingChangesNothing) {
    seek(m_pChannel1, frames(1.0));
    seek(m_pChannel2, frames(2.0));
    addStep(kDeck1, frames(30.0), kDeck2, frames(40.0));
    ProcessBuffer();
    ProcessBuffer();
    EXPECT_EQ(1, stepCount());
    EXPECT_NEAR(frames(1.0), position(m_pChannel1), 1.0);
    EXPECT_NEAR(frames(2.0), position(m_pChannel2), 1.0);
    EXPECT_FALSE(isPlaying(m_sGroup1));
    EXPECT_FALSE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, TheOtherDeckStartsAndReachesItsPhraseAtTheSameMoment) {
    // Deck 1 plays 10 % faster, deck 2 will play 20 % slower: at different
    // speeds on purpose.
    ControlObject::set(ConfigKey(m_sGroup1, "rate_ratio"), 1.1);
    ControlObject::set(ConfigKey(m_sGroup2, "rate_ratio"), 0.8);
    const double end = frames(30.0);
    const double start = frames(40.0);
    seek(m_pChannel1, end - runUp());
    seek(m_pChannel2, frames(5.0));
    addStep(kDeck1, end, kDeck2, start);
    play(m_sGroup1);

    // Until the step fires deck 2 stays where it is.
    int buffers = 0;
    while (stepCount() > 0 && buffers < 200) {
        EXPECT_FALSE(isPlaying(m_sGroup2));
        ProcessBuffer();
        ++buffers;
    }
    ASSERT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
    // Deck 1 just keeps playing.
    EXPECT_TRUE(isPlaying(m_sGroup1));

    // It fired before the end was reached, and from then on both decks are
    // the same time away from their points.
    ASSERT_LT(position(m_pChannel1), end);
    const auto secondsLeft1 = [&]() {
        return (end - position(m_pChannel1)) / (m_sampleRate * 1.1);
    };
    const auto secondsLeft2 = [&]() {
        return (start - position(m_pChannel2)) / (m_sampleRate * 0.8);
    };
    // One frame of the track is 23 microseconds.
    EXPECT_NEAR(secondsLeft1(), secondsLeft2(), 0.00005);
    while (position(m_pChannel1) < end) {
        ProcessBuffer();
        EXPECT_NEAR(secondsLeft1(), secondsLeft2(), 0.00005);
    }
    EXPECT_GE(position(m_pChannel2), start);

    PhraseProgram::Event event;
    ASSERT_TRUE(PhraseProgram::instance().takeEvent(&event));
    EXPECT_EQ(PhraseProgram::EventType::Fired, event.type);
    EXPECT_EQ(m_lastId, event.id);
}

TEST_F(PhraseProgramTest, TheStartIsReachedAFullBufferAfterTheJump) {
    // The buffer in which a deck is moved and started fades it in; the
    // phrase itself must begin after that.
    const double end = frames(30.0);
    const double start = frames(40.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck2, start);
    play(m_sGroup1);
    while (stepCount() > 0) {
        ProcessBuffer();
    }
    // Deck 2 has just been processed for the first time since the jump and
    // is not at the start yet, but less than a buffer away from it.
    const double bufferFrames = kProcessBufferSize / 2;
    EXPECT_LE(position(m_pChannel2), start + 1.0);
    EXPECT_GT(position(m_pChannel2), start - bufferFrames - 1.0);
}

TEST_F(PhraseProgramTest, APlayingTargetDeckJumps) {
    const double end = frames(30.0);
    const double start = frames(40.0);
    seek(m_pChannel1, end - runUp());
    seek(m_pChannel2, frames(10.0));
    addStep(kDeck1, end, kDeck2, start);
    play(m_sGroup1);
    play(m_sGroup2);
    playDeck1Past(end);
    // The engine notices at the next callback that the jump has been taken.
    ProcessBuffer();
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
    // Deck 2 passed its start together with deck 1 passing its end.
    EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0);
}

TEST_F(PhraseProgramTest, SameDeckSamePhraseRepeatsItOnce) {
    const double start = frames(20.0);
    const double end = frames(22.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck1, start);
    play(m_sGroup1);
    // Plays into the phrase again instead of leaving it ...
    for (int i = 0; i < 90; ++i) {
        ProcessBuffer();
    }
    EXPECT_EQ(0, stepCount());
    EXPECT_GT(position(m_pChannel1), start);
    EXPECT_LT(position(m_pChannel1), end);
    // ... and the second time it plays on.
    playDeck1Past(end + frames(0.2));
}

TEST_F(PhraseProgramTest, TheJumpOnTheSameDeckKeepsTheTime) {
    // The deck jumps exactly at the end: what it had played beyond the end
    // without the jump, it has played beyond the start with it.
    const double start = frames(20.0);
    const double end = frames(22.0);
    const double from = end - runUp();
    seek(m_pChannel1, from);
    addStep(kDeck1, end, kDeck1, start);
    settle();
    play(m_sGroup1);
    const double bufferFrames = kProcessBufferSize / 2;
    for (int buffers = 1; buffers <= 80; ++buffers) {
        ProcessBuffer();
        const double unjumped = from + buffers * bufferFrames;
        const double expected = unjumped < end ? unjumped : start + (unjumped - end);
        ASSERT_NEAR(expected, position(m_pChannel1), 2.0) << "after " << buffers << " buffers";
    }
    EXPECT_EQ(0, stepCount());
}

// --- what is heard ---
// The test track is a sawtooth, so every sample of the output can be checked
// against the place of the track it has to come from.

TEST_F(PhraseProgramTest, Audio_TheJumpOnTheSameDeckIsSeamless) {
    const qint64 start = 20 * kTrackSampleRate;
    const qint64 end = 22 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    seek(m_pChannel1, static_cast<double>(end - lead));
    addStep(kDeck1, static_cast<double>(end), kDeck1, static_cast<double>(start));
    settle();
    play(m_sGroup1);
    record(100);
    ASSERT_EQ(0, stepCount());

    // Sample `lead` of the recording is the first one behind the end.
    const double gain = measureGain(4096, 16384, end - lead + 4096);
    ASSERT_GT(gain, 0.05);
    // Up to shortly in front of the end the deck plays what leads up to it.
    // The last buffer before the jump is a crossfade, as at the end of a loop.
    const int fade = kProcessBufferSize / 2;
    EXPECT_LT(deviation(4096, lead - fade, end - lead + 4096, gain), 0.001);
    // From the very sample of the end on it plays the target, at full level.
    EXPECT_LT(deviation(lead, lead + 16384, start, gain), 0.001);
    // And nothing in between is silent.
    EXPECT_GT(loudest(lead - fade, lead), 0.1 * gain);
}

TEST_F(PhraseProgramTest, Audio_APlayingTargetDeckJumpsAtTheSample) {
    // Deck 1 only triggers and is turned down; deck 2 is heard.
    const qint64 end = 30 * kTrackSampleRate;
    const qint64 start = 40 * kTrackSampleRate;
    const qint64 deck2From = 10 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    ControlObject::set(ConfigKey(m_sGroup1, "volume"), 0.0);
    seek(m_pChannel1, static_cast<double>(end - lead));
    seek(m_pChannel2, static_cast<double>(deck2From));
    addStep(kDeck1, static_cast<double>(end), kDeck2, static_cast<double>(start));
    settle();
    play(m_sGroup1);
    play(m_sGroup2);
    record(100);
    ASSERT_EQ(0, stepCount());

    const double gain = measureGain(4096, 16384, deck2From + 4096);
    ASSERT_GT(gain, 0.05);
    const int fade = kProcessBufferSize / 2;
    // Deck 2 plays on undisturbed until deck 1 is about to reach its end ...
    EXPECT_LT(deviation(4096, lead - fade, deck2From + 4096, gain), 0.001);
    // ... and plays the target from the very sample at which deck 1 reaches
    // it: `lead` samples after both were started.
    EXPECT_LT(deviation(lead, lead + 16384, start, gain), 0.001);
    EXPECT_GT(loudest(lead - fade, lead), 0.1 * gain);
}

TEST_F(PhraseProgramTest, Audio_AStandingTargetDeckIsSilentUpToItsStart) {
    const qint64 end = 30 * kTrackSampleRate;
    const qint64 start = 40 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    // For the gain: deck 2 plays a little first.
    seek(m_pChannel2, static_cast<double>(5 * kTrackSampleRate));
    settle();
    play(m_sGroup2);
    record(40);
    const double gain = measureGain(4096, 16384, 5 * kTrackSampleRate + 4096);
    ASSERT_GT(gain, 0.05);
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 0.0);
    for (int i = 0; i < 10; ++i) {
        ProcessBuffer();
    }
    m_audio.clear();

    ControlObject::set(ConfigKey(m_sGroup1, "volume"), 0.0);
    seek(m_pChannel1, static_cast<double>(end - lead));
    addStep(kDeck1, static_cast<double>(end), kDeck2, static_cast<double>(start));
    settle();
    ASSERT_FALSE(isPlaying(m_sGroup2));
    play(m_sGroup1);
    record(100);
    ASSERT_EQ(0, stepCount());
    ASSERT_TRUE(isPlaying(m_sGroup2));

    // Nothing of what lies in front of the target is heard, except for a few
    // milliseconds of fade ...
    EXPECT_LT(loudest(0, lead - 200), 0.0001);
    // ... and from the very sample at which deck 1 reaches its end the target
    // plays at full level.
    EXPECT_LT(deviation(lead, lead + 16384, start, gain), 0.001);
}

// With keylock the time stretcher sits between the track and the output. It
// does not reproduce the samples, so these tests look at the edge of the
// sawtooth instead: where it falls back, in the output, tells which place of
// the track is being heard, to a third of a millisecond.

TEST_F(PhraseProgramTest, AudioWithKeylock_TheJumpOnTheSameDeckIsOnTime) {
    const qint64 start = 20 * kTrackSampleRate;
    const qint64 end = 22 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    useKeylock(m_sGroup1);
    seek(m_pChannel1, static_cast<double>(end - lead));
    addStep(kDeck1, static_cast<double>(end), kDeck1, static_cast<double>(start));
    settle();
    play(m_sGroup1);
    record(120);
    ASSERT_EQ(0, stepCount());
    // The stretcher is really at work: the output is not the samples of the
    // track.
    ASSERT_GT(deviation(8192, 16384, end - lead + 8192, measureGain(8192, 16384, end - lead + 8192)),
            0.002);

    // The last edge in front of the end and the one before it, where they
    // are without a jump ...
    const int edgeBefore = lead - static_cast<int>(end % kSawPeriod);
    EXPECT_NEAR(edgeBefore, steepestDrop(edgeBefore - 2000, edgeBefore + 2000), 40);
    EXPECT_NEAR(edgeBefore - kSawPeriod,
            steepestDrop(edgeBefore - kSawPeriod - 2000, edgeBefore - kSawPeriod + 2000),
            40);
    // ... and the first edge of the target where it is if the target starts
    // exactly when the end is reached.
    const int edgeAfter = lead + (kSawPeriod - static_cast<int>(start % kSawPeriod));
    EXPECT_NEAR(edgeAfter, steepestDrop(edgeAfter - 2000, edgeAfter + 2000), 40);
}

TEST_F(PhraseProgramTest, AudioWithKeylock_AStandingTargetDeckStartsOnTime) {
    const qint64 end = 30 * kTrackSampleRate;
    const qint64 start = 40 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    useKeylock(m_sGroup2);
    ControlObject::set(ConfigKey(m_sGroup1, "volume"), 0.0);
    seek(m_pChannel1, static_cast<double>(end - lead));
    seek(m_pChannel2, static_cast<double>(5 * kTrackSampleRate));
    addStep(kDeck1, static_cast<double>(end), kDeck2, static_cast<double>(start));
    settle();
    ASSERT_FALSE(isPlaying(m_sGroup2));
    play(m_sGroup1);
    record(120);
    ASSERT_EQ(0, stepCount());

    // Silent up to the few milliseconds of fade in front of the target ...
    EXPECT_LT(loudest(0, lead - 200), 0.0001);
    const int onset = firstLouderThan(0, static_cast<int>(m_audio.size()), 0.01);
    EXPECT_GT(onset, lead - 200);
    EXPECT_LT(onset, lead + 40);
    // ... then the target, on time and at full level right away.
    const int edgeAfter = lead + (kSawPeriod - static_cast<int>(start % kSawPeriod));
    EXPECT_NEAR(edgeAfter, steepestDrop(edgeAfter - 2000, edgeAfter + 2000), 40);
    EXPECT_NEAR(edgeAfter + kSawPeriod,
            steepestDrop(edgeAfter + kSawPeriod - 2000, edgeAfter + kSawPeriod + 2000),
            40);
    EXPECT_GT(loudest(lead, lead + 400), 0.8 * loudest(lead + 8000, lead + 16000));
}

TEST_F(PhraseProgramTest, ATargetDeckInALoopJumpsAsWell) {
    const double end = frames(30.0);
    const double start = frames(40.0);
    seek(m_pChannel1, end - runUp());
    seek(m_pChannel2, frames(10.0));
    addStep(kDeck1, end, kDeck2, start);
    m_pChannel2->getEngineBuffer()->setLoop(
            FramePos(frames(10.0)), FramePos(frames(10.5)), true);
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup2, "loop_enabled")));
    play(m_sGroup1);
    play(m_sGroup2);
    playDeck1Past(end + frames(0.2));
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
    // Deck 2 passed its start together with deck 1 passing its end.
    EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0);
}

TEST_F(PhraseProgramTest, OnlyTheFirstStepIsArmed) {
    const double firstEnd = frames(35.0);
    const double secondEnd = frames(30.0);
    seek(m_pChannel1, secondEnd - runUp());
    addStep(kDeck1, firstEnd, kDeck2, frames(40.0));
    addStep(kDeck1, secondEnd, kDeck2, frames(48.0));
    play(m_sGroup1);
    // The end of the second step is played over: nothing happens.
    playDeck1Past(secondEnd + frames(0.3));
    EXPECT_EQ(2, stepCount());
    EXPECT_FALSE(isPlaying(m_sGroup2));

    // The first fires, and then the second is next.
    seek(m_pChannel1, firstEnd - runUp());
    playDeck1Past(firstEnd + frames(0.1));
    EXPECT_EQ(1, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
    seek(m_pChannel1, secondEnd - frames(1.0));
    playDeck1Past(secondEnd + frames(0.1));
    EXPECT_EQ(0, stepCount());
    EXPECT_GT(position(m_pChannel2), frames(48.0));
}

TEST_F(PhraseProgramTest, OnePassOverAnEndFiresOneStep) {
    const double end = frames(30.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck2, frames(40.0));
    addStep(kDeck1, end, kDeck2, frames(48.0));
    play(m_sGroup1);
    playDeck1Past(end + frames(0.5));
    EXPECT_EQ(1, stepCount());
    // The first target, not the second.
    EXPECT_LT(position(m_pChannel2), frames(44.0));

    // The second needs the end to be played over once more.
    seek(m_pChannel1, end - frames(1.0));
    playDeck1Past(end + frames(0.1));
    EXPECT_EQ(0, stepCount());
    EXPECT_GT(position(m_pChannel2), frames(48.0));
}

TEST_F(PhraseProgramTest, NothingFiresWhileTheTriggerDeckPlaysInALoop) {
    const double end = frames(30.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck2, frames(40.0));
    // A loop that reaches across the end of the phrase.
    m_pChannel1->getEngineBuffer()->setLoop(
            FramePos(end - frames(1.0)), FramePos(end + frames(1.0)), true);
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
    play(m_sGroup1);
    playDeck1Past(end + frames(0.3));
    EXPECT_EQ(1, stepCount());
    EXPECT_FALSE(isPlaying(m_sGroup2));

    // With the loop off, playing over the end fires.
    ControlObject::set(ConfigKey(m_sGroup1, "reloop_toggle"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup1, "reloop_toggle"), 0.0);
    ASSERT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
    seek(m_pChannel1, end - frames(1.0));
    playDeck1Past(end + frames(0.1));
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
}

// --- an active loop on the deck ---
// A loop keeps the deck it has caught, but it does not keep the deck from
// jumping before that. Where the jump may go is decided like for a hotcue.

TEST_F(PhraseProgramTest, ADeckInALoopDoesNotJump) {
    // The deck itself would jump: out of the loop, or to a place inside it.
    for (const double target : {frames(40.0), frames(29.5)}) {
        const double end = frames(30.0);
        startOver(end - runUp());
        const quint32 id = addStep(kDeck1, end, kDeck1, target);
        setLoop(m_pChannel1, end - frames(1.0), end + frames(1.0));
        play(m_sGroup1);
        playSeconds(2.5);
        EXPECT_EQ(1, stepCount());
        EXPECT_TRUE(isLooping(m_sGroup1));
        EXPECT_GE(position(m_pChannel1), end - frames(1.0));
        EXPECT_LE(position(m_pChannel1), end + frames(1.0));
        PhraseProgram::instance().removeStep(id);
        ProcessBuffer();
    }
}

TEST_F(PhraseProgramTest, JumpToAPlaceInFrontOfALoop) {
    const double end = frames(30.0);
    const double start = frames(20.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck1, start);
    setLoop(m_pChannel1, frames(35.0), frames(36.0));
    play(m_sGroup1);
    playSeconds(1.0);
    EXPECT_EQ(0, stepCount());
    // On time, as without a loop.
    EXPECT_NEAR(start + frames(playedSeconds()) - runUp(), position(m_pChannel1), 2.0);
    // The loop is still ahead and catches the deck when it gets there.
    EXPECT_TRUE(isLooping(m_sGroup1));
    seek(m_pChannel1, frames(34.8));
    playSeconds(2.0);
    EXPECT_GE(position(m_pChannel1), frames(35.0));
    EXPECT_LE(position(m_pChannel1), frames(36.0));
}

TEST_F(PhraseProgramTest, JumpIntoALoop) {
    // To the start of the loop and into the middle of it.
    for (const double start : {frames(40.0), frames(40.5)}) {
        const double end = frames(30.0);
        startOver(end - runUp());
        addStep(kDeck1, end, kDeck1, start);
        setLoop(m_pChannel1, frames(40.0), frames(41.0));
        play(m_sGroup1);
        playSeconds(1.0);
        EXPECT_EQ(0, stepCount());
        EXPECT_NEAR(start + frames(playedSeconds()) - runUp(), position(m_pChannel1), 2.0);
        playSeconds(2.0);
        EXPECT_TRUE(isLooping(m_sGroup1));
        EXPECT_GE(position(m_pChannel1), frames(40.0));
        EXPECT_LE(position(m_pChannel1), frames(41.0));
    }
}

TEST_F(PhraseProgramTest, JumpToAPlaceBehindALoopTurnsTheLoopOff) {
    // Well behind it, and to where it ends: a phrase that follows a looped
    // one. This is what a jump to a hotcue there does, too.
    for (const double start : {frames(40.0), frames(36.0)}) {
        setLoop(m_pChannel2, frames(35.0), frames(36.0));
        seek(m_pChannel2, frames(30.0));
        ASSERT_TRUE(isLooping(m_sGroup2));
        seek(m_pChannel2, start);
        EXPECT_FALSE(isLooping(m_sGroup2));

        const double end = frames(30.0);
        startOver(end - runUp());
        addStep(kDeck1, end, kDeck1, start);
        setLoop(m_pChannel1, frames(35.0), frames(36.0));
        play(m_sGroup1);
        playSeconds(1.0);
        EXPECT_EQ(0, stepCount());
        EXPECT_FALSE(isLooping(m_sGroup1));
        EXPECT_NEAR(start + frames(playedSeconds()) - runUp(), position(m_pChannel1), 2.0);
    }
}

TEST_F(PhraseProgramTest, ALoopThatStartsAtTheEndOfThePhrase) {
    const double end = frames(30.0);
    const double start = frames(20.0);
    // The deck comes from in front of the loop: it jumps before the loop has
    // it, and the loop stays on. The edges come from different places, so
    // they may differ by a rounding error.
    for (const double error : {0.0, -0.4, 0.4}) {
        startOver(end - runUp());
        addStep(kDeck1, end, kDeck1, start);
        setLoop(m_pChannel1, end + error, frames(30.5));
        play(m_sGroup1);
        playSeconds(1.0);
        EXPECT_EQ(0, stepCount()) << error;
        EXPECT_TRUE(isLooping(m_sGroup1)) << error;
        EXPECT_NEAR(start + frames(playedSeconds()) - runUp(), position(m_pChannel1), 2.0)
                << error;
    }
    // The deck is in the loop: it comes back to the end of the phrase with
    // every round, but it does not play over it.
    for (const double error : {0.0, -0.4, 0.4}) {
        seek(m_pChannel1, frames(30.3));
        setLoop(m_pChannel1, end + error, frames(30.5));
        const quint32 id = addStep(kDeck1, end, kDeck1, start);
        playSeconds(2.0);
        EXPECT_EQ(1, stepCount()) << error;
        EXPECT_GE(position(m_pChannel1), end - 1.0) << error;
        PhraseProgram::instance().removeStep(id);
        ProcessBuffer();
    }
}

TEST_F(PhraseProgramTest, PlayingRoundInALoopDoesNotFireTheEndOfThePhraseItRepeats) {
    // Many rounds of a loop that ends where the phrase ends, with a length
    // that is no whole number of frames and at an odd speed: the deck gets
    // to all kinds of places around the end of the loop.
    ControlObject::set(ConfigKey(m_sGroup1, "rate_ratio"), 1.037);
    const double loopStart = 1323000.3;
    const double end = loopStart + 1033.37;
    seek(m_pChannel1, loopStart);
    addStep(kDeck1, end, kDeck2, frames(40.0));
    setLoop(m_pChannel1, loopStart, end);
    play(m_sGroup1);
    for (int i = 0; i < 4000; ++i) {
        ProcessBuffer();
        ASSERT_EQ(1, stepCount()) << "after " << i << " buffers";
    }
    EXPECT_FALSE(isPlaying(m_sGroup2));
    EXPECT_TRUE(isLooping(m_sGroup1));
}

TEST_F(PhraseProgramTest, RoundingErrorsDoNotPullTheDeckIntoTheLoopItLeavesBehind) {
    // The target is where the loop ends, but a hair in front of it.
    const double end = frames(30.0);
    const double start = frames(36.0) - 0.4;
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck1, start);
    setLoop(m_pChannel1, frames(35.0), frames(36.0));
    play(m_sGroup1);
    playSeconds(1.0);
    EXPECT_EQ(0, stepCount());
    EXPECT_FALSE(isLooping(m_sGroup1));
    EXPECT_NEAR(start + frames(playedSeconds()) - runUp(), position(m_pChannel1), 2.0);
}

TEST_F(PhraseProgramTest, AnEndBehindTheLoopIsNotReached) {
    seek(m_pChannel1, frames(29.0));
    addStep(kDeck1, frames(31.0), kDeck1, frames(20.0));
    setLoop(m_pChannel1, frames(29.5), frames(30.5));
    play(m_sGroup1);
    playSeconds(4.0);
    EXPECT_EQ(1, stepCount());
    EXPECT_TRUE(isLooping(m_sGroup1));
}

TEST_F(PhraseProgramTest, ALoopTheDeckHasLeftBehind) {
    // Switched on without a jump while the deck is behind it. The deck jumps
    // back in front of it and is then caught.
    const double end = frames(30.0);
    setLoop(m_pChannel1, frames(20.5), frames(21.0));
    seek(m_pChannel1, end - runUp());
    ControlObject::set(ConfigKey(m_sGroup1, "loop_enabled"), 1.0);
    ProcessBuffer();
    ASSERT_TRUE(isLooping(m_sGroup1));
    addStep(kDeck1, end, kDeck1, frames(20.0));
    play(m_sGroup1);
    playSeconds(3.0);
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isLooping(m_sGroup1));
    EXPECT_GE(position(m_pChannel1), frames(20.5));
    EXPECT_LE(position(m_pChannel1), frames(21.0));
}

TEST_F(PhraseProgramTest, Audio_TheJumpWithALoopAheadIsSeamless) {
    // From the end of the phrase right in front of the loop to the place
    // right behind it: the two places where the loop could interfere.
    const qint64 start = 31 * kTrackSampleRate;
    const qint64 end = 30 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    seek(m_pChannel1, static_cast<double>(end - lead));
    addStep(kDeck1, static_cast<double>(end), kDeck1, static_cast<double>(start));
    setLoop(m_pChannel1, static_cast<double>(end), static_cast<double>(start));
    settle();
    play(m_sGroup1);
    record(100);
    ASSERT_EQ(0, stepCount());
    EXPECT_FALSE(isLooping(m_sGroup1));

    const double gain = measureGain(4096, 16384, end - lead + 4096);
    ASSERT_GT(gain, 0.05);
    const int fade = kProcessBufferSize / 2;
    EXPECT_LT(deviation(4096, lead - fade, end - lead + 4096, gain), 0.001);
    EXPECT_LT(deviation(lead, lead + 16384, start, gain), 0.001);
    EXPECT_GT(loudest(lead - fade, lead), 0.1 * gain);
}

TEST_F(PhraseProgramTest, AudioWithKeylock_TheJumpWithALoopAheadIsOnTime) {
    // The time stretcher reads far ahead of what is heard, so the jump is
    // decided while the deck is still well in front of the loop. The loop
    // starts at the end of the phrase; the target is where it ends.
    const qint64 start = 31 * kTrackSampleRate;
    const qint64 end = 30 * kTrackSampleRate;
    const int lead = static_cast<int>(runUp());
    useKeylock(m_sGroup1);
    seek(m_pChannel1, static_cast<double>(end - lead));
    addStep(kDeck1, static_cast<double>(end), kDeck1, static_cast<double>(start));
    setLoop(m_pChannel1, static_cast<double>(end), static_cast<double>(start));
    settle();
    play(m_sGroup1);
    record(120);
    ASSERT_EQ(0, stepCount());
    EXPECT_FALSE(isLooping(m_sGroup1));
    EXPECT_GT(position(m_pChannel1), static_cast<double>(start));

    const int edgeBefore = lead - static_cast<int>(end % kSawPeriod);
    EXPECT_NEAR(edgeBefore, steepestDrop(edgeBefore - 2000, edgeBefore + 2000), 40);
    const int edgeAfter = lead + (kSawPeriod - static_cast<int>(start % kSawPeriod));
    EXPECT_NEAR(edgeAfter, steepestDrop(edgeAfter - 2000, edgeAfter + 2000), 40);
}

TEST_F(PhraseProgramTest, WithKeylock_TheDeckStaysInALoopItJumpedInto) {
    const double end = frames(30.0);
    useKeylock(m_sGroup1);
    seek(m_pChannel1, end - runUp());
    // Twice into the looped phrase: the second step has to wait until the
    // loop is off, although the loop ends where its phrase ends.
    addStep(kDeck1, end, kDeck1, frames(40.0));
    addStep(kDeck1, frames(41.0), kDeck1, frames(20.0));
    setLoop(m_pChannel1, frames(40.0), frames(41.0));
    settle();
    play(m_sGroup1);
    playSeconds(5.0);
    EXPECT_EQ(1, stepCount());
    EXPECT_TRUE(isLooping(m_sGroup1));
    EXPECT_GE(position(m_pChannel1), frames(40.0));
    EXPECT_LE(position(m_pChannel1), frames(41.0));

    ControlObject::set(ConfigKey(m_sGroup1, "loop_enabled"), 0.0);
    playSeconds(1.5);
    EXPECT_EQ(0, stepCount());
    EXPECT_GE(position(m_pChannel1), frames(20.0));
    EXPECT_LE(position(m_pChannel1), frames(22.0));
}

TEST_F(PhraseProgramTest, ALoopAheadOnTheTriggerDeckDoesNotKeepTheOtherDeckWaiting) {
    const double end = frames(30.0);
    const double start = frames(40.0);
    // Also a loop that starts right there.
    for (const double loopStart : {frames(35.0), end}) {
        startOver(end - runUp());
        addStep(kDeck1, end, kDeck2, start);
        setLoop(m_pChannel1, loopStart, loopStart + frames(4.0));
        play(m_sGroup1);
        playDeck1Past(end + frames(0.2));
        EXPECT_EQ(0, stepCount());
        EXPECT_TRUE(isPlaying(m_sGroup2));
        EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0);
        EXPECT_TRUE(isLooping(m_sGroup1));
    }
}

TEST_F(PhraseProgramTest, ATargetDeckLeavesItsLoopForThePhraseBehindIt) {
    // The phrase starts where the loop ends. The deck is put there a moment
    // early, which is still inside the loop.
    for (const bool playing : {true, false}) {
        const double end = frames(30.0);
        const double start = frames(10.5);
        startOver(end - runUp());
        seek(m_pChannel2, frames(10.0));
        addStep(kDeck1, end, kDeck2, start);
        setLoop(m_pChannel2, frames(10.0), start);
        ControlObject::set(ConfigKey(m_sGroup2, "play"), playing ? 1.0 : 0.0);
        play(m_sGroup1);
        playDeck1Past(end + frames(0.2));
        EXPECT_EQ(0, stepCount());
        EXPECT_FALSE(isLooping(m_sGroup2)) << playing;
        EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0) << playing;
    }
}

TEST_F(PhraseProgramTest, ATargetDeckStartsItsLoopFromTheFront) {
    // To the start of the loop the deck is in or in front of. The deck is put
    // there a moment early, which is outside of the loop.
    for (const bool playing : {true, false}) {
        const double end = frames(30.0);
        const double start = frames(10.0);
        startOver(end - runUp());
        seek(m_pChannel2, frames(10.2));
        addStep(kDeck1, end, kDeck2, start);
        setLoop(m_pChannel2, start, frames(10.5));
        ControlObject::set(ConfigKey(m_sGroup2, "play"), playing ? 1.0 : 0.0);
        play(m_sGroup1);
        playDeck1Past(end + frames(0.2));
        EXPECT_EQ(0, stepCount());
        EXPECT_TRUE(isLooping(m_sGroup2)) << playing;
        EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0) << playing;
    }
}

TEST_F(PhraseProgramTest, ScratchingOverTheEndDoesNotFire) {
    const double end = frames(30.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck2, frames(40.0));
    play(m_sGroup1);
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2_enable"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2"), 1.5);
    playDeck1Past(end + frames(0.6));
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2_enable"), 0.0);
    for (int i = 0; i < 20; ++i) {
        ProcessBuffer();
    }
    EXPECT_EQ(1, stepCount());
    EXPECT_FALSE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, NudgedPlaybackFires) {
    // The rim of the jog wheel: the deck plays a little faster for a while.
    const double end = frames(30.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck2, frames(40.0));
    play(m_sGroup1);
    for (int i = 0; i < 300 && stepCount() > 0; ++i) {
        ControlObject::set(ConfigKey(m_sGroup1, "jog"), 3.0);
        ProcessBuffer();
    }
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, JumpingAcrossTheEndDoesNotFire) {
    const double end = frames(30.0);
    seek(m_pChannel1, end - frames(2.0));
    addStep(kDeck1, end, kDeck2, frames(40.0));
    play(m_sGroup1);
    ProcessBuffer();
    ProcessBuffer();
    seek(m_pChannel1, end + frames(2.0));
    for (int i = 0; i < 20; ++i) {
        ProcessBuffer();
    }
    EXPECT_EQ(1, stepCount());
    EXPECT_FALSE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, ReversePlaybackDoesNotFire) {
    const double end = frames(30.0);
    seek(m_pChannel1, end + frames(0.3));
    addStep(kDeck1, end, kDeck2, frames(40.0));
    ControlObject::set(ConfigKey(m_sGroup1, "reverse"), 1.0);
    play(m_sGroup1);
    for (int i = 0; i < 80; ++i) {
        ProcessBuffer();
    }
    ASSERT_LT(position(m_pChannel1), end);
    EXPECT_EQ(1, stepCount());
    EXPECT_FALSE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, ADeckPutRightInFrontOfTheEndByAJumpDoesNotFire) {
    const double end = frames(30.0);
    addStep(kDeck1, end, kDeck2, frames(40.0));
    seek(m_pChannel1, end - frames(0.2));
    play(m_sGroup1);
    playDeck1Past(end + frames(0.5));
    EXPECT_EQ(1, stepCount());
    EXPECT_FALSE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, StartedRightInFrontOfTheEndItStillFires) {
    // The deck is moved by hand to a place closer to the end than one buffer
    // and left standing there. Started, it has the end right in front of it:
    // the step fires at once, and the target deck is put as close in front
    // of its start.
    const double bufferFrames = kProcessBufferSize / 2;
    const double end = frames(30.0);
    const double start = frames(40.0);
    seek(m_pChannel1, end - frames(0.6));
    addStep(kDeck1, end, kDeck2, start);
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2_enable"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2"), 0.25);
    for (int i = 0; i < 2000 && end - position(m_pChannel1) > bufferFrames / 2; ++i) {
        ProcessBuffer();
    }
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2"), 0.0);
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2_enable"), 0.0);
    ProcessBuffer();
    ProcessBuffer();
    ASSERT_LT(position(m_pChannel1), end);
    ASSERT_GT(position(m_pChannel1), end - bufferFrames);
    ASSERT_EQ(1, stepCount());
    ASSERT_FALSE(isPlaying(m_sGroup2));

    play(m_sGroup1);
    for (int i = 0; i < 5; ++i) {
        ProcessBuffer();
    }
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
    EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0);
}

TEST_F(PhraseProgramTest, LandingInFrontOfAnEndByAJumpDoesNotFire) {
    // Deck 2: phrase P 38-40 s, phrase B from 40 s. Step 1 jumps deck 2 to
    // the start of B; it lands a moment in front of it, inside P, and plays
    // over the end of P. Step 2 is triggered by the end of P and must wait
    // until P has really been played.
    const double end = frames(30.0);
    const double startOfB = frames(40.0);
    seek(m_pChannel1, end - runUp());
    addStep(kDeck1, end, kDeck2, startOfB);
    addStep(kDeck2, startOfB, kDeck1, frames(55.0));
    play(m_sGroup1);
    playDeck1Past(end + frames(1.0));
    EXPECT_EQ(1, stepCount());
    EXPECT_GT(position(m_pChannel2), startOfB);
    EXPECT_LT(position(m_pChannel1), frames(50.0));

    // Played through P for real, it fires.
    seek(m_pChannel2, startOfB - frames(1.5));
    for (int i = 0; i < 200 && stepCount() > 0; ++i) {
        ProcessBuffer();
    }
    EXPECT_EQ(0, stepCount());
    EXPECT_GT(position(m_pChannel1), frames(54.5));
}

TEST_F(PhraseProgramTest, ReturningFromSlipModeInFrontOfTheEndStillFires) {
    // Slip mode in front of the end, as with a loop roll: the deck is held
    // back while the track goes on underneath. Let go shortly before the end,
    // the deck is put where the track has got to - it counts as having played
    // up to there, and playing over the end fires.
    // (The deck is held with the scratch control here: the mocked engine of
    // the tests does not wrap around in loops.)
    const double end = frames(30.0);
    seek(m_pChannel1, end - frames(2.0));
    addStep(kDeck1, end, kDeck2, frames(40.0));
    play(m_sGroup1);
    ProcessBuffer();
    ProcessBuffer();
    ControlObject::set(ConfigKey(m_sGroup1, "slip_enabled"), 1.0);
    ProcessBuffer();
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2_enable"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2"), 0.0);
    // 1.6 s later the track underneath is about 0.35 s in front of the end.
    const int buffers = static_cast<int>(frames(1.6) / (kProcessBufferSize / 2));
    for (int i = 0; i < buffers; ++i) {
        ProcessBuffer();
    }
    ASSERT_LT(position(m_pChannel1), end - frames(1.8));
    ASSERT_EQ(1, stepCount());
    ControlObject::set(ConfigKey(m_sGroup1, "scratch2_enable"), 0.0);
    ControlObject::set(ConfigKey(m_sGroup1, "slip_enabled"), 0.0);
    ProcessBuffer();
    ASSERT_GT(position(m_pChannel1), end - frames(0.5));
    ASSERT_LT(position(m_pChannel1), end);
    ASSERT_EQ(1, stepCount());

    playDeck1Past(end + frames(0.1));
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, ASmallCorrectionInFrontOfTheEndStillFires) {
    // Switching sync on or starting with quantize moves a deck by a fraction
    // of a beat to line up the beats. That is no jump.
    const double end = frames(30.0);
    seek(m_pChannel1, end - frames(1.0));
    addStep(kDeck1, end, kDeck2, frames(40.0));
    play(m_sGroup1);
    while (position(m_pChannel1) < end - frames(0.4)) {
        ProcessBuffer();
    }
    seek(m_pChannel1, position(m_pChannel1) + frames(0.1));
    ASSERT_LT(position(m_pChannel1), end - frames(0.2));
    ASSERT_EQ(1, stepCount());

    playDeck1Past(end + frames(0.1));
    EXPECT_EQ(0, stepCount());
    EXPECT_TRUE(isPlaying(m_sGroup2));
}

TEST_F(PhraseProgramTest, ATrackChangeDropsTheStepsOfTheDeck) {
    const quint32 first = addStep(kDeck1, frames(30.0), kDeck2, frames(40.0));
    const quint32 second = addStep(kDeck1, frames(40.0), kDeck1, frames(20.0));
    ProcessBuffer();
    ASSERT_EQ(2, stepCount());

    // Another track on deck 2: the step that jumps there is gone. Loading
    // takes a moment, it happens on another thread.
    m_pTrack2 = Track::newTemporary(trackPath());
    loadTrack(m_pMixerDeck2, m_pTrack2);
    for (int i = 0; i < 2000 && stepCount() > 1; ++i) {
        QTest::qSleep(1);
        ProcessBuffer();
    }
    EXPECT_EQ(1, stepCount());
    PhraseProgram::Event event;
    ASSERT_TRUE(PhraseProgram::instance().takeEvent(&event));
    EXPECT_EQ(PhraseProgram::EventType::Dropped, event.type);
    EXPECT_EQ(first, event.id);
    EXPECT_FALSE(PhraseProgram::instance().takeEvent(&event));
    Q_UNUSED(second);
}

TEST_F(PhraseProgramTest, RemoveUpdateAndClear) {
    const double end = frames(30.0);
    const quint32 first = addStep(kDeck1, frames(35.0), kDeck2, frames(40.0));
    const quint32 second = addStep(kDeck1, frames(40.0), kDeck2, frames(48.0));
    ProcessBuffer();
    ASSERT_EQ(2, stepCount());

    PhraseProgram::instance().removeStep(first);
    // The phrases of the second were moved.
    PhraseProgram::instance().updateStep(second, end, frames(55.0));
    seek(m_pChannel1, end - runUp());
    EXPECT_EQ(1, stepCount());
    play(m_sGroup1);
    playDeck1Past(end + frames(0.1));
    EXPECT_EQ(0, stepCount());
    EXPECT_GT(position(m_pChannel2), frames(54.5));

    addStep(kDeck1, frames(35.0), kDeck2, frames(40.0));
    addStep(kDeck1, frames(37.0), kDeck2, frames(40.0));
    ProcessBuffer();
    ASSERT_EQ(2, stepCount());
    PhraseProgram::instance().clear();
    ProcessBuffer();
    EXPECT_EQ(0, stepCount());
}

TEST_F(PhraseProgramTest, QuantizeDoesNotMoveTheStartedDeck) {
    // With quantize on, pressing play lines the beats of a deck up with the
    // other one. A programmed start must land exactly.
    const auto setTempo = [](const TrackPointer& pTrack, double bpm) {
        pTrack->trySetBeats(mixxx::Beats::fromConstTempo(
                pTrack->getSampleRate(), mixxx::audio::kStartFramePos, mixxx::Bpm(bpm)));
    };
    setTempo(m_pTrack1, 100.0);
    setTempo(m_pTrack2, 127.0);
    ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 1.0);
    ProcessBuffer();

    const double end = frames(30.0);
    const double start = frames(40.13);
    seek(m_pChannel1, end - runUp());
    seek(m_pChannel2, frames(5.0));
    addStep(kDeck1, end, kDeck2, start);
    play(m_sGroup1);
    playDeck1Past(end);
    ASSERT_EQ(0, stepCount());
    ASSERT_TRUE(isPlaying(m_sGroup2));
    EXPECT_NEAR(position(m_pChannel1) - end, position(m_pChannel2) - start, 2.0);
}
