#pragma once

#include "library/dao/dao.h"
#include "track/cue.h"
#include "track/trackid.h"

#define CUE_TABLE "cues"
#define REFERENCE_CUE_TABLE "track_reference_cues"

class Cue;

class CueDAO : public DAO {
  public:
    ~CueDAO() override = default;

    QList<CuePointer> getCuesForTrack(TrackId trackId) const;

    void saveTrackCues(TrackId trackId, const QList<CuePointer>& cueList) const;
    bool deleteCuesForTrack(TrackId trackId) const;
    /// Including the reference hotcues.
    bool deleteCuesForTracks(const QList<TrackId>& trackIds) const;

    /// The reference hotcues (see track/hotcuebank.h) have a table of their
    /// own: for Mixxx versions that do not know them they would be ordinary
    /// hotcues with duplicate numbers.
    QList<CuePointer> getReferenceCuesForTrack(TrackId trackId) const;
    void saveTrackReferenceCues(TrackId trackId, const QList<CuePointer>& cueList) const;

  private:
    QList<CuePointer> getCues(const QString& table, TrackId trackId) const;
    void saveCues(const QString& table,
            TrackId trackId,
            const QList<CuePointer>& cueList) const;
    bool deleteCues(const QString& table, const QList<TrackId>& trackIds) const;
    bool saveCue(TrackId trackId, Cue* pCue) const;
};
