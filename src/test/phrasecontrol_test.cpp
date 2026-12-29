#include <QTest>
#include <gtest/gtest.h>

#include <atomic>
#include <thread>

#include "control/controlobject.h"
#include "control/pollingcontrolproxy.h"
#include "engine/controls/phrasecontrol.h"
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

    // --- phrase snap ---

    PhraseControl* phraseControl1() {
        return m_pChannel1->getEngineBuffer()->m_pPhraseControl;
    }

    /// Both decks playing: deck 2 heads for the end of its phrase at beat 32,
    /// deck 1 for the start of its phrase at beat 64. Returns how much later
    /// than deck 2 reaches its end deck 1 reaches its start, in seconds.
    double offsetSeconds() {
        const double sampleRate = m_pTrack1->getSampleRate().value();
        const double seconds1 = (64 * m_beat1 - position(m_pChannel1).value()) / sampleRate;
        const double seconds2 = (32 * m_beat2 - position(m_pChannel2).value()) / sampleRate;
        return seconds1 - seconds2;
    }

    void setUpSnapDecks() {
        m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
        m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
        seek(m_pChannel2, FramePos(4 * m_beat2));
        ControlObject::set(ConfigKey(m_sGroup1, "play"), 1.0);
        ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
        ProcessBuffer();
        ProcessBuffer();
        phraseControl1()->setSnapWindowSeconds(0.15);
    }

    /// Puts deck 1 `seconds` behind the point where it would be lined up.
    void placeDeck1(double seconds) {
        const double sampleRate = m_pTrack1->getSampleRate().value();
        const FramePos position2 = position(m_pChannel2);
        const double seconds2 = (32 * m_beat2 - position2.value()) / sampleRate;
        seek(m_pChannel1, FramePos(64 * m_beat1 - (seconds2 + seconds) * sampleRate));
    }

    /// One step with the jog wheel of deck 1 turning: the deck plays a
    /// little faster than its tempo setting, as when it is nudged.
    void stepWhileNudging(qint64 nowMs) {
        ControlObject::set(ConfigKey(m_sGroup1, "jog"), 3.0);
        ProcessBuffer();
        phraseControl1()->updateSnap(nowMs);
        ProcessBuffer();
    }

    /// One step with the hands off deck 1.
    void step(qint64 nowMs) {
        phraseControl1()->updateSnap(nowMs);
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

// With quantize on, an ordinary seek of a playing deck is shifted to match
// the beat phase of the other deck. Pre-align must not be: at different
// tempos that would move the phrase away from the phrase change again.
TEST_F(PhraseControlTest, PreAlign_IsExactWithQuantizeOnAndBothDecksPlaying) {
    ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 1.0);
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    // Off the beat on purpose, so a phase correction would be visible.
    seek(m_pChannel2, FramePos(4.3 * m_beat2));
    seek(m_pChannel1, FramePos(10.1 * m_beat1));
    ControlObject::set(ConfigKey(m_sGroup1, "play"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ProcessBuffer();
    ProcessBuffer();

    preAlignDeck1(FramePos(64 * m_beat1));
    ProcessBuffer();

    // Both decks play at their normal speed, so they are the same number of
    // seconds away from their targets, now and for as long as they play.
    const double sampleRate = m_pTrack1->getSampleRate().value();
    const double seconds1 = (64 * m_beat1 - position(m_pChannel1).value()) / sampleRate;
    const double seconds2 = (32 * m_beat2 - position(m_pChannel2).value()) / sampleRate;
    EXPECT_GT(seconds2, 0.0);
    EXPECT_NEAR(seconds2, seconds1, 0.001);
}

// Pressing play with quantize on shifts a deck to the beat phase of the other
// one as well. A deck that pre-align starts must not be shifted either.
TEST_F(PhraseControlTest, PreAlign_IsExactWithQuantizeOnWhenItStartsTheDeck) {
    ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 1.0);
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    // Off the beat on purpose, so a phase correction would be visible.
    seek(m_pChannel2, FramePos(4.3 * m_beat2));
    seek(m_pChannel1, FramePos(10.1 * m_beat1));
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ProcessBuffer();
    ProcessBuffer();
    ASSERT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));

    preAlignDeck1(FramePos(64 * m_beat1));
    ProcessBuffer();

    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
    const double sampleRate = m_pTrack1->getSampleRate().value();
    const double seconds1 = (64 * m_beat1 - position(m_pChannel1).value()) / sampleRate;
    const double seconds2 = (32 * m_beat2 - position(m_pChannel2).value()) / sampleRate;
    EXPECT_GT(seconds2, 0.0);
    EXPECT_NEAR(seconds2, seconds1, 0.001);
}

TEST_F(PhraseControlTest, Snap_DeckThatJustPlaysNeverSnaps) {
    setUpSnapDecks();
    // Inside the window, but nobody moves the deck.
    placeDeck1(0.1);
    const double before = offsetSeconds();
    for (qint64 now = 0; now < 2000; now += 20) {
        step(now);
    }
    EXPECT_NEAR(before, offsetSeconds(), 0.005);
    EXPECT_GT(std::abs(offsetSeconds()), 0.05);
}

TEST_F(PhraseControlTest, Snap_NudgedIntoTheWindowSnapsAndSettlesExactly) {
    setUpSnapDecks();
    // Outside the window first, so the snap is armed.
    placeDeck1(0.4);
    step(0);
    EXPECT_GT(std::abs(offsetSeconds()), 0.3);

    // Inside the window while being nudged: snaps at once.
    placeDeck1(0.1);
    stepWhileNudging(100);
    EXPECT_LT(std::abs(offsetSeconds()), 0.03);

    // Still nudging: the deck is free to move on, it is not pulled back on
    // every step.
    for (qint64 now = 120; now < 300; now += 20) {
        stepWhileNudging(now);
    }
    EXPECT_GT(std::abs(offsetSeconds()), 0.001);
    EXPECT_LT(std::abs(offsetSeconds()), 0.15);

    // The hand leaves the wheel: once the speed is normal again, the deck is
    // put exactly on the spot.
    for (qint64 now = 300; now < 3000; now += 20) {
        step(now);
    }
    EXPECT_NEAR(0.0, offsetSeconds(), 0.001);
}

TEST_F(PhraseControlTest, Snap_NudgingOutsideTheWindowDoesNothing) {
    setUpSnapDecks();
    placeDeck1(1.0);
    for (qint64 now = 0; now < 200; now += 20) {
        stepWhileNudging(now);
    }
    for (qint64 now = 200; now < 2000; now += 20) {
        step(now);
    }
    EXPECT_GT(std::abs(offsetSeconds()), 0.5);
}

TEST_F(PhraseControlTest, Snap_OnlyAPlayingDeckSnaps) {
    setUpSnapDecks();
    placeDeck1(0.4);
    step(0);
    placeDeck1(0.1);
    ControlObject::set(ConfigKey(m_sGroup1, "play"), 0.0);
    ProcessBuffer();
    ProcessBuffer();
    const double before = position(m_pChannel1).value();
    for (qint64 now = 20; now < 400; now += 20) {
        phraseControl1()->updateSnap(now);
    }
    ProcessBuffer();
    // The stopped deck stays where it is.
    EXPECT_NEAR(before, position(m_pChannel1).value(), 1.0);
}

// phrase_goto: a jump to the start of a phrase, like a jump to a hotcue.
TEST_F(PhraseControlTest, Goto_JumpsToTheStartOfThePhrase) {
    m_pTrack1->setPhrases({makePhrase(m_beat1, -8, 24), makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel1, FramePos(5 * m_beat1));

    // Any position inside the phrase selects it.
    ControlObject::set(ConfigKey(m_sGroup1, "phrase_goto"),
            FramePos(80 * m_beat1).toEngineSamplePos());
    ProcessBuffer();
    EXPECT_NEAR(64 * m_beat1, position(m_pChannel1).value(), 1.0);
    // The deck was not playing and still is not.
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));

    // The same phrase again, after moving away: it has to work twice in a row.
    seek(m_pChannel1, FramePos(70 * m_beat1));
    ControlObject::set(ConfigKey(m_sGroup1, "phrase_goto"),
            FramePos(80 * m_beat1).toEngineSamplePos());
    ProcessBuffer();
    EXPECT_NEAR(64 * m_beat1, position(m_pChannel1).value(), 1.0);

    // A position outside of every phrase does nothing.
    ControlObject::set(ConfigKey(m_sGroup1, "phrase_goto"),
            FramePos(40 * m_beat1).toEngineSamplePos());
    ProcessBuffer();
    EXPECT_NEAR(64 * m_beat1, position(m_pChannel1).value(), 1.0);

    // A phrase that starts in front of the track is addressed by a negative
    // position like any other.
    ControlObject::set(ConfigKey(m_sGroup1, "phrase_goto"),
            FramePos(-8 * m_beat1).toEngineSamplePos());
    ProcessBuffer();
    EXPECT_NEAR(-8 * m_beat1, position(m_pChannel1).value(), 1.0);
}

// Pre-align works for a phrase that starts in front of the track as well.
TEST_F(PhraseControlTest, PreAlign_AcceptsAPhraseInFrontOfTheTrack) {
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    seek(m_pChannel2, FramePos(28 * m_beat2)); // 4 beats = 2 s to go
    m_pTrack1->setPhrases({makePhrase(m_beat1, -8, 24)});
    seek(m_pChannel1, FramePos(50 * m_beat1));

    preAlignDeck1(FramePos(-8 * m_beat1));

    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(-8 * m_beat1 - 2.0 * sampleRate, position(m_pChannel1).value(), 1.0);
}

// --- phrase_align: both ends of the alignment are picked ---

class PhraseAlignTest : public PhraseControlTest {
  protected:
    /// Lines deck 1 up so that it reaches `ownStart` when deck 2 reaches
    /// `otherEnd`.
    void alignDeck1(FramePos ownStart, FramePos otherEnd) {
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_deck"), 2.0);
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_end"),
                otherEnd.toEngineSamplePos());
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align"),
                ownStart.toEngineSamplePos());
        ProcessBuffer();
    }
};

TEST_F(PhraseAlignTest, ThePickedStartMeetsThePickedEnd) {
    // Deck 2 is at beat 20. Its next phrase change is at beat 32, but the
    // end that is picked is the one at beat 64: 44 beats = 22 s away.
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32), makePhrase(m_beat2, 32, 64)});
    seek(m_pChannel2, FramePos(20 * m_beat2));
    m_pTrack1->setPhrases({makePhrase(m_beat1, 0, 32), makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel1, FramePos(5 * m_beat1));

    alignDeck1(FramePos(64 * m_beat1), FramePos(64 * m_beat2));

    // 22 s in front of its phrase at its own tempo.
    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(64 * m_beat1 - 22.0 * sampleRate, position(m_pChannel1).value(), 1.0);
    // Deck 2 is not playing, so deck 1 is not started either.
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
    // Deck 2 was not touched.
    EXPECT_NEAR(20 * m_beat2, position(m_pChannel2).value(), 1.0);
}

TEST_F(PhraseAlignTest, AccountsForTheSpeedOfBothDecks) {
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    ControlObject::set(ConfigKey(m_sGroup1, "rate_ratio"), 0.8);
    ControlObject::set(ConfigKey(m_sGroup2, "rate_ratio"), 1.25);
    ProcessBuffer();
    seek(m_pChannel2, FramePos(12 * m_beat2));

    alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));

    // Deck 2 needs 20 beats / 1.25 = 8 s; deck 1 covers 0.8 s of its track
    // in a second.
    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(64 * m_beat1 - 8.0 * 0.8 * sampleRate, position(m_pChannel1).value(), 1.0);
}

TEST_F(PhraseAlignTest, StartsTheDeckIfTheOtherOneIsPlayingAndThenBothArriveTogether) {
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    // Quantize on: neither the jump nor the start may be shifted to line
    // the beats up, the tempos differ.
    ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 1.0);
    seek(m_pChannel2, FramePos(4 * m_beat2));
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ProcessBuffer();
    ProcessBuffer();
    ASSERT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));

    alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));

    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
    const double sampleRate = m_pTrack1->getSampleRate().value();
    const auto secondsLeft1 = [&]() {
        return (64 * m_beat1 - position(m_pChannel1).value()) / sampleRate;
    };
    const auto secondsLeft2 = [&]() {
        return (32 * m_beat2 - position(m_pChannel2).value()) / sampleRate;
    };
    for (int i = 0; i < 20; ++i) {
        EXPECT_NEAR(secondsLeft1(), secondsLeft2(), 0.0001);
        ProcessBuffer();
    }
}

TEST_F(PhraseAlignTest, DoesNothingIfTheOtherDeckIsPastThePickedEnd) {
    m_pTrack2->setPhrases({makePhrase(m_beat2, 0, 32)});
    m_pTrack1->setPhrases({makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel2, FramePos(40 * m_beat2));
    seek(m_pChannel1, FramePos(5 * m_beat1));

    alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));

    EXPECT_NEAR(5 * m_beat1, position(m_pChannel1).value(), 1.0);
}

TEST_F(PhraseAlignTest, ADeckIsNotLinedUpAgainstItself) {
    m_pTrack1->setPhrases({makePhrase(m_beat1, 0, 32), makePhrase(m_beat1, 64, 96)});
    seek(m_pChannel1, FramePos(5 * m_beat1));

    ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_deck"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_end"),
            FramePos(32 * m_beat1).toEngineSamplePos());
    ControlObject::set(ConfigKey(m_sGroup1, "phrase_align"),
            FramePos(64 * m_beat1).toEngineSamplePos());
    ProcessBuffer();

    EXPECT_NEAR(5 * m_beat1, position(m_pChannel1).value(), 1.0);
}

// --- hotcue_align: two hotcues on top of each other ---

class HotcueAlignTest : public PhraseControlTest {
  protected:
    /// Puts the point `own` of deck 1 on the point `other` of deck 2.
    void alignDeck1(FramePos own, FramePos other) {
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_deck"), 2.0);
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_end"),
                other.toEngineSamplePos());
        ControlObject::set(ConfigKey(m_sGroup1, "hotcue_align"), own.toEngineSamplePos());
        ProcessBuffer();
    }
};

TEST_F(HotcueAlignTest, WorksLikeForPhrasesInFrontOfTheHotcue) {
    // 12 beats of deck 2 are 6 s.
    seek(m_pChannel2, FramePos(20 * m_beat2));
    seek(m_pChannel1, FramePos(5 * m_beat1));

    alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));

    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(64 * m_beat1 - 6.0 * sampleRate, position(m_pChannel1).value(), 1.0);
    EXPECT_NEAR(20 * m_beat2, position(m_pChannel2).value(), 1.0);
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
}

TEST_F(HotcueAlignTest, BehindTheHotcueTheDeckGoesAsFarBehindItsOwn) {
    // Deck 2 passed its hotcue 8 beats ago, 4 s. At their speeds that is
    // 3.2 s of real time, in which deck 1 covers 2.56 s of its track.
    ControlObject::set(ConfigKey(m_sGroup1, "rate_ratio"), 0.8);
    ControlObject::set(ConfigKey(m_sGroup2, "rate_ratio"), 1.25);
    ProcessBuffer();
    seek(m_pChannel2, FramePos(40 * m_beat2));
    seek(m_pChannel1, FramePos(5 * m_beat1));

    alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));

    const double sampleRate = m_pTrack1->getSampleRate().value();
    EXPECT_NEAR(64 * m_beat1 + 2.56 * sampleRate, position(m_pChannel1).value(), 1.0);
}

TEST_F(HotcueAlignTest, StartsTheDeckAndStaysExactWithQuantize) {
    ControlObject::set(ConfigKey(m_sGroup1, "quantize"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup2, "quantize"), 1.0);
    // Off the beat, so a phase correction would be visible.
    seek(m_pChannel2, FramePos(40.3 * m_beat2));
    seek(m_pChannel1, FramePos(10.1 * m_beat1));
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ProcessBuffer();
    ProcessBuffer();
    ASSERT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));

    alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));
    ProcessBuffer();

    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
    const double sampleRate = m_pTrack1->getSampleRate().value();
    const double seconds1 = (position(m_pChannel1).value() - 64 * m_beat1) / sampleRate;
    const double seconds2 = (position(m_pChannel2).value() - 32 * m_beat2) / sampleRate;
    EXPECT_GT(seconds2, 0.0);
    EXPECT_NEAR(seconds2, seconds1, 0.001);
}

// The click comes on the GUI thread while the engine is at work. However the
// two meet, the decks have to be lined up exactly and not a buffer apart.
TEST_F(HotcueAlignTest, IsExactWhateverTheEngineIsDoing) {
    const double sampleRate = m_pTrack1->getSampleRate().value();
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    seek(m_pChannel2, FramePos(40 * m_beat2));
    int misses = 0;
    for (int i = 0; i < 60; ++i) {
        // Also starts the deck in every other round.
        ControlObject::set(ConfigKey(m_sGroup1, "play"), i % 2 ? 1.0 : 0.0);
        seek(m_pChannel1, FramePos((5 + i) * m_beat1));
        std::atomic<bool> stop{false};
        std::thread engine([&]() {
            while (!stop.load()) {
                m_pEngineMixer->process(kProcessBufferSize);
            }
        });
        QTest::qSleep(1);
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_deck"), 2.0);
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_align_end"),
                FramePos(32 * m_beat2).toEngineSamplePos());
        ControlObject::set(ConfigKey(m_sGroup1, "hotcue_align"),
                FramePos(64 * m_beat1).toEngineSamplePos());
        QTest::qSleep(2);
        stop.store(true);
        engine.join();
        ProcessBuffer();
        const double seconds1 = (position(m_pChannel1).value() - 64 * m_beat1) / sampleRate;
        const double seconds2 = (position(m_pChannel2).value() - 32 * m_beat2) / sampleRate;
        if (std::abs(seconds1 - seconds2) > 0.0005) {
            ++misses;
        }
    }
    EXPECT_EQ(0, misses);
}

// Sync remembers how far a deck was nudged and keeps it there. An alignment
// has to replace that, whichever deck was nudged.
TEST_F(HotcueAlignTest, SyncKeepsTheAlignmentAfterNudging) {
    const double sampleRate = m_pTrack1->getSampleRate().value();
    for (const QString& group : {m_sGroup1, m_sGroup2}) {
        ControlObject::set(ConfigKey(group, "quantize"), 1.0);
        ControlObject::set(ConfigKey(group, "sync_enabled"), 1.0);
    }
    ProcessBuffer();
    seek(m_pChannel2, FramePos(40 * m_beat2));
    seek(m_pChannel1, FramePos(5 * m_beat1));
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ControlObject::set(ConfigKey(m_sGroup1, "play"), 1.0);
    for (int i = 0; i < 20; ++i) {
        ProcessBuffer();
    }
    const auto secondsApart = [&]() {
        const double rate1 = ControlObject::get(ConfigKey(m_sGroup1, "rate_ratio"));
        const double rate2 = ControlObject::get(ConfigKey(m_sGroup2, "rate_ratio"));
        return (position(m_pChannel1).value() - 64 * m_beat1) / (sampleRate * rate1) -
                (position(m_pChannel2).value() - 32 * m_beat2) / (sampleRate * rate2);
    };
    // Also right after the nudge, while the effect of the jog wheel is still
    // fading out.
    for (int i = 0; i < 4; ++i) {
        const QString& nudged = i % 2 ? m_sGroup1 : m_sGroup2;
        for (int buffer = 0; buffer < 100; ++buffer) {
            ControlObject::set(ConfigKey(nudged, "jog"), 6.0);
            ProcessBuffer();
        }
        for (int buffer = 0; buffer < (i < 2 ? 50 : 0); ++buffer) {
            ProcessBuffer();
        }
        alignDeck1(FramePos(64 * m_beat1), FramePos(32 * m_beat2));
        for (int buffer = 0; buffer < 400; ++buffer) {
            ProcessBuffer();
        }
        EXPECT_NEAR(0.0, secondsApart(), 0.0005) << nudged.toStdString() << " " << i;
    }
}

// With sync on, too, the hotcues count and not the beats.
TEST_F(HotcueAlignTest, SyncKeepsHotcuesThatAreNotOnABeat) {
    const double sampleRate = m_pTrack1->getSampleRate().value();
    for (const QString& group : {m_sGroup1, m_sGroup2}) {
        ControlObject::set(ConfigKey(group, "quantize"), 1.0);
        ControlObject::set(ConfigKey(group, "sync_enabled"), 1.0);
    }
    ProcessBuffer();
    seek(m_pChannel2, FramePos(40 * m_beat2));
    ControlObject::set(ConfigKey(m_sGroup2, "play"), 1.0);
    ProcessBuffer();
    const FramePos own(64.4 * m_beat1);
    alignDeck1(own, FramePos(32 * m_beat2));
    for (int i = 0; i < 400; ++i) {
        ProcessBuffer();
    }
    const double rate1 = ControlObject::get(ConfigKey(m_sGroup1, "rate_ratio"));
    const double rate2 = ControlObject::get(ConfigKey(m_sGroup2, "rate_ratio"));
    ASSERT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
    EXPECT_NEAR((position(m_pChannel2).value() - 32 * m_beat2) / (sampleRate * rate2),
            (position(m_pChannel1) - own) / (sampleRate * rate1),
            0.0005);
}

TEST_F(HotcueAlignTest, NothingHappensIfTheTrackWouldBeOver) {
    const FramePos trackEnd = FramePos::fromEngineSamplePos(
            ControlObject::get(ConfigKey(m_sGroup1, "track_samples")));
    ASSERT_GT(trackEnd.value(), 10 * m_beat1);
    // Deck 2 is 30 beats behind its hotcue, the one of deck 1 is 2 beats in
    // front of the end of its track.
    seek(m_pChannel2, FramePos(40 * m_beat2));
    seek(m_pChannel1, FramePos(5 * m_beat1));

    alignDeck1(trackEnd - 2 * m_beat1, FramePos(10 * m_beat2));

    EXPECT_NEAR(5 * m_beat1, position(m_pChannel1).value(), 1.0);
}

// --- phrase_next / phrase_previous ---

class PhraseStepTest : public PhraseControlTest {
  protected:
    void SetUp() override {
        PhraseControlTest::SetUp();
        // Three phrases with a gap behind the second one.
        m_pTrack1->setPhrases({makePhrase(m_beat1, 0, 32),
                makePhrase(m_beat1, 32, 64),
                makePhrase(m_beat1, 80, 112)});
    }

    void next() {
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_next"), 1.0);
    }

    void previous() {
        ControlObject::set(ConfigKey(m_sGroup1, "phrase_previous"), 1.0);
    }

    /// Lets enough time pass for the next step not to count as following
    /// the one before.
    void pause() {
        QTest::qSleep(1600);
    }

    double beatPosition() {
        return position(m_pChannel1).value() / m_beat1;
    }
};

TEST_F(PhraseStepTest, NextGoesToTheStartOfTheNextPhrase) {
    seek(m_pChannel1, FramePos(5 * m_beat1));
    next();
    ProcessBuffer();
    EXPECT_NEAR(32.0, beatPosition(), 0.001);
    // The deck was not playing and still is not.
    EXPECT_DOUBLE_EQ(0.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
}

TEST_F(PhraseStepTest, NextSkipsAGapAndStopsAtTheLastPhrase) {
    seek(m_pChannel1, FramePos(40 * m_beat1));
    next();
    ProcessBuffer();
    EXPECT_NEAR(80.0, beatPosition(), 0.001);
    // There is no phrase behind the last one.
    pause();
    next();
    ProcessBuffer();
    EXPECT_NEAR(80.0, beatPosition(), 0.001);
}

TEST_F(PhraseStepTest, PreviousGoesToTheStartOfThePhraseTheDeckIsIn) {
    seek(m_pChannel1, FramePos(40 * m_beat1));
    previous();
    ProcessBuffer();
    EXPECT_NEAR(32.0, beatPosition(), 0.001);
}

TEST_F(PhraseStepTest, PreviousOnAStartGoesToThePhraseInFront) {
    seek(m_pChannel1, FramePos(32 * m_beat1));
    previous();
    ProcessBuffer();
    EXPECT_NEAR(0.0, beatPosition(), 0.001);
    // Nothing in front of the first phrase.
    pause();
    previous();
    ProcessBuffer();
    EXPECT_NEAR(0.0, beatPosition(), 0.001);
}

TEST_F(PhraseStepTest, PreviousInAGapGoesToThePhraseInFrontOfIt) {
    seek(m_pChannel1, FramePos(70 * m_beat1));
    previous();
    ProcessBuffer();
    EXPECT_NEAR(32.0, beatPosition(), 0.001);
}

TEST_F(PhraseStepTest, StepsInQuickSuccessionAddUp) {
    // As an encoder sends them: several before the engine has carried out
    // the first jump.
    seek(m_pChannel1, FramePos(5 * m_beat1));
    next();
    next();
    ProcessBuffer();
    EXPECT_NEAR(80.0, beatPosition(), 0.001);

    previous();
    previous();
    ProcessBuffer();
    EXPECT_NEAR(0.0, beatPosition(), 0.001);
}

TEST_F(PhraseStepTest, OnAPlayingDeckPreviousTwiceGoesBackOnePhraseFurther) {
    seek(m_pChannel1, FramePos(90 * m_beat1));
    ControlObject::set(ConfigKey(m_sGroup1, "play"), 1.0);
    ProcessBuffer();
    previous();
    ProcessBuffer();
    // The deck plays on from the start of its phrase ...
    ProcessBuffer();
    ProcessBuffer();
    EXPECT_GT(beatPosition(), 80.0);
    EXPECT_LT(beatPosition(), 81.0);
    // ... and a second step right after it does not land on that start again.
    previous();
    ProcessBuffer();
    EXPECT_GE(beatPosition(), 32.0);
    EXPECT_LT(beatPosition(), 33.0);

    // After a while "previous" means the start of the current phrase again.
    pause();
    previous();
    ProcessBuffer();
    EXPECT_GE(beatPosition(), 32.0);
    EXPECT_LT(beatPosition(), 33.0);
    EXPECT_DOUBLE_EQ(1.0, ControlObject::get(ConfigKey(m_sGroup1, "play")));
}

TEST_F(PhraseStepTest, WithoutPhrasesNothingHappens) {
    m_pTrack1->setPhrases({});
    seek(m_pChannel1, FramePos(40 * m_beat1));
    next();
    previous();
    ProcessBuffer();
    EXPECT_NEAR(40.0, beatPosition(), 0.001);
}
