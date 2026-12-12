#include <gtest/gtest.h>

#include "engine/phraseprogram.h"
#include "test/sawtoothenginetest.h"
#include "track/beats.h"
#include "track/bpm.h"

using mixxx::audio::FramePos;
using namespace sawtoothtest;

namespace {
/// 120 BPM at 44.1 kHz: half a second.
constexpr qint64 kBeat = kTrackSampleRate / 2;
} // namespace

/// Loops whose start is moved (`loop_halve_front`, `loop_double_front`), on
/// the real engine: what matters is what is heard.
class LoopFrontCutTest : public SawtoothEngineTest {
  protected:
    void SetUp() override {
        PhraseProgram::instance().resetForTest();
        SawtoothEngineTest::SetUp();
        m_pTrack1->trySetBeats(mixxx::Beats::fromConstTempo(
                m_pTrack1->getSampleRate(),
                mixxx::audio::kStartFramePos,
                mixxx::Bpm(120.0)));
        ProcessBuffer();
    }

    void TearDown() override {
        SawtoothEngineTest::TearDown();
        PhraseProgram::instance().resetForTest();
    }

    double loopStart() {
        return ControlObject::get(ConfigKey(m_sGroup1, "loop_start_position")) / 2.0;
    }

    double loopEnd() {
        return ControlObject::get(ConfigKey(m_sGroup1, "loop_end_position")) / 2.0;
    }

    /// A loop of `beats` beats that starts at `start`; the deck stands on
    /// its start.
    void loopFrom(qint64 start, int beats) {
        seek(m_pChannel1, static_cast<double>(start));
        ControlObject::set(ConfigKey(m_sGroup1, "beatloop_size"), beats);
        ControlObject::set(ConfigKey(m_sGroup1, "beatloop_activate"), 1.0);
        ProcessBuffer();
        ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
        ASSERT_DOUBLE_EQ(static_cast<double>(start), loopStart());
        ASSERT_DOUBLE_EQ(static_cast<double>(start + beats * kBeat), loopEnd());
    }

    void halveFront() {
        ControlObject::set(ConfigKey(m_sGroup1, "loop_halve_front"), 1.0);
        ControlObject::set(ConfigKey(m_sGroup1, "loop_halve_front"), 0.0);
    }

    void doubleFront() {
        ControlObject::set(ConfigKey(m_sGroup1, "loop_double_front"), 1.0);
        ControlObject::set(ConfigKey(m_sGroup1, "loop_double_front"), 0.0);
    }

    /// How often deck 1 has played silence because audio was not in the
    /// read cache.
    int cacheMisses() {
        return m_pChannel1->getEngineBuffer()->cacheMissTotal();
    }

    /// The mean of the absolute values of m_audio[from, to).
    double meanLevel(int from, int to) const {
        double sum = 0.0;
        for (int i = from; i < to; ++i) {
            sum += std::abs(static_cast<double>(m_audio[i]));
        }
        return sum / (to - from);
    }

    static constexpr int kBufferFrames = 512;
};

TEST_F(LoopFrontCutTest, HalvingAndDoublingFromTheFrontKeepTheEnd) {
    ASSERT_EQ(kBufferFrames, kProcessBufferSize / 2);
    const qint64 start = 20 * kBeat;
    loopFrom(start, 8);

    halveFront();
    ProcessBuffer();
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 4 * kBeat), loopStart());
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 8 * kBeat), loopEnd());
    EXPECT_DOUBLE_EQ(4.0, ControlObject::get(ConfigKey(m_sGroup1, "beatloop_size")));

    halveFront();
    ProcessBuffer();
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 6 * kBeat), loopStart());
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 8 * kBeat), loopEnd());

    doubleFront();
    doubleFront();
    doubleFront();
    ProcessBuffer();
    EXPECT_DOUBLE_EQ(static_cast<double>(start - 8 * kBeat), loopStart());
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 8 * kBeat), loopEnd());
    EXPECT_DOUBLE_EQ(16.0, ControlObject::get(ConfigKey(m_sGroup1, "beatloop_size")));
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
}

TEST_F(LoopFrontCutTest, TheOrdinaryHalvingStillKeepsTheStart) {
    const qint64 start = 20 * kBeat;
    loopFrom(start, 8);
    ControlObject::set(ConfigKey(m_sGroup1, "loop_halve"), 1.0);
    ProcessBuffer();
    EXPECT_DOUBLE_EQ(static_cast<double>(start), loopStart());
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 4 * kBeat), loopEnd());
}

TEST_F(LoopFrontCutTest, AStandingDeckInTheHalfThatIsCutOffIsMovedIntoTheLoop) {
    const qint64 start = 20 * kBeat;
    loopFrom(start, 8);
    seek(m_pChannel1, static_cast<double>(start + kBeat + 100));
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));

    halveFront();
    ProcessBuffer();
    ProcessBuffer();
    // Four beats on: the same place in the bar, inside what is left.
    EXPECT_NEAR(static_cast<double>(start + 5 * kBeat + 100), position(m_pChannel1), 1.0);

    // Once more: the loop is 2 beats now and starts at beat 6, the deck goes
    // on by another 2 beats.
    halveFront();
    ProcessBuffer();
    ProcessBuffer();
    EXPECT_NEAR(static_cast<double>(start + 7 * kBeat + 100), position(m_pChannel1), 1.0);
}

TEST_F(LoopFrontCutTest, ADeckInTheHalfThatStaysIsLeftAlone) {
    const qint64 start = 20 * kBeat;
    loopFrom(start, 8);
    seek(m_pChannel1, static_cast<double>(start + 5 * kBeat + 100));

    halveFront();
    ProcessBuffer();
    ProcessBuffer();
    EXPECT_NEAR(static_cast<double>(start + 5 * kBeat + 100), position(m_pChannel1), 1.0);
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
}

// What Raik asked for: the deck is playing in the half that is cut off and
// goes on, without a gap, in the half that is left - at the same place in
// the bar. The loop is long (64 beats, 32 s), so the place it lands on lies
// 16 s ahead and is only in the read cache because the loop announces it.
TEST_F(LoopFrontCutTest, Audio_APlayingDeckGoesOnInTheLoopWithoutAGap) {
    const qint64 start = 20 * kBeat;
    loopFrom(start, 64);
    settle();
    play(m_sGroup1);
    const int buffersBefore = 60;
    record(buffersBefore);
    ASSERT_LT(position(m_pChannel1), static_cast<double>(start + 32 * kBeat));

    const int missesBefore = cacheMisses();
    halveFront();
    record(80);
    EXPECT_EQ(missesBefore, cacheMisses());

    const double gain = measureGain(4096, 16384, start + 4096);
    ASSERT_GT(gain, 0.05);
    const int cut = buffersBefore * kBufferFrames;
    // Up to the cut the deck plays the loop from its start ...
    EXPECT_LT(deviation(4096, cut, start + 4096, gain), 0.001);
    // ... and from the very next sample on what lies 32 beats further, at
    // full level: no silence, no fade.
    EXPECT_LT(deviation(cut, cut + 80 * kBufferFrames, start + 32 * kBeat + cut, gain), 0.001);
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 32 * kBeat), loopStart());
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
}

TEST_F(LoopFrontCutTest, Audio_TwoCutsInARowLandWithoutAGap) {
    const qint64 start = 20 * kBeat;
    loopFrom(start, 64);
    settle();
    play(m_sGroup1);
    const int buffersBefore = 60;
    record(buffersBefore);

    // As the encoder sends them: two steps before the next audio callback.
    const int missesBefore = cacheMisses();
    halveFront();
    halveFront();
    record(80);
    EXPECT_EQ(missesBefore, cacheMisses());

    const double gain = measureGain(4096, 16384, start + 4096);
    ASSERT_GT(gain, 0.05);
    const int cut = buffersBefore * kBufferFrames;
    // 16 beats are left, from beat 48 on; the deck was in the first one.
    EXPECT_LT(deviation(cut, cut + 80 * kBufferFrames, start + 48 * kBeat + cut, gain), 0.001);
    EXPECT_DOUBLE_EQ(static_cast<double>(start + 48 * kBeat), loopStart());
}

// With keylock (Rubberband) the samples cannot be compared: the stretcher
// does not reproduce them, and at the place of the cut, where the sawtooth
// changes its phase, the level swings by some 10 to 15 % for a few thousand
// samples. That is the stretcher, not the cut: the cut from the end that
// Mixxx has always had measures the same (1.11 and 0.90 of the level before
// in the two stretches behind the cut, here 0.87 and 1.16; 2026-12-12).
//
// So this asks the engine directly whether it had to play silence for audio
// that was not in the read cache, and checks the level only roughly.
TEST_F(LoopFrontCutTest, AudioWithKeylock_APlayingDeckGoesOnInTheLoopWithoutAGap) {
    useKeylock(m_sGroup1);
    const qint64 start = 20 * kBeat;
    loopFrom(start, 64);
    settle();
    play(m_sGroup1);
    const int buffersBefore = 80;
    record(buffersBefore);
    const double before = position(m_pChannel1);
    const int missesBefore = cacheMisses();

    halveFront();
    const int buffersAfter = 80;
    record(buffersAfter);

    EXPECT_EQ(missesBefore, cacheMisses());
    // The deck is 32 beats further on than it would be without the cut.
    EXPECT_NEAR(before + buffersAfter * kBufferFrames + 32 * kBeat,
            position(m_pChannel1),
            64.0);
    // No stretch of a little more than one period of the sawtooth dips
    // further than the stretcher makes it.
    const int cut = buffersBefore * kBufferFrames;
    const int window = 10 * kBufferFrames;
    ASSERT_GT(window, kSawPeriod);
    const double level = meanLevel(cut - 2 * window, cut);
    ASSERT_GT(level, 0.01);
    for (int from = cut; from + window <= cut + buffersAfter * kBufferFrames;
            from += window / 2) {
        EXPECT_GT(meanLevel(from, from + window) / level, 0.85)
                << "a gap within " << (from - cut) << " samples behind the cut";
    }
}

// A beat length that is not a whole number of frames: where the deck goes
// is worked out with rounding errors. A deck that stands exactly on the
// start of the loop is a whole number of new loop lengths in front of the
// new start; it has to land on that start, not one loop length behind it.
TEST_F(LoopFrontCutTest, ADeckOnTheStartOfTheLoopLandsOnTheNewStartAtAnyTempo) {
    for (const double bpm : {128.0, 133.0, 174.3, 99.97}) {
        ControlObject::set(ConfigKey(m_sGroup1, "reloop_toggle"), 0.0);
        if (ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")) > 0.0) {
            ControlObject::set(ConfigKey(m_sGroup1, "reloop_toggle"), 1.0);
            ProcessBuffer();
        }
        m_pTrack1->trySetBeats(mixxx::Beats::fromConstTempo(
                m_pTrack1->getSampleRate(),
                FramePos(1234),
                mixxx::Bpm(bpm)));
        ProcessBuffer();
        const mixxx::BeatsPointer pBeats = m_pTrack1->getBeats();
        const FramePos start = pBeats->findNBeatsFromPosition(FramePos(1234), 20);
        seek(m_pChannel1, start.value());
        ControlObject::set(ConfigKey(m_sGroup1, "beatloop_size"), 16);
        ControlObject::set(ConfigKey(m_sGroup1, "beatloop_activate"), 1.0);
        ProcessBuffer();
        ControlObject::set(ConfigKey(m_sGroup1, "beatloop_activate"), 0.0);
        ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "loop_enabled")));
        // A few callbacks with the deck standing on the start: the places
        // the cut would land on are worked out for the reader meanwhile.
        for (int i = 0; i < 5; ++i) {
            ProcessBuffer();
        }
        for (int cuts = 0; cuts < 4; ++cuts) {
            halveFront();
            ProcessBuffer();
            ProcessBuffer();
            EXPECT_NEAR(loopStart(), position(m_pChannel1), 0.01)
                    << bpm << " BPM, cut " << (cuts + 1);
            EXPECT_LT(position(m_pChannel1), loopEnd());
        }
    }
}
