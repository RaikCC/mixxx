#include "mixer/referencehotcues.h"

#include <gtest/gtest.h>

#include <QElapsedTimer>

#include "control/controlproxy.h"
#include "library/recommendations/references.h"
#include "test/signalpathtest.h"
#include "track/track.h"

using mixxx::HotcueBank;
using mixxx::audio::FramePos;
using mixxx::recommendations::buildReferences;
using mixxx::recommendations::Reference;
using mixxx::recommendations::ReferenceData;
using mixxx::recommendations::Relation;

namespace {

const TrackId kIdA(QVariant(11));
const TrackId kIdB(QVariant(22));
const TrackId kIdC(QVariant(33));

class ReferenceHotcuesTest : public BaseSignalPathTest {
  protected:
    void SetUp() override {
        BaseSignalPathTest::SetUp();
        m_pReferenceHotcues = std::make_unique<ReferenceHotcues>(nullptr);
        m_pReferenceHotcues->addDeck(m_pMixerDeck1);
        m_pReferenceHotcues->addDeck(m_pMixerDeck2);
        m_pTrackA = createTrack(kIdA);
        m_pTrackB = createTrack(kIdB);
        m_pTrackC = createTrack(kIdC);
    }

    TrackPointer createTrack(TrackId id) const {
        const auto pTrack = Track::newDummy(
                getTestDir().filePath(QStringLiteral("sine-30.wav")), id);
        pTrack->setAudioProperties(mixxx::audio::ChannelCount(2),
                mixxx::audio::SampleRate(44100),
                mixxx::audio::Bitrate(),
                mixxx::Duration::fromSeconds(180));
        return pTrack;
    }

    void load(Deck* pDeck, const TrackPointer& pTrack) {
        // Not loadTrack() of the base class, which does not wait if the deck
        // already has a track. The deck announces the new one from the event
        // loop.
        bool loaded = false;
        const auto connection = QObject::connect(pDeck,
                &BaseTrackPlayer::newTrackLoaded,
                pDeck,
                [&loaded]() { loaded = true; });
        pDeck->slotLoadTrack(pTrack,
#ifdef __STEM__
                mixxx::StemChannelSelection(),
#endif
                false);
        waitUntil([&loaded] { return loaded; });
        QObject::disconnect(connection);
        ASSERT_EQ(pTrack, pDeck->getLoadedTrack());
    }

    void eject(Deck* pDeck) {
        // The control asks the PlayerManager, which there is none of here.
        pDeck->getEngineDeck()->getEngineBuffer()->ejectTrack();
        waitUntil([pDeck] { return !pDeck->getLoadedTrack(); });
    }

    template<typename Condition>
    void waitUntil(Condition condition) {
        QElapsedTimer timer;
        timer.start();
        while (!condition()) {
            ASSERT_LT(timer.elapsed(), 10000);
            ProcessBuffer();
            application()->processEvents();
            QTest::qSleep(1);
        }
    }

    static double get(const QString& group, const char* item) {
        return ControlObject::get(ConfigKey(group, item));
    }
    static void set(const QString& group, const char* item, double value) {
        ControlObject::set(ConfigKey(group, item), value);
    }
    static void press(const QString& group, const char* item) {
        set(group, item, 1.0);
        set(group, item, 0.0);
    }
    /// The frame of the first hotcue control, or -1.
    static double firstHotcue(const QString& group) {
        const double position = get(group, "hotcue_1_position");
        return position < 0.0 ? -1.0 : position / 2.0;
    }

    static CuePointer addCue(const TrackPointer& pTrack,
            double frame,
            const HotcueBank& bank = HotcueBank()) {
        return pTrack->createAndAddCue(mixxx::CueType::HotCue,
                0,
                FramePos(frame),
                FramePos(),
                mixxx::RgbColor(0x00ff00),
                bank);
    }

    std::unique_ptr<ReferenceHotcues> m_pReferenceHotcues;
    TrackPointer m_pTrackA;
    TrackPointer m_pTrackB;
    TrackPointer m_pTrackC;
};

TEST_F(ReferenceHotcuesTest, TracksKeepThemApart) {
    const CuePointer pNormal = addCue(m_pTrackA, 100);
    const CuePointer pForB = addCue(m_pTrackA, 200, HotcueBank::reference(kIdB));
    const CuePointer pForC = addCue(m_pTrackA, 300, HotcueBank::reference(kIdC));

    // Whoever does not know about them does not see them.
    EXPECT_EQ(QList<CuePointer>{pNormal}, m_pTrackA->getCuePoints());
    EXPECT_EQ(pNormal, m_pTrackA->findHotcueByIndex(0));
    EXPECT_EQ(pForB, m_pTrackA->findHotcueByIndex(0, HotcueBank::reference(kIdB)));
    EXPECT_EQ(pForC, m_pTrackA->findHotcueByIndex(0, HotcueBank::reference(kIdC)));
    EXPECT_FALSE(m_pTrackA->findHotcueByIndex(0, HotcueBank::reference(TrackId())));
    EXPECT_TRUE(m_pTrackA->hasReferenceCues(kIdB));
    EXPECT_FALSE(m_pTrackA->hasReferenceCues(kIdA));
    EXPECT_FALSE(m_pTrackA->hasReferenceCues(TrackId()));

    m_pTrackA->swapHotcues(0, 3, HotcueBank::reference(kIdB));
    EXPECT_EQ(3, pForB->getHotCue());
    EXPECT_EQ(0, pNormal->getHotCue());
    EXPECT_EQ(0, pForC->getHotCue());

    m_pTrackA->removeCue(pForB);
    EXPECT_FALSE(m_pTrackA->hasReferenceCues(kIdB));
    EXPECT_TRUE(m_pTrackA->hasReferenceCues(kIdC));
    m_pTrackA->removeCuesOfType(mixxx::CueType::HotCue);
    EXPECT_TRUE(m_pTrackA->getCuePoints().isEmpty());
    EXPECT_TRUE(m_pTrackA->hasReferenceCues(kIdC));
}

TEST_F(ReferenceHotcuesTest, FollowACorrectionOfTheBeatgrid) {
    const auto sampleRate = mixxx::audio::SampleRate(44100);
    ASSERT_TRUE(m_pTrackA->trySetBeats(mixxx::Beats::fromConstTempo(
            sampleRate, FramePos(0), mixxx::Bpm(120))));
    const CuePointer pNormal = addCue(m_pTrackA, 22050 * 8);
    const CuePointer pReference =
            addCue(m_pTrackA, 22050 * 8, HotcueBank::reference(kIdB));
    ASSERT_TRUE(m_pTrackA->trySetBeats(mixxx::Beats::fromConstTempo(
            sampleRate, FramePos(500), mixxx::Bpm(120))));
    EXPECT_NE(FramePos(22050 * 8), pNormal->getPosition());
    EXPECT_EQ(pNormal->getPosition(), pReference->getPosition());
}

TEST_F(ReferenceHotcuesTest, LoadingAPairSwitchesBothDecks) {
    addCue(m_pTrackA, 100);
    addCue(m_pTrackB, 150);
    // In one of the tracks only.
    addCue(m_pTrackA, 200, HotcueBank::reference(kIdB));

    load(m_pMixerDeck1, m_pTrackA);
    EXPECT_EQ(0.0, get(m_sGroup1, "reference_hotcues"));
    EXPECT_EQ(-1.0, get(m_sGroup1, "reference_partner"));
    EXPECT_EQ(100, firstHotcue(m_sGroup1));

    load(m_pMixerDeck2, m_pTrackB);
    EXPECT_EQ(22.0, get(m_sGroup1, "reference_partner"));
    EXPECT_EQ(11.0, get(m_sGroup2, "reference_partner"));
    EXPECT_EQ(2.0, get(m_sGroup1, "reference_hotcues_status"));
    EXPECT_EQ(2.0, get(m_sGroup2, "reference_hotcues_status"));
    EXPECT_EQ(200, firstHotcue(m_sGroup1));
    EXPECT_EQ(-1, firstHotcue(m_sGroup2));

    // One deck back, the other one stays.
    set(m_sGroup1, "reference_hotcues", 0.0);
    EXPECT_EQ(100, firstHotcue(m_sGroup1));
    EXPECT_EQ(1.0, get(m_sGroup1, "reference_hotcues_status"));
    EXPECT_EQ(1.0, get(m_sGroup2, "reference_hotcues"));
    press(m_sGroup1, "reference_hotcues_toggle");
    EXPECT_EQ(200, firstHotcue(m_sGroup1));
    EXPECT_EQ(2.0, get(m_sGroup1, "reference_hotcues_status"));

    // A pair without any: both decks go back.
    load(m_pMixerDeck2, m_pTrackC);
    EXPECT_EQ(33.0, get(m_sGroup1, "reference_partner"));
    EXPECT_EQ(0.0, get(m_sGroup1, "reference_hotcues_status"));
    EXPECT_EQ(0.0, get(m_sGroup2, "reference_hotcues_status"));
    EXPECT_EQ(100, firstHotcue(m_sGroup1));
}

TEST_F(ReferenceHotcuesTest, EjectingSwitchesBack) {
    addCue(m_pTrackA, 100);
    addCue(m_pTrackA, 200, HotcueBank::reference(kIdB));
    load(m_pMixerDeck1, m_pTrackA);
    load(m_pMixerDeck2, m_pTrackB);
    ASSERT_EQ(200, firstHotcue(m_sGroup1));
    eject(m_pMixerDeck2);
    ASSERT_FALSE(m_pMixerDeck2->getLoadedTrack());
    EXPECT_EQ(-1.0, get(m_sGroup1, "reference_partner"));
    EXPECT_EQ(0.0, get(m_sGroup1, "reference_hotcues"));
    EXPECT_EQ(100, firstHotcue(m_sGroup1));
}

TEST_F(ReferenceHotcuesTest, TheFirstOneSwitchesTheOtherDeck) {
    load(m_pMixerDeck1, m_pTrackA);
    load(m_pMixerDeck2, m_pTrackB);
    set(m_sGroup1, "reference_hotcues", 1.0);
    application()->processEvents();
    EXPECT_EQ(0.0, get(m_sGroup2, "reference_hotcues"));

    press(m_sGroup1, "hotcue_1_set");
    application()->processEvents();
    EXPECT_TRUE(m_pTrackA->hasReferenceCues(kIdB));
    EXPECT_TRUE(m_pTrackA->getCuePoints().isEmpty() ||
            !m_pTrackA->findHotcueByIndex(0));
    EXPECT_EQ(1.0, get(m_sGroup2, "reference_hotcues"));

    // From then on each deck stays as the user wants it.
    set(m_sGroup2, "reference_hotcues", 0.0);
    press(m_sGroup1, "hotcue_2_set");
    application()->processEvents();
    EXPECT_EQ(0.0, get(m_sGroup2, "reference_hotcues"));

    // Deleting the last one leaves the deck ready for the next.
    press(m_sGroup1, "hotcue_1_clear");
    press(m_sGroup1, "hotcue_2_clear");
    application()->processEvents();
    EXPECT_FALSE(m_pTrackA->hasReferenceCues(kIdB));
    EXPECT_EQ(1.0, get(m_sGroup1, "reference_hotcues"));
    EXPECT_EQ(0.0, get(m_sGroup1, "reference_hotcues_available"));
    EXPECT_EQ(0.0, get(m_sGroup2, "reference_hotcues_status"));
}

TEST_F(ReferenceHotcuesTest, NothingToSetWithoutAPartner) {
    addCue(m_pTrackA, 100);
    load(m_pMixerDeck1, m_pTrackA);
    set(m_sGroup1, "reference_hotcues", 1.0);
    EXPECT_EQ(-1, firstHotcue(m_sGroup1));
    press(m_sGroup1, "hotcue_1_activate");
    press(m_sGroup1, "hotcue_1_set");
    press(m_sGroup1, "hotcue_1_cueloop");
    press(m_sGroup1, "hotcue_1_clear");
    EXPECT_TRUE(m_pTrackA->getReferenceCues().isEmpty());
    EXPECT_EQ(1, m_pTrackA->getCuePoints().size());
    set(m_sGroup1, "reference_hotcues", 0.0);
    EXPECT_EQ(100, firstHotcue(m_sGroup1));

    // The same track on both decks is no pair either.
    load(m_pMixerDeck2, m_pTrackA);
    EXPECT_EQ(-1.0, get(m_sGroup1, "reference_partner"));
    EXPECT_EQ(-1.0, get(m_sGroup2, "reference_partner"));
}

// A pad that is held down while the deck switches: letting go stops the
// preview all the same.
TEST_F(ReferenceHotcuesTest, SwitchingWhilePreviewing) {
    addCue(m_pTrackA, 100);
    load(m_pMixerDeck1, m_pTrackA);
    load(m_pMixerDeck2, m_pTrackB);
    set(m_sGroup1, "hotcue_1_activate", 1.0);
    ProcessBuffer();
    EXPECT_EQ(1.0, get(m_sGroup1, "play"));
    addCue(m_pTrackB, 300, HotcueBank::reference(kIdA));
    application()->processEvents();
    EXPECT_EQ(1.0, get(m_sGroup1, "reference_hotcues"));
    set(m_sGroup1, "hotcue_1_activate", 0.0);
    ProcessBuffer();
    EXPECT_EQ(0.0, get(m_sGroup1, "play"));
    EXPECT_TRUE(m_pTrackA->getReferenceCues().isEmpty());
}

TEST(ReferencesTest, OneNoteInEitherTrackIsEnough) {
    ReferenceData data;
    // Out of 1 into 2, and out of 3 into 1, each written down in track 1 ...
    data.notes = {{1, 2, NoteDirection::Outgoing}, {1, 3, NoteDirection::Incoming}};
    const QList<Reference> expected{
            {2, Relation::In, QString()}, {3, Relation::Out, QString()}};
    EXPECT_EQ(expected, buildReferences(1, data));
    // ... or in the other one.
    data.notes = {{2, 1, NoteDirection::Incoming}, {3, 1, NoteDirection::Outgoing}};
    EXPECT_EQ(expected, buildReferences(1, data));
    // Seen from the other side.
    EXPECT_EQ((QList<Reference>{{1, Relation::Out, QString()}}), buildReferences(2, data));
    EXPECT_EQ((QList<Reference>{{1, Relation::In, QString()}}), buildReferences(3, data));
    EXPECT_TRUE(buildReferences(4, data).isEmpty());
    EXPECT_TRUE(buildReferences(-1, data).isEmpty());
}

TEST(ReferencesTest, HotcuesAloneAreMisc) {
    ReferenceData data;
    data.cues = {{1, 2}, {3, 1}, {1, 4}};
    data.notes = {{1, 4, NoteDirection::Outgoing},
            {1, 5, NoteDirection::Other},
            {1, 5, NoteDirection::Outgoing},
            {1, 1, NoteDirection::Outgoing}};
    EXPECT_EQ((QList<Reference>{{4, Relation::In, QString()},
                      {5, Relation::In, QString()},
                      {2, Relation::Misc, QString()},
                      {3, Relation::Misc, QString()},
                      {5, Relation::Misc, QString()}}),
            buildReferences(1, data));
}

TEST(ReferencesTest, NoTextGetsLost) {
    ReferenceData data;
    data.notes = {{1, 2, NoteDirection::Outgoing}};
    data.texts = {{1, 2, Relation::In, QStringLiteral("in")},
            {1, 2, Relation::Out, QStringLiteral("out")},
            {1, 2, Relation::Misc, QStringLiteral("misc")},
            {1, 3, Relation::In, QStringLiteral("only a text")},
            {1, 4, Relation::In, QString()},
            // Belongs to the list of track 2.
            {2, 1, Relation::Out, QStringLiteral("other side")}};
    EXPECT_EQ((QList<Reference>{{2, Relation::In, QStringLiteral("in")},
                      {2, Relation::Misc, QStringLiteral("misc · out")},
                      {3, Relation::Misc, QStringLiteral("only a text")}}),
            buildReferences(1, data));
}

} // namespace
