#include "companion/companionsync.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlQuery>

#include "test/librarytest.h"
#include "track/beats.h"
#include "track/cue.h"
#include "track/note.h"
#include "track/phrase.h"
#include "track/track.h"

using mixxx::CompanionSync;
using mixxx::audio::FramePos;

namespace {

const mixxx::audio::SampleRate kSampleRate(44100);
/// 120 BPM: a beat every 22050 frames
constexpr double kBeat = 22050;
constexpr double kOldFirstBeat = 1000;
/// The correction: 5 ms. The beats of a grid always start on a whole frame.
constexpr double kShift = 220;

mixxx::BeatsPointer grid(double firstBeat) {
    return mixxx::Beats::fromConstTempo(kSampleRate, FramePos(firstBeat), mixxx::Bpm(120));
}

} // namespace

class CompanionSyncTest : public LibraryTest {
  protected:
    void SetUp() override {
        setCommand(QStringLiteral("true"));
        const TrackPointer pTrack = getOrAddTrackByLocation(
                getTestDir().filePath(QStringLiteral("sine-30.wav")));
        ASSERT_TRUE(pTrack);
        m_trackId = pTrack->getId();
        ASSERT_TRUE(pTrack->trySetBeats(grid(kOldFirstBeat)));
        // One hotcue on a beat, one placed by ear
        pTrack->createAndAddCue(mixxx::CueType::HotCue,
                0,
                FramePos(kOldFirstBeat + 4 * kBeat),
                mixxx::audio::kInvalidFramePos);
        pTrack->createAndAddCue(mixxx::CueType::HotCue,
                1,
                FramePos(kOldFirstBeat + 4.5 * kBeat),
                mixxx::audio::kInvalidFramePos);
        pTrack->setPhrases({PhrasePointer(new Phrase(mixxx::PhraseType::Intro,
                FramePos(kOldFirstBeat),
                FramePos(kOldFirstBeat + 8 * kBeat)))});
        pTrack->setBpmLocked(true);
        trackCollectionManager()->saveTrack(pTrack);
    }

    void setCommand(const QString& command) {
        config()->setValue(ConfigKey("[Companion]", "SyncCommand"), command);
    }

    QString filePath() const {
        return CompanionSync::beatgridsFilePath(config()->getSettingsPath());
    }

    QJsonObject order(const QVariant& trackId, const QByteArray& beats, bool locked) const {
        const double start = (kOldFirstBeat + kShift + 8 * kBeat) * 2;
        return {{"track_id", trackId.toInt()},
                {"objekt", "abc"},
                {"nr", 7},
                {"erledigt", false},
                {"inhalt",
                        QJsonObject{{"beats", QString::fromLatin1(beats.toBase64())},
                                {"beats_version", "BeatGrid-2.0"},
                                {"beats_sub_version", ""},
                                {"bpm", 120},
                                {"bpm_lock", locked ? 1 : 0},
                                {"downbeat_position", -1},
                                {"phrasen",
                                        QJsonArray{QJsonObject{{"type", 12},
                                                {"position", start},
                                                {"end_position", start + 32 * kBeat * 2},
                                                {"source", 0}}}}}}};
    }

    void writeOrders(const QJsonArray& orders) {
        QFile file(filePath());
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonObject{{"auftraege", orders}}).toJson());
    }

    QJsonArray readOrders() const {
        QFile file(filePath());
        return file.open(QIODevice::ReadOnly)
                ? QJsonDocument::fromJson(file.readAll()).object().value("auftraege").toArray()
                : QJsonArray();
    }

    QVariant inDatabase(const QString& sql) const {
        QSqlQuery query(internalCollection()->database());
        return query.exec(sql) && query.next() ? query.value(0) : QVariant();
    }

    TrackId m_trackId;
};

TEST_F(CompanionSyncTest, MarkersFollowTheNewGrid) {
    const QByteArray newBeats = grid(kOldFirstBeat + kShift)->toByteArray();
    writeOrders({order(m_trackId.toVariant(), newBeats, true)});
    EXPECT_EQ(1, CompanionSync(config()).applyBeatgrids(trackCollectionManager()));

    // Not what is in memory counts but what the sync program will find.
    EXPECT_EQ(newBeats, inDatabase("SELECT beats FROM library").toByteArray());
    EXPECT_EQ(1, inDatabase("SELECT bpm_lock FROM library").toInt());
    EXPECT_DOUBLE_EQ((kOldFirstBeat + kShift + 4 * kBeat) * 2,
            inDatabase("SELECT position FROM cues WHERE hotcue=0").toDouble());
    EXPECT_DOUBLE_EQ((kOldFirstBeat + 4.5 * kBeat) * 2,
            inDatabase("SELECT position FROM cues WHERE hotcue=1").toDouble());
    EXPECT_EQ(1, inDatabase("SELECT count(*) FROM track_phrases").toInt());
    EXPECT_EQ(12, inDatabase("SELECT type FROM track_phrases").toInt());
    EXPECT_DOUBLE_EQ((kOldFirstBeat + kShift + 8 * kBeat) * 2,
            inDatabase("SELECT position FROM track_phrases").toDouble());

    const QJsonArray orders = readOrders();
    ASSERT_EQ(1, orders.size());
    EXPECT_TRUE(orders.at(0).toObject().value("erledigt").toBool());
    EXPECT_EQ(7, orders.at(0).toObject().value("nr").toInt());
    // Once is enough.
    EXPECT_EQ(0, CompanionSync(config()).applyBeatgrids(trackCollectionManager()));
}

TEST_F(CompanionSyncTest, TheLockComesFromTheServer) {
    writeOrders({order(m_trackId.toVariant(), grid(kOldFirstBeat + kShift)->toByteArray(), false)});
    EXPECT_EQ(1, CompanionSync(config()).applyBeatgrids(trackCollectionManager()));
    EXPECT_EQ(0, inDatabase("SELECT bpm_lock FROM library").toInt());
}

TEST_F(CompanionSyncTest, WhatCannotBeAppliedStaysInTheFile) {
    const QByteArray oldBeats = inDatabase("SELECT beats FROM library").toByteArray();
    writeOrders({order(4711, grid(5)->toByteArray(), false),
            order(m_trackId.toVariant(), QByteArray("not a beatgrid"), false)});
    EXPECT_EQ(0, CompanionSync(config()).applyBeatgrids(trackCollectionManager()));
    EXPECT_EQ(oldBeats, inDatabase("SELECT beats FROM library").toByteArray());
    EXPECT_EQ(1, inDatabase("SELECT bpm_lock FROM library").toInt());
    for (const auto& value : readOrders()) {
        EXPECT_FALSE(value.toObject().value("erledigt").toBool());
    }
}

TEST_F(CompanionSyncTest, NothingHappensWithoutACommand) {
    setCommand(QString());
    writeOrders({order(m_trackId.toVariant(), grid(kOldFirstBeat + kShift)->toByteArray(), false)});
    CompanionSync sync(config());
    EXPECT_FALSE(sync.isEnabled());
    EXPECT_EQ(0, sync.applyBeatgrids(trackCollectionManager()));
    EXPECT_EQ(CompanionSync::Status::Off, sync.run().status);
}

TEST_F(CompanionSyncTest, ReadsTheLastLineOfTheAnswer) {
    auto result = CompanionSync::parseOutput(
            "3 tracks\n{\"status\": \"ok\", \"meldung\": \"\", \"bericht\": \"3 sent\"}\n");
    EXPECT_EQ(CompanionSync::Status::Ok, result.status);
    EXPECT_TRUE(result.message.isEmpty());
    EXPECT_EQ(QString("3 sent"), result.summary);
    result = CompanionSync::parseOutput("{\"status\": \"offline\", \"meldung\": \"kein Netz\"}");
    EXPECT_EQ(CompanionSync::Status::Offline, result.status);
    EXPECT_EQ(QString("kein Netz"), result.message);
    for (const char* broken : {"", "Traceback\n  boom", "{\"status\": \"fehler\"}"}) {
        result = CompanionSync::parseOutput(broken);
        EXPECT_EQ(CompanionSync::Status::Failed, result.status);
        EXPECT_FALSE(result.message.isEmpty());
    }
}

TEST_F(CompanionSyncTest, TellsTheProgramWhichDatabaseIsMeant) {
    const QString scriptPath = QDir(config()->getSettingsPath()).filePath("sync.sh");
    QFile script(scriptPath);
    ASSERT_TRUE(script.open(QIODevice::WriteOnly));
    script.write("printf '{\"status\": \"ok\", \"meldung\": \"%s\"}' \"$*\"\n");
    script.close();
    setCommand(QStringLiteral("sh \"%1\" --config x").arg(scriptPath));
    const auto result = CompanionSync(config()).run();
    EXPECT_EQ(CompanionSync::Status::Ok, result.status);
    EXPECT_EQ(QStringLiteral("--config x --mixxx-db ") +
                    QDir(config()->getSettingsPath()).filePath("mixxxdb.sqlite"),
            result.message);
}

TEST_F(CompanionSyncTest, AProgramThatHangsIsStopped) {
    const QString scriptPath = QDir(config()->getSettingsPath()).filePath("hang.sh");
    QFile script(scriptPath);
    ASSERT_TRUE(script.open(QIODevice::WriteOnly));
    script.write("exec sleep 60\n");
    script.close();
    setCommand(QStringLiteral("sh \"%1\"").arg(scriptPath));
    QElapsedTimer timer;
    timer.start();
    const auto result = CompanionSync(config()).run(200);
    EXPECT_EQ(CompanionSync::Status::Failed, result.status);
    EXPECT_FALSE(result.message.isEmpty());
    EXPECT_LT(timer.elapsed(), 10000);
}

TEST_F(CompanionSyncTest, AMissingProgramDoesNotStopMixxx) {
    setCommand(QStringLiteral("/does/not/exist"));
    EXPECT_EQ(CompanionSync::Status::Failed, CompanionSync(config()).run().status);

    CompanionSync sync(config());
    QSignalSpy spy(&sync, &CompanionSync::finished);
    sync.start();
    EXPECT_TRUE(spy.count() == 1 || spy.wait(5000));
    EXPECT_EQ(1, spy.count());
}
