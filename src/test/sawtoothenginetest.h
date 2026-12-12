#pragma once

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
#include "track/track.h"

/// A fixture for tests that have to look at the audio the real engine puts
/// out: jumps that are carried out by the code that reads the audio (loop
/// wraps, programmed jumps), the read cache, starting and stopping. The
/// mocked engine of most other tests has none of that.
///
/// Both decks are loaded with the same generated track, a sawtooth whose
/// period is a prime number of frames. So every sample of the output can be
/// checked against the place of the track it has to come from, at least
/// within a period.
namespace sawtoothtest {

inline constexpr int kTrackSampleRate = 44100;
inline constexpr int kTrackSeconds = 60;
/// The test track is a sawtooth with this period in frames (a prime), so
/// the value of a sample tells where in the track it comes from, at least
/// within a period.
inline constexpr int kSawPeriod = 4999;

/// The sample of the test track at a frame, as the 16 bit value in the file.
inline qint16 trackSample(qint64 frame) {
    const double phase = static_cast<double>(frame % kSawPeriod) / kSawPeriod;
    return static_cast<qint16>(std::lround((phase - 0.5) * 32767.0));
}

/// The same as the engine gets it.
inline double trackValue(qint64 frame) {
    return trackSample(frame) / 32768.0;
}

inline void writeLe(QByteArray* pData, quint32 value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        pData->append(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}

/// Writes the test track: 16 bit stereo, both channels the same.
inline bool writeTestTrack(const QString& path) {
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

} // namespace sawtoothtest

class SawtoothEngineTest : public BaseSignalPathTest {
  protected:
    static void SetUpTestSuite() {
        s_pTrackDir = std::make_unique<QTemporaryDir>();
        ASSERT_TRUE(s_pTrackDir->isValid());
        ASSERT_TRUE(sawtoothtest::writeTestTrack(trackPath()));
    }

    static void TearDownTestSuite() {
        s_pTrackDir.reset();
    }

    static QString trackPath() {
        return s_pTrackDir->filePath(QStringLiteral("sawtooth.wav"));
    }

    void SetUp() override {
        BaseSignalPathTest::SetUp();
        m_pTrack1 = Track::newTemporary(trackPath());
        m_pTrack2 = Track::newTemporary(trackPath());
        loadTrack(m_pMixerDeck1, m_pTrack1);
        loadTrack(m_pMixerDeck2, m_pTrack2);
        m_sampleRate = sawtoothtest::kTrackSampleRate;
        ASSERT_DOUBLE_EQ(m_sampleRate,
                ControlObject::get(ConfigKey(QStringLiteral("[App]"),
                        QStringLiteral("samplerate"))));
        ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 0.0);
        ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 0.0);
        ProcessBuffer();
    }

    /// Frames for a time in seconds of the track.
    double frames(double seconds) const {
        return seconds * m_sampleRate;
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
                mixxx::audio::FramePos(position), EngineBuffer::SEEK_EXACT);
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
            const double expected = sawtoothtest::trackValue(trackFrameAtFrom + (i - from));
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
            const double expected = gain * sawtoothtest::trackValue(trackFrameAtFrom + (i - from));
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

    static inline std::unique_ptr<QTemporaryDir> s_pTrackDir;
    TrackPointer m_pTrack1;
    TrackPointer m_pTrack2;
    double m_sampleRate{};
    std::vector<CSAMPLE> m_audio;
};
