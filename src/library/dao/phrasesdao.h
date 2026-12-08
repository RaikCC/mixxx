#pragma once

#include "library/dao/dao.h"
#include "track/phrase.h"
#include "track/trackid.h"

#define PHRASE_TABLE "track_phrases"

/// Persistence of a track's phrases (see src/track/phrase.h), modeled on
/// NotesDAO.
class PhrasesDAO : public DAO {
  public:
    ~PhrasesDAO() override = default;

    QList<PhrasePointer> getPhrasesForTrack(TrackId trackId) const;

    void saveTrackPhrases(TrackId trackId, const QList<PhrasePointer>& phraseList) const;
    bool deletePhrasesForTrack(TrackId trackId) const;
    bool deletePhrasesForTracks(const QList<TrackId>& trackIds) const;

  private:
    bool savePhrase(TrackId trackId, Phrase* pPhrase) const;
};
