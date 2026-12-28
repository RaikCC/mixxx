#include "library/dao/referencesdao.h"

#include <QSqlQuery>
#include <QStringList>
#include <QVariant>

#include "library/dao/cuedao.h"
#include "library/dao/notesdao.h"
#include "library/queryutil.h"

using mixxx::recommendations::ReferenceData;
using mixxx::recommendations::Relation;

namespace {

Relation relationFromInt(int value) {
    switch (value) {
    case static_cast<int>(Relation::In):
        return Relation::In;
    case static_cast<int>(Relation::Out):
        return Relation::Out;
    }
    return Relation::Misc;
}

} // anonymous namespace

ReferenceData ReferencesDAO::getReferencesOfTrack(TrackId trackId) const {
    ReferenceData data;
    if (!trackId.isValid()) {
        return data;
    }
    QSqlQuery query(m_database);
    query.setForwardOnly(true);
    const auto select = [&](const QString& statement) {
        query.prepare(statement);
        query.bindValue(QStringLiteral(":id"), trackId.toVariant());
        if (!query.exec()) {
            LOG_FAILED_QUERY(query);
            return false;
        }
        return true;
    };
    if (select(QStringLiteral(
                "SELECT track_id, ref_track_id, direction FROM " NOTE_TABLE
                " WHERE ref_track_id IS NOT NULL AND (track_id=:id OR ref_track_id=:id)"))) {
        while (query.next()) {
            data.notes.append(ReferenceData::Note{query.value(0).toInt(),
                    query.value(1).toInt(),
                    noteDirectionFromInt(query.value(2).toInt())});
        }
    }
    if (select(QStringLiteral(
                "SELECT DISTINCT track_id, ref_track_id FROM " REFERENCE_CUE_TABLE
                " WHERE track_id=:id OR ref_track_id=:id"))) {
        while (query.next()) {
            data.cues.append(ReferenceData::Cue{
                    query.value(0).toInt(), query.value(1).toInt()});
        }
    }
    if (select(QStringLiteral(
                "SELECT track_id, ref_track_id, relation, content FROM " REFERENCE_TEXT_TABLE
                " WHERE track_id=:id"))) {
        while (query.next()) {
            data.texts.append(ReferenceData::Text{query.value(0).toInt(),
                    query.value(1).toInt(),
                    relationFromInt(query.value(2).toInt()),
                    query.value(3).toString()});
        }
    }
    return data;
}

bool ReferencesDAO::saveText(TrackId trackId,
        TrackId refTrackId,
        Relation relation,
        const QString& content) const {
    VERIFY_OR_DEBUG_ASSERT(trackId.isValid() && refTrackId.isValid()) {
        return false;
    }
    QSqlQuery query(m_database);
    if (content.isEmpty()) {
        query.prepare(QStringLiteral(
                "DELETE FROM " REFERENCE_TEXT_TABLE
                " WHERE track_id=:track_id AND ref_track_id=:ref_track_id "
                "AND relation=:relation"));
    } else {
        query.prepare(QStringLiteral(
                "INSERT OR REPLACE INTO " REFERENCE_TEXT_TABLE
                " (track_id, ref_track_id, relation, content)"
                " VALUES (:track_id, :ref_track_id, :relation, :content)"));
        query.bindValue(QStringLiteral(":content"), content);
    }
    query.bindValue(QStringLiteral(":track_id"), trackId.toVariant());
    query.bindValue(QStringLiteral(":ref_track_id"), refTrackId.toVariant());
    query.bindValue(QStringLiteral(":relation"), static_cast<int>(relation));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}

bool ReferencesDAO::deleteTextsForTracks(const QList<TrackId>& trackIds) const {
    QStringList idList;
    for (const auto& trackId : trackIds) {
        idList << trackId.toString();
    }
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM " REFERENCE_TEXT_TABLE
                                 " WHERE track_id in (%1)")
                          .arg(idList.join(QChar(','))));
    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    return true;
}
