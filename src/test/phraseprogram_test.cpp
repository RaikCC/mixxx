#include "engine/phraseprogram.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>
#include <cmath>
#include <memory>
#include <vector>

#include "control/controlobject.h"
#include "engine/enginebuffer.h"
#include "test/signalpathtest.h"
#include "track/beats.h"
#include "track/bpm.h"
#include "track/track.h"

using mixxx::audio::FramePos;

namespace {
constexpr int kDeck1 = 0;
constexpr int kDeck2 = 1;

constexpr int kTrackSampleRate = 44100;
constexpr int kTrackSeconds = 60;
/// The test track is a sawtooth with this period in frames (a prime), so
/// the value of a sample tells where in the track it comes from, at least
/// within a period.
constexpr int kSawPeriod = 4999;

/// The sample of the test track at a frame, as the 16 bit value in the file.
qint16 trackSample(qint64 frame) {
    const double phase = static_cast<double>(frame % kSawPeriod) / kSawPeriod;
    return static_cast<qint16>(std::lround((phase - 0.5) * 32767.0));
}

/// The same as the engine gets it.
double trackValue(qint64 frame) {
    return trackSample(frame) / 32768.0;
}

void writeLe(QByteArray* pData, quint32 value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        pData->append(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}

/// Writes the test track: 16 bit stereo, both channels the same.
bool writeTestTrack(const QString& path) {
    const quint32 frames = kTrackSeconds * kTrackSampleRate;
    const quint32 dataBytes = frames * 4;
    QByteArray data;
    data.reserve(static_cast<int>(dataBytes) + 44);
    data.append("RIFF");
    writeLe(&data, 36 + dataBytes, 4);
    data.append("WAVEfmt ");
    writeLe(&data, 16, 4);
    writeLe(&data, 1, 2); // PCM
    writeLe(&data, 2, 2); // channels
    writeLe(&data, kTrackSampleRate, 4);
    writeLe(&data, kTrackSampleRate * 4, 4);
    writeLe(&data, 4, 2);
    writeLe(&data, 16, 2);
    data.append("data");
    writeLe(&data, dataBytes, 4);
    for (quint32 frame = 0; frame < frames; ++frame) {
        const auto sample = static_cast<quint16>(trackSample(frame));
        writeLe(&data, sample, 2);
        writeLe(&data, sample, 2);
    }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
} // namespace

/// Programmed jumps between phrases (PhraseProgram), run on the real engine
/// with a real track: the jumps are carried out by the code that reads the
/// audio, which the mocked engine of other tests does not have. The steps are
/// given as positions here; the GUI side that derives them from phrases is
/// tested in phraseprogramsteps_test.cpp.
class PhraseProgramTest : public BaseSignalPathTest {
  protected:
    static void SetUpTestSuite() {
        s_pTrackDir = std::make_unique<QTemporaryDir>();
        ASSERT_TRUE(s_pTrackDir->isValid());
        ASSERT_TRUE(writeTestTrack(trackPath()));
    }

    static void TearDownTestSuite() {
        s_pTrackDir.reset();
    }

    static QString trackPath() {
        return s_pTrackDir->filePath(QStringLiteral("sawtooth.wav"));
    }

    void SetUp() override {
        PhraseProgram::instance().resetForTest();
        BaseSignalPathTest::SetUp();
        m_pTrack1 = Track::newTemporary(trackPath());
        m_pTrack2 = Track::newTemporary(trackPath());
        loadTrack(m_pMixerDeck1, m_pTrack1);
        loadTrack(m_pMixerDeck2, m_pTrack2);
        m_sampleRate = kTrackSampleRate;
        ASSERT_DOUBLE_EQ(m_sampleRate,
                ControlObject::get(ConfigKey(QStringLiteral("[App]"),
                        QStringLiteral("samplerate"))));
        ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 0.0);
        ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 0.0);
        ProcessBuffer();
        // The steps the freshly loaded tracks made the engine drop.
        drainEvents();
    }

    void TearDown() override {
        BaseSignalPathTest::TearDown();
        PhraseProgram::instance().resetForTest();
    }

    void drainEvents() {
        PhraseProgram::Event event;
        while (PhraseProgram::instance().takeEvent(&event)) {
        }
    }

    /// Frames for a time in seconds of the track.
    double frames(double seconds) const {
        return seconds * m_sampleRate;
    }

    /// How far in front of an end the tests put a deck to let it play over
    /// that end. More than half a second: a deck that a jump put closer has
    /// not "played" the phrase, see LandingInFrontOfAnEndByAJumpDoesNotFire.
    double runUp() const {
        return frames(0.7);
    }

    /// Gives the thread that reads the audio time to fetch what the engine
    /// has asked for. The engine never waits for it: what has not been read
    /// yet is played as silence.
    void settle() {
        ProcessBuffer();
        QTest::qSleep(40);
    }

    void seek(EngineDeck* pChannel, double position) {
        pChannel->getEngineBuffer()->queueNewPlaypos(
                FramePos(position), EngineBuffer::SEEK_EXACT);
        ProcessBuffer();
    }

    double position(EngineDeck* pChannel) {
        return pChannel->getEngineBuffer()->getExactPlayPos().value();
    }

    bool isPlaying(const QString& group) {
        return ControlObject::get(ConfigKey(group, "play")) > 0.0;
    }

    void play(const QString& group) {
        ControlObject::set(ConfigKey(group, "play"), 1.0);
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

    // --- looking at the audio ---

    /// Processes `buffers` buffers slowly enough for the reading thread to
    /// keep up and appends the left channel of the main output to m_audio.
    void record(int buffers) {
        for (int i = 0; i < buffers; ++i) {
            QTest::qSleep(2);
            ProcessBuffer();
            const auto main = m_pEngineMixer->getMainBuffer();
            for (int sample = 0; sample < kProcessBufferSize; sample += 2) {
                m_audio.push_back(main[sample]);
            }
        }
    }

    /// The factor between the samples of the track and the main output,
    /// measured on m_audio[from, to), which plays the track from
    /// `trackFrameAtFrom` at normal speed.
    double measureGain(int from, int to, qint64 trackFrameAtFrom) const {
        double sumOutput = 0.0;
        double sumTrack = 0.0;
        for (int i = from; i < to; ++i) {
            const double expected = trackValue(trackFrameAtFrom + (i - from));
            sumOutput += m_audio[i] * expected;
            sumTrack += expected * expected;
        }
        return sumOutput / sumTrack;
    }

    /// The largest deviation of m_audio[from, to) from the track played from
    /// `trackFrameAtFrom` at normal speed with `gain`.
    double deviation(int from, int to, qint64 trackFrameAtFrom, double gain) const {
        double worst = 0.0;
        for (int i = from; i < to; ++i) {
            const double expected = gain * trackValue(trackFrameAtFrom + (i - from));
            worst = std::max(worst, std::abs(m_audio[i] - expected));
        }
        return worst;
    }

    double loudest(int from, int to) const {
        double worst = 0.0;
        for (int i = from; i < to; ++i) {
            worst = std::max(worst, std::abs(static_cast<double>(m_audio[i])));
        }
        return worst;
    }

    /// Where in m_audio[from, to) the sawtooth falls back from its highest
    /// to its lowest value: the place of the steepest drop. A time stretcher
    /// does not reproduce the samples, but it keeps this edge.
    int steepestDrop(int from, int to) const {
        int best = from;
        double bestDrop = 0.0;
        for (int i = from + 16; i < to - 16; ++i) {
            const double drop = m_audio[i - 16] - m_audio[i + 16];
            if (drop > bestDrop) {
                bestDrop = drop;
                best = i;
            }
        }
        return best;
    }

    /// The first sample of m_audio[from, to) louder than `level`, or -1.
    int firstLouderThan(int from, int to, double level) const {
        for (int i = from; i < to; ++i) {
            if (std::abs(static_cast<double>(m_audio[i])) > level) {
                return i;
            }
        }
        return -1;
    }

    void useKeylock(const QString& group) {
        ControlObject::set(ConfigKey(QStringLiteral("[App]"), QStringLiteral("keylock_engine")),
                static_cast<double>(
                        EngineBuffer::isKeylockEngineAvailable(
                                EngineBuffer::KeylockEngine::RubberBandFiner)
                                ? EngineBuffer::KeylockEngine::RubberBandFiner
                                : EngineBuffer::KeylockEngine::RubberBandFaster));
        ControlObject::set(ConfigKey(group, "keylock"), 1.0);
        ProcessBuffer();
    }

    static std::unique_ptr<QTemporaryDir> s_pTrackDir;
    TrackPointer m_pTrack1;
    TrackPointer m_pTrack2;
    double m_sampleRate{};
    quint32 m_lastId{0};
    std::vector<CSAMPLE> m_audio;
};

std::unique_ptr<QTemporaryDir> PhraseProgramTest::s_pTrackDir;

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

TEST_F(PhraseProgramTest, NothingFiresWhileALoopIsActive) {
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
