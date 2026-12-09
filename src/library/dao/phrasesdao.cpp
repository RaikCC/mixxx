#include "library/dao/phrasesdao.h"

#include <QSqlQuery>
#include <QSqlRecord>
#include <QVariant>
#include <QtDebug>

#include "library/queryutil.h"
#include "util/assert.h"
#include "util/db/fwdsqlquery.h"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger = mixxx::Logger("PhrasesDAO");

PhrasePointer phraseFromRow(const QSqlRecord& row) {
    const auto id = DbId(row.value(row.indexOf("id")));
    // Not fromEngineSamplePosMaybeInvalid(): that reads the legacy "-1" as
    // "no position". A phrase may start in front of the track, so -1 is a
    // position like any other here.
    const auto startPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            row.value(row.indexOf("position")).toDouble());
    const auto endPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            row.value(row.indexOf("end_position")).toDouble());
    if (!startPosition.isValid() || !endPosition.isValid() ||
            startPosition >= endPosition) {
        kLogger.warning()
                << "Ignoring phrase" << id << "with an invalid range";
        return {};
    }
    bool typeOk = false;
    const mixxx::PhraseType type = mixxx::phraseTypeFromInt(
            row.value(row.indexOf("type")).toInt(), &typeOk);
    if (!typeOk) {
        // Written by a newer version that knows more types. The row is kept
        // and shown as the fallback type: skipping it would make
        // saveTrackPhrases() delete it as an orphan on the next save.
        kLogger.warning()
                << "Phrase" << id << "has an unknown type, showing it as"
                << mixxx::phraseTypeName(type);
    }
    const auto source =
            row.value(row.indexOf("source")).toInt() ==
                            static_cast<int>(mixxx::PhraseSource::Analyzed)
                    ? mixxx::PhraseSource::Analyzed
                    : mixxx::PhraseSource::Manual;
    return PhrasePointer(new Phrase(id, type, startPosition, endPosition, source));
}

} // namespace

QList<PhrasePointer> PhrasesDAO::getPhrasesForTrack(TrackId trackId) const {
    QList<PhrasePointer> phrases;

    FwdSqlQuery query(
            m_database,
            QStringLiteral("SELECT * FROM " PHRASE_TABLE
                           " WHERE track_id=:id ORDER BY position"));
    DEBUG_ASSERT(
            query.isPrepared() &&
            !query.hasError());
    query.bindValue(":id", trackId);
    if (!query.execPrepared()) {
        kLogger.warning()
                << "Failed to load phrases of track"
                << trackId;
        DEBUG_ASSERT(!"failed query");
        return phrases;
    }
    while (query.next()) {
        PhrasePointer pPhrase = phraseFromRow(query.record());
        if (!pPhrase) {
            continue;
        }
        phrases.push_back(pPhrase);
    }
    return phrases;
}

bool PhrasesDAO::deletePhrasesForTrack(TrackId trackId) const {
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM " PHRASE_TABLE " WHERE track_id=:track_id"));
    query.bindValue(":track_id", trackId.toVariant());
    if (query.exec()) {
        return true;
    } else {
        LOG_FAILED_QUERY(query);
    }
    return false;
}

bool PhrasesDAO::deletePhrasesForTracks(const QList<TrackId>& trackIds) const {
    QStringList idList;
    for (const auto& trackId : trackIds) {
        idList << trackId.toString();
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM " PHRASE_TABLE " WHERE track_id in (%1)")
                          .arg(idList.join(",")));
    if (query.exec()) {
        return true;
    } else {
        LOG_FAILED_QUERY(query);
    }
    return false;
}

bool PhrasesDAO::savePhrase(TrackId trackId, Phrase* pPhrase) const {
    VERIFY_OR_DEBUG_ASSERT(pPhrase) {
        return false;
    }

    QSqlQuery query(m_database);
    if (pPhrase->getId().isValid()) {
        // Update phrase
        query.prepare(QStringLiteral("UPDATE " PHRASE_TABLE " SET "
                                     "track_id=:track_id,"
                                     "type=:type,"
                                     "position=:position,"
                                     "end_position=:end_position,"
                                     "source=:source"
                                     " WHERE id=:id"));
        query.bindValue(":id", pPhrase->getId().toVariant());
    } else {
        // New phrase
        query.prepare(QStringLiteral(
                "INSERT INTO " PHRASE_TABLE
                " (track_id, type, position, end_position, source)"
                " VALUES (:track_id, :type, :position, :end_position, :source)"));
    }

    query.bindValue(":track_id", trackId.toVariant());
    query.bindValue(":type", static_cast<int>(pPhrase->getType()));
    query.bindValue(":position",
            pPhrase->getStartPosition().toEngineSamplePos());
    query.bindValue(":end_position",
            pPhrase->getEndPosition().toEngineSamplePos());
    query.bindValue(":source", static_cast<int>(pPhrase->getSource()));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    if (!pPhrase->getId().isValid()) {
        // New phrase
        const auto newId = DbId(query.lastInsertId());
        DEBUG_ASSERT(newId.isValid());
        pPhrase->setId(newId);
    }
    DEBUG_ASSERT(pPhrase->getId().isValid());
    pPhrase->setDirty(false);
    return true;
}

void PhrasesDAO::saveTrackPhrases(
        TrackId trackId,
        const QList<PhrasePointer>& phraseList) const {
    DEBUG_ASSERT(trackId.isValid());
    QStringList phraseIds;
    phraseIds.reserve(phraseList.size());
    for (const auto& pPhrase : phraseList) {
        // New phrases (without an id) must always be marked as dirty
        DEBUG_ASSERT(pPhrase->getId().isValid() || pPhrase->isDirty());
        if (pPhrase->isDirty()) {
            savePhrase(trackId, pPhrase.get());
        }
        // After saving each phrase must have a valid id
        VERIFY_OR_DEBUG_ASSERT(pPhrase->getId().isValid()) {
            continue;
        }
        phraseIds.append(pPhrase->getId().toString());
    }

    // Delete orphaned phrases
    FwdSqlQuery query(
            m_database,
            QStringLiteral("DELETE FROM " PHRASE_TABLE
                           " WHERE track_id=:track_id AND id NOT IN (%1)")
                    .arg(phraseIds.join(QChar(','))));
    DEBUG_ASSERT(
            query.isPrepared() &&
            !query.hasError());
    query.bindValue(":track_id", trackId);
    if (!query.execPrepared()) {
        kLogger.warning()
                << "Failed to delete orphaned phrases of track"
                << trackId;
        DEBUG_ASSERT(!"failed query");
        return;
    }
    if (query.numRowsAffected() > 0) {
        kLogger.debug()
                << "Deleted"
                << query.numRowsAffected()
                << "orphaned phrase(s) of track"
                << trackId;
    }
}
