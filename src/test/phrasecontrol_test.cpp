#include <gtest/gtest.h>

#include "control/controlobject.h"
#include "control/pollingcontrolproxy.h"
#include "engine/enginebuffer.h"
#include "test/mockedenginebackendtest.h"
#include "track/beats.h"
#include "track/bpm.h"
#include "track/phrase.h"

using mixxx::audio::FramePos;

/// Pre-align (`phrase_prealign`): deck 1 is lined up against deck 2.
class PhraseControlTest : public MockedEngineBackendTest {
  protected:
    void SetUp() override {
        MockedEngineBackendTest::SetUp();
        // Different tempos on purpose: the alignment is measured in time, so
        // the two decks are a different number of beats away from their
        // phrase changes. 100 BPM is 0.6 s per beat, 120 BPM 0.5 s.
        m_beat1 = setConstTempo(m_pTrack1, 100.0);
        m_beat2 = setConstTempo(m_pTrack2, 120.0);
        // The fake tracks of the fixture are only 10 s long. Pretend they
        // are long enough for a few phrases, as LoopingControlTest does.
        const double trackSamples = FramePos(150000000).toEngineSamplePos();
        ControlObject::set(ConfigKey(m_sGroup1, "track_samples"), trackSamples);
        ControlObject::set(ConfigKey(m_sGroup2, "track_samples"), trackSamples);
        // Seek exactly where we ask, so the positions can be compared.
        ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 0.0);
        ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 0.0);
        ProcessBuffer();
    }

    /// Returns the length of a beat in frames.
    static double setConstTempo(const TrackPointer& pTrack, double bpm) {
        const auto sampleRate = pTrack->getSampleRate();
        pTrack->trySetBeats(mixxx::Beats::fromConstTempo(
                sampleRate, mixxx::audio::kStartFramePos, mixxx::Bpm(bpm)));
        return sampleRate.value() * 60.0 / bpm;
    }

    static PhrasePointer makePhrase(double beatLength, double startBeat, double endBeat) {
        return PhrasePointer(new Phrase(mixxx::PhraseType::Drop,
                FramePos(startBeat * beatLength),
                FramePos(endBeat * beatLength)));
    }

    void seek(EngineDeck* pChannel, FramePos position) {
        pChannel->getEngineBuffer()->queueNewPlaypos(position, EngineBuffer::SEEK_EXACT);
        ProcessBuffer();
    }

    FramePos position(EngineDeck* pChannel) {
        return pChannel->getEngineBuffer()->getExactPlayPos();
    }

    void preAlignDeck1(FramePos positionInPhrase) {
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_prealign"),
                positionInPhrase.toEngineSamplePos());
        ProcessBuffer();
    }

    double m_beat1{};
    double m_beat2{};
};

TEST_F(PhraseControlTest, PreAlign_SameTimeToTheNextBoundary) {
    // Deck 2 is at beat 20 of a phrase that ends at beat 32: 12 beats = 6 s.
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32), makePhrase(m_beat2, 32, 64)});
    seek(m_pChannel2, FramePos(20 * m_beat2));
    // Deck 1 has its drop at beat 64.
    m_pTrack1->setPhrases({makePhrase(m_beat1, 0, 32), makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel1, FramePos(5 * m_beat1));

    // Any position inside the drop selects it.
    preAlignDeck1(FramePos(70 * m_beat1));

    // 6 s in front of the drop, which is 10 beats at deck 1's tempo.
    EXPECT_NEAR(54 * m_beat1, position(m_pChannel1).value(), 1.0);
    // Deck 2 is not playing, so deck 1 is not started either.
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
}

TEST_F(PhraseControlTest, PreAlign_AccountsForTheSpeedOfBothDecks) {
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    seek(m_pChannel2, FramePos(20 * m_beat2));
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    // Deck 2 plays 25 % faster: its 6 s of track pass in 4.8 s. Deck 1 plays
    // 20 % slower and covers 3.84 s of its track in that time.
    ControlObject::set(ConfigKey(m_sGroup2, "rate_ratio"), 1.25);
    ControlObject::set(ConfigKey(m_sGroup1, "rate_ratio"), 0.8);
    ProcessBuffer();

    preAlignDeck1(FramePos(64 * m_beat1));

    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(64 * m_beat1 - 3.84 * sampleRate, position(m_pChannel1).value(), 1.0);
}

TEST_F(PhraseControlTest, PreAlign_InAGapTheNextPhraseStartCounts) {
    // Deck 2 is between two phrases; the next change is the start at beat 48.
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32), makePhrase(m_beat2, 48, 80)});
    seek(m_pChannel2, FramePos(40 * m_beat2));
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});

    preAlignDeck1(FramePos(64 * m_beat1));

    // 8 beats = 4 s on deck 2.
    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(64 * m_beat1 - 4.0 * sampleRate, position(m_pChannel1).value(), 1.0);
}

TEST_F(PhraseControlTest, PreAlign_DoesNothingWithoutABoundaryAhead) {
    // Deck 2 is behind its last phrase.
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    seek(m_pChannel2, FramePos(40 * m_beat2));
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel1, FramePos(5 * m_beat1));

    preAlignDeck1(FramePos(64 * m_beat1));
    EXPECT_NEAR(5 * m_beat1, position(m_pChannel1).value(), 1.0);

    // Nor when the position is not inside a phrase of deck 1.
    seek(m_pChannel2, FramePos(20 * m_beat2));
    preAlignDeck1(FramePos(40 * m_beat1));
    EXPECT_NEAR(5 * m_beat1, position(m_pChannel1).value(), 1.0);
}

TEST_F(PhraseControlTest, PreAlign_StartsTheDeckIfTheOtherOneIsPlaying) {
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel2, FramePos(4 * m_beat2));
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ProcessBuffer();
    ProcessBuffer();
    ASSERT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));

    preAlignDeck1(FramePos(64 * m_beat1));

    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
    // Somewhere in the 14 s (28 beats of deck 2) in front of the drop; the
    // exact position depends on how far the mocked engine has moved deck 2.
    EXPECT_GT(position(m_pChannel1).value(), 40 * m_beat1);
    EXPECT_LT(position(m_pChannel1).value(), 64 * m_beat1);
}
