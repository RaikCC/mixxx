#include <gtest/gtest.h>

#include <QTest>
#include <QtDebug>
#include <cmath>

#include "test/mockedenginebackendtest.h"
#include "track/replaygain.h"
#include "util/math.h"

namespace {

class ReplayGainTest : public testing::Test {
  protected:
    double ratioFromString(const QString& inputValue, bool expectedResult, double expectedValue) {
        //qDebug() << "ratioFromString" << inputValue << expectedResult << expectedValue;

        bool actualResult;
        const double actualValue = mixxx::ReplayGain::ratioFromString(inputValue, &actualResult);

        EXPECT_EQ(expectedResult, actualResult);
        EXPECT_NEAR(expectedValue, actualValue, 0.005);

        return actualResult;
    }

    void normalizeRatio(double expectedResult) {
        const double actualResult = mixxx::ReplayGain::normalizeRatio(expectedResult);
        if (mixxx::ReplayGain::isValidRatio(expectedResult)) {
            EXPECT_EQ(expectedResult, actualResult);
        } else {
            EXPECT_EQ(mixxx::ReplayGain::kRatioUndefined, actualResult);
        }
    }

    CSAMPLE peakFromString(const QString& inputValue, bool expectedResult, CSAMPLE expectedValue) {
        //qDebug() << "peakFromString" << inputValue << expectedResult << expectedValue;

        bool actualResult;
        const CSAMPLE actualValue = mixxx::ReplayGain::peakFromString(inputValue, &actualResult);

        EXPECT_EQ(expectedResult, actualResult);
        EXPECT_FLOAT_EQ(expectedValue, actualValue);

        return actualResult;
    }

    void normalizePeak(CSAMPLE expectedResult) {
        const CSAMPLE actualResult = mixxx::ReplayGain::normalizePeak(expectedResult);
        if (mixxx::ReplayGain::isValidPeak(expectedResult)) {
            EXPECT_EQ(expectedResult, actualResult);
        } else {
            EXPECT_EQ(mixxx::ReplayGain::kPeakUndefined, actualResult);
        }
    }
};

TEST_F(ReplayGainTest, hasRatio) {
    mixxx::ReplayGain replayGain;
    EXPECT_FALSE(replayGain.hasRatio());
    replayGain.setRatio(mixxx::ReplayGain::kRatioUndefined);
    EXPECT_FALSE(replayGain.hasRatio());
    replayGain.setRatio(mixxx::ReplayGain::kRatioMin); // exclusive
    EXPECT_FALSE(replayGain.hasRatio());
    replayGain.setRatio(mixxx::ReplayGain::kRatio0dB);
    EXPECT_TRUE(replayGain.hasRatio());
    replayGain.resetRatio();
    EXPECT_FALSE(replayGain.hasRatio());
}

TEST_F(ReplayGainTest, hasPeak) {
    mixxx::ReplayGain replayGain;
    EXPECT_FALSE(replayGain.hasPeak());
    replayGain.setPeak(mixxx::ReplayGain::kPeakUndefined);
    EXPECT_FALSE(replayGain.hasPeak());
    replayGain.setPeak(mixxx::ReplayGain::kPeakMin);
    EXPECT_TRUE(replayGain.hasPeak());
    replayGain.setPeak(mixxx::ReplayGain::kPeakClip);
    EXPECT_TRUE(replayGain.hasPeak());
    replayGain.resetPeak();
    EXPECT_FALSE(replayGain.hasPeak());
}

TEST_F(ReplayGainTest, RatioFromString0dB) {
    ratioFromString("0 dB", true, mixxx::ReplayGain::kRatio0dB);
    ratioFromString("0.0dB", true, mixxx::ReplayGain::kRatio0dB);
    ratioFromString("0 DB", true, mixxx::ReplayGain::kRatio0dB);
    ratioFromString("-0 Db", true, mixxx::ReplayGain::kRatio0dB);
    ratioFromString("+0db", true, mixxx::ReplayGain::kRatio0dB);
}

TEST_F(ReplayGainTest, RatioFromStringValidRange) {
    for (int replayGainDb = -100; 100 >= replayGainDb; ++replayGainDb) {
        const QString inputValues[] = {
                QString("%1 ").arg(replayGainDb),
                QString("  %1dB ").arg(replayGainDb),
                QString("  %1 DB ").arg(replayGainDb),
                QString("  %1db ").arg(replayGainDb)
        };
        const auto expectedValue = static_cast<float>(db2ratio(static_cast<double>(replayGainDb)));
        for (size_t i = 0; i < sizeof(inputValues) / sizeof(inputValues[0]); ++i) {
            ratioFromString(inputValues[i], true, expectedValue);
            if (0 <= replayGainDb) {
                ratioFromString(QString("  + ") + inputValues[i], true, expectedValue);
            }
        }
    }
}

TEST_F(ReplayGainTest, RatioFromStringInvalid) {
    ratioFromString("", false, mixxx::ReplayGain::kRatioUndefined);
    ratioFromString("abcde", false, mixxx::ReplayGain::kRatioUndefined);
    ratioFromString("0 dBA", false, mixxx::ReplayGain::kRatioUndefined);
    ratioFromString("--2 dB", false, mixxx::ReplayGain::kRatioUndefined);
    ratioFromString("+-2 dB", false, mixxx::ReplayGain::kRatioUndefined);
    ratioFromString("-+2 dB", false, mixxx::ReplayGain::kRatioUndefined);
    ratioFromString("++2 dB", false, mixxx::ReplayGain::kRatioUndefined);
}

TEST_F(ReplayGainTest, NormalizeRatio) {
    normalizeRatio(mixxx::ReplayGain::kRatioUndefined);
    normalizeRatio(mixxx::ReplayGain::kRatioMin);
    normalizeRatio(-mixxx::ReplayGain::kRatioMin);
    normalizeRatio(mixxx::ReplayGain::kRatio0dB);
    normalizeRatio(-mixxx::ReplayGain::kRatio0dB);
}

TEST_F(ReplayGainTest, PeakFromStringValid) {
    peakFromString("0", true, mixxx::ReplayGain::kPeakMin);
    peakFromString("+0", true, mixxx::ReplayGain::kPeakMin);
    peakFromString("-0", true, mixxx::ReplayGain::kPeakMin);
    peakFromString("0.0", true, mixxx::ReplayGain::kPeakMin);
    peakFromString("+0.0", true, mixxx::ReplayGain::kPeakMin);
    peakFromString("-0.0", true, mixxx::ReplayGain::kPeakMin);
    peakFromString("1", true, mixxx::ReplayGain::kPeakClip);
    peakFromString("+1", true, mixxx::ReplayGain::kPeakClip);
    peakFromString("1.0", true, mixxx::ReplayGain::kPeakClip);
    peakFromString("+1.0", true, mixxx::ReplayGain::kPeakClip);
    peakFromString("  0.12345  ", true, 0.12345f);
    peakFromString("  1.2345", true, 1.2345f);
}

TEST_F(ReplayGainTest, PeakFromStringInvalid) {
    peakFromString("", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("-1", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("-0.12345", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("--1.0", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("+-1.0", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("-+1.0", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("++1.0", false, mixxx::ReplayGain::kPeakUndefined);
    peakFromString("+abcde", false, mixxx::ReplayGain::kPeakUndefined);
}

TEST_F(ReplayGainTest, NormalizePeak) {
    normalizePeak(mixxx::ReplayGain::kPeakUndefined);
    normalizePeak(mixxx::ReplayGain::kPeakMin);
    normalizePeak(-mixxx::ReplayGain::kPeakMin);
    normalizePeak(mixxx::ReplayGain::kPeakClip);
    normalizePeak(-mixxx::ReplayGain::kPeakClip);
    normalizePeak(mixxx::ReplayGain::kPeakClip + mixxx::ReplayGain::kPeakClip);
}

TEST_F(ReplayGainTest, OffsetFromString) {
    using mixxx::ReplayGain;
    const auto expectOffset = [](const char* text, double offsetDb) {
        const auto result = ReplayGain::offsetFromString(QString::fromLatin1(text));
        ASSERT_TRUE(result.has_value()) << text;
        EXPECT_DOUBLE_EQ(offsetDb, *result) << text;
        EXPECT_FALSE(std::signbit(*result) && *result == 0) << text;
    };
    expectOffset("", 0);
    expectOffset("  ", 0);
    expectOffset("0", 0);
    expectOffset("-0", 0);
    expectOffset("1.5", 1.5);
    expectOffset("1,5", 1.5);
    expectOffset("+1,5", 1.5);
    expectOffset("+ 1.5 dB", 1.5);
    expectOffset("-0.5db", -0.5);
    expectOffset(" -0,25 dB ", -0.25);
    expectOffset(".5", 0.5);
    expectOffset("0.333", 0.33);
    expectOffset("12", 12);
    expectOffset("-12", -12);

    for (const char* text : {"15", "-12.5", "abc", "1.5.2", "1,000.5", "--1", "nan", "inf", "dB1", "-"}) {
        EXPECT_FALSE(ReplayGain::offsetFromString(QString::fromLatin1(text)).has_value()) << text;
    }
}

TEST_F(ReplayGainTest, OffsetToString) {
    using mixxx::ReplayGain;
    EXPECT_QSTRING_EQ("0.0", ReplayGain::offsetToString(0));
    EXPECT_QSTRING_EQ("0.0", ReplayGain::offsetToString(-0.004));
    EXPECT_QSTRING_EQ("+1.5", ReplayGain::offsetToString(1.5));
    EXPECT_QSTRING_EQ("-0.25", ReplayGain::offsetToString(-0.25));
    EXPECT_QSTRING_EQ("+3.0", ReplayGain::offsetToString(3));
    EXPECT_QSTRING_EQ("-12.0", ReplayGain::offsetToString(-12));
    // What the text field offers has to come back unchanged
    for (int i = -1200; i <= 1200; ++i) {
        const double offsetDb = i / 100.0;
        EXPECT_DOUBLE_EQ(offsetDb,
                ReplayGain::offsetFromString(ReplayGain::offsetToString(offsetDb))
                        .value_or(99));
    }
}

class AdjustReplayGainTest : public MockedEngineBackendTest {
  protected:
    static double control(const QString& group, const char* item) {
        return ControlObject::get(ConfigKey(group, QString::fromLatin1(item)));
    }

    // The fixture has already loaded a track without ReplayGain into each deck.
    // loadTrack() returns early because of that, possibly before the new track
    // has arrived.
    static double waitForReplayGain(const QString& group) {
        for (int i = 0; i < 2000 && control(group, "replaygain") == 0; ++i) {
            QTest::qSleep(1);
        }
        return control(group, "replaygain");
    }
};

TEST_F(AdjustReplayGainTest, AdjustReplayGainUpdatesPregain) {
    const QString kTrackLocationTest = getTestDir().filePath(QStringLiteral("sine-30.wav"));
    TrackPointer pTrack(Track::newTemporary(kTrackLocationTest));

    // Load the same track in decks 1 and 2 so we can see that the pregain is adjusted on both
    // decks.
    loadTrack(m_pMixerDeck1, pTrack);
    loadTrack(m_pMixerDeck2, pTrack);

    // Initialize fake track replaygain so it's not zero.
    mixxx::ReplayGain replayGain;
    replayGain.setRatio(1.0);
    pTrack->setReplayGain(replayGain);
    // Because of this artificial process we have to manually set the replaygain CO for the second
    // deck.
    m_pMixerDeck2->slotSetReplayGain(replayGain);

    ControlObject::getControl(ConfigKey(m_sGroup1, "pregain"))->set(1.2);
    ControlObject::getControl(ConfigKey(m_sGroup1, "update_replaygain_from_pregain"))->set(1.0);

    // The pregain value is folded into the replaygain value, and pregains is reset
    // for the deck where the adjust control was triggered so that the audible volume
    // of the track does not change.
    // Pregain should not change on other decks with this track loaded.
    EXPECT_DOUBLE_EQ(1.0, ControlObject::getControl(ConfigKey(m_sGroup1, "pregain"))->get());
    EXPECT_DOUBLE_EQ(1.0, ControlObject::getControl(ConfigKey(m_sGroup2, "pregain"))->get());
    EXPECT_DOUBLE_EQ(1.2, ControlObject::getControl(ConfigKey(m_sGroup1, "replaygain"))->get());
    EXPECT_DOUBLE_EQ(1.2, ControlObject::getControl(ConfigKey(m_sGroup2, "replaygain"))->get());
    EXPECT_DOUBLE_EQ(1.2, pTrack->getPlaybackReplayGain().getRatio());
    // The measured value stays, the correction goes to the offset.
    EXPECT_DOUBLE_EQ(1.0, pTrack->getReplayGain().getRatio());
    EXPECT_DOUBLE_EQ(ratio2db(1.2), pTrack->getReplayGainOffset());
}

TEST_F(AdjustReplayGainTest, OffsetTakesEffectOnPlayingDecks) {
    TrackPointer pTrack(Track::newTemporary(
            getTestDir().filePath(QStringLiteral("sine-30.wav"))));
    pTrack->setReplayGain(mixxx::ReplayGain(0.5, 1.0f));
    pTrack->setReplayGainOffset(-1);
    loadTrack(m_pMixerDeck1, pTrack);
    loadTrack(m_pMixerDeck2, pTrack);
    // Loading includes the offset
    for (const auto& group : {m_sGroup1, m_sGroup2}) {
        EXPECT_DOUBLE_EQ(0.5 * db2ratio(-1.0), waitForReplayGain(group));
    }

    ControlObject::set(ConfigKey(m_sGroup1, "pregain"), 1.2);
    ControlObject::set(ConfigKey(m_sGroup1, "play"), 1.0);
    ProcessBuffer();
    ASSERT_GT(control(m_sGroup1, "play"), 0);

    pTrack->setReplayGainOffset(1.5);
    for (const auto& group : {m_sGroup1, m_sGroup2}) {
        EXPECT_DOUBLE_EQ(0.5 * db2ratio(1.5), control(group, "replaygain"));
    }
    // Neither the gain knob nor the measured value move
    EXPECT_DOUBLE_EQ(1.2, control(m_sGroup1, "pregain"));
    EXPECT_DOUBLE_EQ(0.5, pTrack->getReplayGain().getRatio());

    // Back to 0 is exactly the measured value
    pTrack->setReplayGainOffset(0);
    EXPECT_DOUBLE_EQ(0.5, control(m_sGroup1, "replaygain"));

    // The limit
    pTrack->setReplayGainOffset(40);
    EXPECT_DOUBLE_EQ(mixxx::ReplayGain::kMaxOffsetDb, pTrack->getReplayGainOffset());
}

TEST_F(AdjustReplayGainTest, OffsetSurvivesNewMeasurement) {
    TrackPointer pTrack(Track::newTemporary(
            getTestDir().filePath(QStringLiteral("sine-30.wav"))));
    pTrack->setReplayGain(mixxx::ReplayGain(1.0, 1.0f));
    loadTrack(m_pMixerDeck1, pTrack);
    EXPECT_DOUBLE_EQ(1.0, waitForReplayGain(m_sGroup1));
    pTrack->clearReplayGain();

    // Without a measured value the offset does nothing yet, and the gain of
    // the deck has nothing it could be folded into.
    pTrack->setReplayGainOffset(2);
    EXPECT_FALSE(pTrack->getPlaybackReplayGain().hasRatio());
    EXPECT_DOUBLE_EQ(0, control(m_sGroup1, "replaygain"));
    pTrack->adjustReplayGainFromPregain(1.2, m_sGroup1);
    EXPECT_DOUBLE_EQ(2, pTrack->getReplayGainOffset());

    pTrack->setReplayGain(mixxx::ReplayGain(0.5, 1.0f));
    EXPECT_DOUBLE_EQ(0.5 * db2ratio(2.0), control(m_sGroup1, "replaygain"));
    pTrack->setReplayGain(mixxx::ReplayGain(0.25, 1.0f));
    EXPECT_DOUBLE_EQ(2, pTrack->getReplayGainOffset());
    EXPECT_DOUBLE_EQ(0.25 * db2ratio(2.0), control(m_sGroup1, "replaygain"));

    pTrack->clearReplayGain();
    EXPECT_FALSE(pTrack->getReplayGain().hasRatio());
    EXPECT_DOUBLE_EQ(0, pTrack->getReplayGainOffset());
    EXPECT_DOUBLE_EQ(0, control(m_sGroup1, "replaygain"));
}

} // anonymous namespace
