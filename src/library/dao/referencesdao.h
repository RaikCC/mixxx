#pragma once

#include <QList>
#include <QString>

#include "library/dao/dao.h"
#include "library/recommendations/references.h"
#include "track/trackid.h"

#define REFERENCE_TEXT_TABLE "track_reference_texts"

/// What the tab "References" of the recommendations needs from the database.
/// The notes and hotcues belong to their tracks (NotesDAO, CueDAO) and are
/// only read here. The texts, the "Reference Notes", belong to nobody else.
class ReferencesDAO : public DAO {
  public:
    ~ReferencesDAO() override = default;

    /// Everything that has to do with this track, in either direction.
    mixxx::recommendations::ReferenceData getReferencesOfTrack(TrackId trackId) const;

    /// An empty text removes it.
    bool saveText(TrackId trackId,
            TrackId refTrackId,
            mixxx::recommendations::Relation relation,
            const QString& content) const;
    bool deleteTextsForTracks(const QList<TrackId>& trackIds) const;
};
