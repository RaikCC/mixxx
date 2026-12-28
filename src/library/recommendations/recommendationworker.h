#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <atomic>
#include <memory>
#include <optional>

#include "library/coverart.h"
#include "library/recommendations/phraseatlas.h"
#include "library/recommendations/phraseblocks.h"
#include "util/db/dbconnectionpooler.h"

namespace mixxx {



namespace recommendations {

/// What the list shows about a track.
struct TrackInfo {
    int trackId{-1};
    QString artist;
    QString title;
    QString location;
    QString keyText;
    int keyId{0};
    double bpm{0.0};
    double sampleRate{0.0};
    CoverInfo cover;
    /// The whole track, for the schematic view.
    QList<PhraseSpan> blocks;
};

struct Candidate {
    TrackInfo track;
    PhraseBlock intro;
    BlockMatch match;
};

/// One block one can mix out of, with the intros that suit it, best first.
struct SourceGroup {
    PhraseBlock block;
    bool isGrooveFallback{false};
    /// False if no phrase of the block is in the atlas.
    bool hasVectors{false};
    QList<Candidate> candidates;
};

struct Recommendations {
    PhraseAtlas::Status atlasStatus{PhraseAtlas::Status::NotLoaded};
    QString atlasPath;
    int trackId{-1};
    double sampleRate{0.0};
    QList<SourceGroup> groups;
};

struct RecommendationRequest {
    int serial{0};
    QString atlasPath;
    /// -1: only get everything ready.
    int trackId{-1};
    /// Phrases of the tracks on the decks. They may have been edited and not
    /// been saved yet, so they take precedence over the database.
    QHash<int, QList<PhraseSpan>> livePhrases;
};

/// Does all reading and calculating, in a thread of its own.
class RecommendationWorker : public QObject {
    Q_OBJECT
  public:
    /// `cancel` is set on shutdown only. `latestSerial` lets the worker skip
    /// requests that were superseded while it was busy.
    RecommendationWorker(DbConnectionPoolPtr pDbConnectionPool,
            const std::atomic<bool>& cancel,
            const std::atomic<int>& latestSerial);
    ~RecommendationWorker() override;

    void process(const RecommendationRequest& request);
    /// Emits atlasOutdated() if atlas.py has written new vectors and is done.
    void checkAtlas(const QString& path);
    void saveThumbs(const QString& path, const QByteArray& json);

  signals:
    void atlasLoaded(PhraseAtlas::Status status, const QHash<PhraseKey, int>& index);
    void atlasOutdated();
    void finished(const Recommendations& recommendations);

  private:
    struct LibraryTrack {
        TrackInfo info;
        QList<PhraseSpan> phrases;

        double framesPerBeat() const {
            return info.bpm > 0.0 ? info.sampleRate * 60.0 / info.bpm : 0.0;
        }
    };

    bool readLibrary(QHash<int, LibraryTrack>* pTracks);
    bool updateTable(const QHash<int, LibraryTrack>& tracks);

    const DbConnectionPoolPtr m_pDbConnectionPool;
    const std::atomic<bool>& m_cancel;
    const std::atomic<int>& m_latestSerial;
    std::optional<DbConnectionPooler> m_dbConnectionPooler;

    PhraseAtlas m_atlas;
    SimilarityTable m_table;
    /// What m_table was built from.
    QList<int> m_tableSources;
    QList<int> m_tableIntros;
};

} // namespace recommendations
} // namespace mixxx

Q_DECLARE_METATYPE(mixxx::recommendations::Recommendations)
Q_DECLARE_METATYPE(mixxx::recommendations::RecommendationRequest)
