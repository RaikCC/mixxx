#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "test/librarytest.h"
#include "track/globaltrackcache.h"
#include "track/note.h"
#include "track/sessionplayedtracks.h"
#include "track/track.h"

using ::testing::UnorderedElementsAre;

class TrackDAOTest : public LibraryTest {
};


TEST_F(TrackDAOTest, detectMovedTracks) {
    TrackDAO& trackDAO = internalCollection()->getTrackDAO();

    QString filename = QStringLiteral("file.mp3");

    mixxx::FileInfo oldFile(QDir(QDir::tempPath() + QStringLiteral("/old/dir1")), filename);
    mixxx::FileInfo newFile(QDir(QDir::tempPath() + QStringLiteral("/new/dir1")), filename);
    mixxx::FileInfo otherFile(QDir(QDir::tempPath() + QStringLiteral("/new")), filename);

    TrackPointer pOldTrack = Track::newTemporary(mixxx::FileAccess(oldFile));
    TrackPointer pNewTrack = Track::newTemporary(mixxx::FileAccess(newFile));
    TrackPointer pOtherTrack = Track::newTemporary(mixxx::FileAccess(otherFile));

    // Arbitrary duration
    pOldTrack->setDuration(135);
    pNewTrack->setDuration(135.7);
    pOtherTrack->setDuration(135.7);

    TrackId oldId = internalCollection()->addTrack(pOldTrack, false);
    TrackId newId = internalCollection()->addTrack(pNewTrack, false);
    internalCollection()->addTrack(pOtherTrack, false);

    // Mark as missing
    QSqlQuery query(dbConnection());
    query.prepare("UPDATE track_locations SET fs_deleted=1 WHERE location=:location");
    query.bindValue(":location", oldFile.location());
    query.exec();

    QList<RelocatedTrack> relocatedTracks;
    QStringList addedTracks(newFile.location());
    bool cancel = false;
    trackDAO.detectMovedTracks(&relocatedTracks, addedTracks, &cancel);

    QSet<TrackId> updatedTrackIds;
    QSet<TrackId> removedTrackIds;
    for (const auto& relocatedTrack : std::as_const(relocatedTracks)) {
        updatedTrackIds.insert(relocatedTrack.updatedTrackRef().getId());
        removedTrackIds.insert(relocatedTrack.deletedTrackId());
    }

    EXPECT_THAT(updatedTrackIds, UnorderedElementsAre(oldId));
    EXPECT_THAT(removedTrackIds, UnorderedElementsAre(newId));

    QSet<QString> trackLocations = trackDAO.getAllTrackLocations();
    EXPECT_THAT(trackLocations, UnorderedElementsAre(newFile.location(), otherFile.location()));
}

// Regression test for the bug where a BPM-locked track without a beatgrid
// loses its lock when reloaded from the database.
// https://github.com/mixxxdj/mixxx/issues/15196
TEST_F(TrackDAOTest, bpmLockPreservedForTrackWithoutBeats) {
    const mixxx::FileInfo fileInfo(
            QDir(QDir::tempPath()), QStringLiteral("bpmlocked-no-beats.mp3"));
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(fileInfo));
    pTrack->setDuration(135);
    // Lock the BPM although the track has no beatgrid at all.
    pTrack->setBpmLocked(true);
    ASSERT_FALSE(pTrack->getBeats());
    ASSERT_TRUE(pTrack->isBpmLocked());

    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    ASSERT_TRUE(trackId.isValid());

    // Dropping the last reference evicts the track from the cache
    // synchronously (eviction runs as a direct call on this thread), so the
    // lookup below reloads it from the database instead of returning the
    // cached in-memory object whose lock flag was never lost.
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    const TrackPointer pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    EXPECT_FALSE(pReloaded->getBeats());
    EXPECT_TRUE(pReloaded->isBpmLocked());
}

// Round-trip test for the ETA Notes data layer (concept document section 4):
// notes attached to a track must be persisted to the database when the track
// is saved and restored when it is reloaded.
TEST_F(TrackDAOTest, etaNotesPersistedAcrossReload) {
    const mixxx::FileInfo fileInfo(
            QDir(QDir::tempPath()), QStringLiteral("track-with-eta-notes.mp3"));
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(fileInfo));
    pTrack->setDuration(135);

    const auto pos1 = mixxx::audio::FramePos(1000);
    const auto pos2 = mixxx::audio::FramePos(2000);
    QList<NotePointer> notes;
    notes.append(NotePointer(
            new Note(pos1, QStringLiteral("intro: 8 bars"), TrackId())));
    notes.append(NotePointer(
            new Note(pos2, QStringLiteral("drop"), TrackId())));
    pTrack->setNotes(notes);

    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    ASSERT_TRUE(trackId.isValid());

    // Dropping the last reference evicts the track from the cache synchronously,
    // so the lookup below reloads it from the database instead of returning the
    // cached in-memory object.
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    const TrackPointer pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    const QList<NotePointer> reloadedNotes = pReloaded->getNotes();
    ASSERT_EQ(2, reloadedNotes.size());
    // Notes are returned ordered by position (see NotesDAO::getNotesForTrack).
    EXPECT_EQ(pos1, reloadedNotes.at(0)->getPosition());
    EXPECT_EQ(QStringLiteral("intro: 8 bars"), reloadedNotes.at(0)->getContent());
    EXPECT_EQ(pos2, reloadedNotes.at(1)->getPosition());
    EXPECT_EQ(QStringLiteral("drop"), reloadedNotes.at(1)->getContent());
    // No reference track set -> the note refers to its own track.
    EXPECT_FALSE(reloadedNotes.at(0)->getRefTrackId().isValid());
    // Persisted notes are no longer dirty after the reload.
    EXPECT_FALSE(reloadedNotes.at(0)->isDirty());
}

TEST_F(TrackDAOTest, noteDirectionPersistedAcrossReload) {
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(mixxx::FileInfo(
            QDir(QDir::tempPath()), QStringLiteral("track-with-directions.mp3"))));
    pTrack->setDuration(135);
    const TrackId refTrackId(QVariant(4711));
    pTrack->setNotes({NotePointer(new Note(mixxx::audio::FramePos(1000),
                              QStringLiteral("in"),
                              refTrackId,
                              NoteDirection::Incoming)),
            NotePointer(new Note(
                    mixxx::audio::FramePos(2000), QStringLiteral("other"), refTrackId))});
    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    TrackPointer pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    QList<NotePointer> notes = pReloaded->getNotes();
    ASSERT_EQ(2, notes.size());
    EXPECT_EQ(NoteDirection::Incoming, notes.at(0)->getDirection());
    EXPECT_EQ(NoteDirection::Other, notes.at(1)->getDirection());

    // Changing only the direction is a change.
    notes.at(1)->setDirection(NoteDirection::Outgoing);
    EXPECT_TRUE(pReloaded->isDirty());
    notes.clear();
    pReloaded.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());
    pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    EXPECT_EQ(NoteDirection::Outgoing, pReloaded->getNotes().at(1)->getDirection());
}

TEST_F(TrackDAOTest, referenceCuesPersistedAcrossReload) {
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(mixxx::FileInfo(
            QDir(QDir::tempPath()), QStringLiteral("track-with-references.mp3"))));
    pTrack->setDuration(135);
    const TrackId partner1(QVariant(4711));
    const TrackId partner2(QVariant(4712));
    const auto add = [&pTrack](double frame, const mixxx::HotcueBank& bank) {
        return pTrack->createAndAddCue(mixxx::CueType::HotCue,
                0,
                mixxx::audio::FramePos(frame),
                mixxx::audio::FramePos(),
                mixxx::RgbColor(0x123456),
                bank);
    };
    // Three times the same number.
    add(1000, mixxx::HotcueBank());
    add(2000, mixxx::HotcueBank::reference(partner1))->setLabel(QStringLiteral("Drop"));
    add(3000, mixxx::HotcueBank::reference(partner2));
    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    TrackPointer pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    ASSERT_EQ(1, pReloaded->getCuePoints().size());
    EXPECT_EQ(mixxx::audio::FramePos(1000),
            pReloaded->getCuePoints().at(0)->getPosition());
    ASSERT_EQ(2, pReloaded->getReferenceCues().size());
    CuePointer pCue = pReloaded->findHotcueByIndex(
            0, mixxx::HotcueBank::reference(partner1));
    ASSERT_TRUE(pCue);
    EXPECT_EQ(mixxx::audio::FramePos(2000), pCue->getPosition());
    EXPECT_EQ(QStringLiteral("Drop"), pCue->getLabel());
    EXPECT_EQ(mixxx::RgbColor(0x123456), pCue->getColor());
    EXPECT_EQ(mixxx::CueType::HotCue, pCue->getType());

    // Move one, delete the other.
    pCue->setStartPosition(mixxx::audio::FramePos(2500));
    pReloaded->removeCue(pReloaded->findHotcueByIndex(
            0, mixxx::HotcueBank::reference(partner2)));
    pCue.reset();
    pReloaded.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());
    pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    ASSERT_EQ(1, pReloaded->getReferenceCues().size());
    EXPECT_EQ(mixxx::audio::FramePos(2500),
            pReloaded->getReferenceCues().at(0)->getPosition());
    EXPECT_EQ(1, pReloaded->getCuePoints().size());

    // What the recommendations read, from the side of the partner.
    using namespace mixxx::recommendations;
    const ReferencesDAO& dao = internalCollection()->getReferencesDAO();
    ReferenceData data = dao.getReferencesOfTrack(partner1);
    ASSERT_EQ(1, data.cues.size());
    EXPECT_EQ(trackId.toVariant().toInt(), data.cues.at(0).trackId);
    EXPECT_EQ(4711, data.cues.at(0).refTrackId);
    EXPECT_TRUE(dao.getReferencesOfTrack(partner2).cues.isEmpty());

    // Texts are replaced, and an empty one is none.
    EXPECT_TRUE(dao.saveText(partner1, trackId, Relation::In, QStringLiteral("a")));
    EXPECT_TRUE(dao.saveText(partner1, trackId, Relation::In, QStringLiteral("b")));
    EXPECT_TRUE(dao.saveText(partner1, trackId, Relation::Out, QStringLiteral("c")));
    EXPECT_TRUE(dao.saveText(partner1, trackId, Relation::Out, QString()));
    data = dao.getReferencesOfTrack(partner1);
    ASSERT_EQ(1, data.texts.size());
    EXPECT_EQ(Relation::In, data.texts.at(0).relation);
    EXPECT_EQ(QStringLiteral("b"), data.texts.at(0).content);
}

// Round-trip test for the phrases (src/track/phrase.h): they must be persisted
// when the track is saved and restored when it is reloaded, and a phrase that
// was removed from the track must disappear from the database.
TEST_F(TrackDAOTest, phrasesPersistedAcrossReload) {
    const mixxx::FileInfo fileInfo(
            QDir(QDir::tempPath()), QStringLiteral("track-with-phrases.mp3"));
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(fileInfo));
    pTrack->setDuration(135);

    const auto start1 = mixxx::audio::FramePos(1000);
    const auto end1 = mixxx::audio::FramePos(2000);
    const auto start2 = mixxx::audio::FramePos(2000);
    const auto end2 = mixxx::audio::FramePos(3500.5);
    QList<PhrasePointer> phrases;
    // Appended out of order: the reload returns them ordered by position.
    phrases.append(PhrasePointer(
            new Phrase(mixxx::PhraseType::Drop, start2, end2)));
    phrases.append(PhrasePointer(
            new Phrase(mixxx::PhraseType::Buildup, start1, end1)));
    pTrack->setPhrases(phrases);

    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    ASSERT_TRUE(trackId.isValid());

    // Dropping the last reference evicts the track from the cache synchronously,
    // so the lookup below reloads it from the database instead of returning the
    // cached in-memory object.
    phrases.clear();
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    TrackPointer pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    QList<PhrasePointer> reloaded = pReloaded->getPhrases();
    ASSERT_EQ(2, reloaded.size());
    EXPECT_EQ(mixxx::PhraseType::Buildup, reloaded.at(0)->getType());
    EXPECT_EQ(start1, reloaded.at(0)->getStartPosition());
    EXPECT_EQ(end1, reloaded.at(0)->getEndPosition());
    EXPECT_EQ(mixxx::PhraseType::Drop, reloaded.at(1)->getType());
    EXPECT_EQ(start2, reloaded.at(1)->getStartPosition());
    EXPECT_EQ(end2, reloaded.at(1)->getEndPosition());
    EXPECT_EQ(mixxx::PhraseSource::Manual, reloaded.at(0)->getSource());
    EXPECT_FALSE(reloaded.at(0)->isDirty());

    // Change one phrase and remove the other, then save by evicting again.
    reloaded.at(0)->setType(mixxx::PhraseType::Breakdown);
    reloaded.removeAt(1);
    pReloaded->setPhrases(reloaded);
    reloaded.clear();
    pReloaded.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    reloaded = pReloaded->getPhrases();
    ASSERT_EQ(1, reloaded.size());
    EXPECT_EQ(mixxx::PhraseType::Breakdown, reloaded.at(0)->getType());
    EXPECT_EQ(start1, reloaded.at(0)->getStartPosition());
}

// A phrase may start in front of the track. Such a position has to survive
// the database, including the one that the legacy position encoding reads as
// "no position" (engine sample position -1).
TEST_F(TrackDAOTest, phrasesInFrontOfTheTrackPersisted) {
    const mixxx::FileInfo fileInfo(
            QDir(QDir::tempPath()), QStringLiteral("track-with-early-phrases.mp3"));
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(fileInfo));
    pTrack->setDuration(135);

    const auto start1 = mixxx::audio::FramePos(-5000);
    const auto end1 = mixxx::audio::FramePos(-0.5); // engine sample position -1
    const auto start2 = mixxx::audio::FramePos(-0.5);
    const auto end2 = mixxx::audio::FramePos(4000);
    pTrack->setPhrases({PhrasePointer(new Phrase(mixxx::PhraseType::Intro, start1, end1)),
            PhrasePointer(new Phrase(mixxx::PhraseType::Groove, start2, end2))});

    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    ASSERT_TRUE(trackId.isValid());
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    const TrackPointer pReloaded = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pReloaded);
    const QList<PhrasePointer> reloaded = pReloaded->getPhrases();
    ASSERT_EQ(2, reloaded.size());
    EXPECT_EQ(start1, reloaded.at(0)->getStartPosition());
    EXPECT_EQ(end2, reloaded.at(1)->getEndPosition());
    // FramePos::toEngineSamplePos() moves exactly this one position by a
    // ten-thousandth of a sample, so that the legacy encoding does not take
    // it for "no position". It comes back that tiny bit off, but it comes back.
    EXPECT_NEAR(end1.value(), reloaded.at(0)->getEndPosition().value(), 0.001);
    EXPECT_NEAR(start2.value(), reloaded.at(1)->getStartPosition().value(), 0.001);
}

// Loading a track sets the number of plays before the played flag. The check
// mark of the session must not take that for "not played".
TEST_F(TrackDAOTest, replayGainOffsetPersistedAcrossReload) {
    const mixxx::FileInfo fileInfo(
            QDir(QDir::tempPath()), QStringLiteral("replaygain-offset.mp3"));
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(fileInfo));
    pTrack->setDuration(135);
    pTrack->setReplayGain(mixxx::ReplayGain(0.5, 0.9f));
    pTrack->setReplayGainOffset(-0.5);
    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    ASSERT_TRUE(trackId.isValid());
    pTrack.reset();

    pTrack = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pTrack);
    EXPECT_DOUBLE_EQ(0.5, pTrack->getReplayGain().getRatio());
    EXPECT_DOUBLE_EQ(-0.5, pTrack->getReplayGainOffset());
    pTrack->setReplayGainOffset(1.5);
    ASSERT_EQ(TrackCollectionManager::SaveTrackResult::Saved,
            trackCollectionManager()->saveTrack(pTrack));
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    // The measured value on disk is not touched by the offset
    QSqlQuery query(dbConnection());
    ASSERT_TRUE(query.exec(QStringLiteral(
            "SELECT replaygain, replaygain_offset FROM library")));
    ASSERT_TRUE(query.next());
    EXPECT_DOUBLE_EQ(0.5, query.value(0).toDouble());
    EXPECT_DOUBLE_EQ(1.5, query.value(1).toDouble());

    pTrack = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pTrack);
    EXPECT_DOUBLE_EQ(1.5, pTrack->getReplayGainOffset());
}

TEST_F(TrackDAOTest, sessionPlayedSurvivesReloadingTheTrack) {
    auto& session = SessionPlayedTracks::instance();
    const mixxx::FileInfo fileInfo(
            QDir(QDir::tempPath()), QStringLiteral("played-in-session.mp3"));
    TrackPointer pTrack = Track::newTemporary(mixxx::FileAccess(fileInfo));
    pTrack->setDuration(135);
    const TrackId trackId = internalCollection()->addTrack(pTrack, false);
    ASSERT_TRUE(trackId.isValid());
    pTrack.reset();

    pTrack = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pTrack);
    EXPECT_FALSE(session.contains(trackId));
    pTrack->updatePlayCounter();
    EXPECT_TRUE(session.contains(trackId));
    ASSERT_EQ(TrackCollectionManager::SaveTrackResult::Saved,
            trackCollectionManager()->saveTrack(pTrack));
    pTrack.reset();
    ASSERT_TRUE(GlobalTrackCacheLocker().isEmpty());

    pTrack = internalCollection()->getTrackById(trackId);
    ASSERT_TRUE(pTrack);
    EXPECT_TRUE(pTrack->getPlayCounter().isPlayed());
    EXPECT_TRUE(session.contains(trackId));

    // By hand it still goes away.
    pTrack->resetPlayCounter();
    EXPECT_FALSE(session.contains(trackId));
}
