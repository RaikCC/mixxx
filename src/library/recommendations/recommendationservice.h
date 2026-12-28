#pragma once

#include <QHash>
#include <QMetaObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <memory>
#include <optional>
#include <vector>

#include "control/pollingcontrolproxy.h"
#include "library/recommendations/phrasethumbs.h"
#include "library/recommendations/recommendationworker.h"
#include "preferences/usersettings.h"
#include "track/track_decl.h"
#include "track/trackid.h"
#include "util/db/dbconnectionpool.h"
#ifdef __STEM__
#include "engine/engine.h"
#endif

class Library;
class PlayerManager;

namespace mixxx {
namespace recommendations {

class PhrasePreview;

/// Recommends intros of other tracks for the outro of the track that is
/// playing, by comparing the vectors of the "Phrasen-Atlas". This is the GUI
/// thread part: it decides which track the recommendations are for, asks the
/// worker thread for them, keeps the thumbs, and loads a recommended track to
/// the start of its intro.
class RecommendationService : public QObject {
    Q_OBJECT
  public:
    struct Source {
        int deck{0}; // 1-based, 0: none
        QString group;
        TrackId trackId;
        QString artist;
        QString title;
        CoverInfo cover;
        /// The tempo of the file.
        double fileBpm{0.0};
        /// The tempo the deck runs at.
        double currentBpm{0.0};
    };

    RecommendationService(Library* pLibrary,
            PlayerManager* pPlayerManager,
            UserSettingsPointer pConfig,
            DbConnectionPoolPtr pDbConnectionPool);
    ~RecommendationService() override;

    /// Recommendations are only asked for while someone looks at them.
    void setActive(bool active);

    const Source& source() const {
        return m_source;
    }
    const Recommendations& recommendations() const {
        return m_recommendations;
    }
    /// Whether recommendations() belongs to source().
    bool isUpToDate() const;

    Thumb thumb(const SourceGroup& group, const Candidate& candidate) const;
    void setThumb(const SourceGroup& group, const Candidate& candidate, Thumb thumb);

    /// Loads the track and puts the deck at the start of the recommended
    /// intro. `group` empty: the first stopped deck, like a double click in
    /// the library.
#ifdef __STEM__
    void load(const Candidate& candidate,
            const QString& group,
            mixxx::StemChannelSelection stemMask,
            bool play);
#else
    void load(const Candidate& candidate, const QString& group, bool play);
#endif
    /// Listening to single blocks in the headphones.
    PhrasePreview* preview() const {
        return m_pPreview;
    }

    /// While a candidate is dragged with the mouse: a drop on a deck counts
    /// as loading from the list. Null: the drag is over.
    void setDragged(const Candidate* pCandidate);

  signals:
    void sourceChanged();
    void currentBpmChanged();
    void recommendationsChanged();
    void thumbsChanged();

    // to the worker
    void processRequested(const mixxx::recommendations::RecommendationRequest& request);
    void checkAtlasRequested(const QString& path);
    void saveThumbsRequested(const QString& path, const QByteArray& json);

  private slots:
    void slotTick();

  private:
    struct DeckControls {
        explicit DeckControls(const QString& deckGroup);

        const QString group;
        PollingControlProxy play;
        PollingControlProxy syncLeader;
        PollingControlProxy bpm;
    };
    struct PendingSeek {
        TrackId trackId;
        double startFrame{0.0};
        bool play{false};
    };

    int pickSourceDeck();
    void setSource(int deck, const TrackPointer& pTrack);
    void request();
    void watchPhrases();
    void onLoadRequested(const TrackPointer& pTrack, const QString& group);
    void setPendingSeek(const QString& group, const PendingSeek& pending);
    void onTrackLoaded(const QString& group, const TrackPointer& pTrack);

    Library* const m_pLibrary;
    PlayerManager* const m_pPlayerManager;
    PhrasePreview* const m_pPreview; // a child of this
    const UserSettingsPointer m_pConfig;

    std::atomic<bool> m_cancel{false};
    std::atomic<int> m_latestSerial{0};
    QThread m_thread;

    QTimer m_tickTimer;
    QTimer m_atlasTimer;
    QTimer m_phrasesTimer;

    std::vector<std::unique_ptr<DeckControls>> m_decks;
    bool m_isActive{false};
    int m_nextDeck{0};
    Source m_source;
    Recommendations m_recommendations;
    QList<QMetaObject::Connection> m_phraseConnections;

    const QString m_thumbsPath;
    PhraseThumbs m_thumbs;
    bool m_thumbsEdited{false};

    /// The key is the deck, or an empty string for "whichever deck it is
    /// loaded to".
    QHash<QString, PendingSeek> m_pendingSeeks;
    std::optional<PendingSeek> m_dragged;
    /// The players whose newTrackLoaded() is connected.
    QSet<QString> m_watchedPlayers;
};

} // namespace recommendations
} // namespace mixxx
