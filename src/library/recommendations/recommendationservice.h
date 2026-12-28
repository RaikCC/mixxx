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
#include "library/recommendations/phrasematchmarks.h"
#include "library/recommendations/phrasethumbs.h"
#include "library/recommendations/recommendationworker.h"
#include "preferences/usersettings.h"
#include "track/phrase.h"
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

    /// The track the list is for that is shown at the moment.
    const Source& source() const {
        return m_areReferencesShown ? m_referenceSource : m_source;
    }
    const Recommendations& recommendations() const {
        return m_recommendations;
    }
    /// Whether recommendations() belongs to source().
    bool isUpToDate() const;

    /// The phrase to recommend something for, instead of all that suit: chosen
    /// by the user on the phrase timeline. Its deck is the source as long as
    /// it is chosen, whichever deck leads. Choosing it again, or the track
    /// leaving the deck, ends that.
    void toggleChosenPhrase(const QString& group, const PhrasePointer& pPhrase);
    /// Where the chosen phrase starts, if there is one.
    std::optional<double> chosenStart() const;

    /// The pairs of single phrases take longer, so they are only asked for
    /// while a tab shows them.
    void setPairsWanted(bool wanted);
    const PhrasePairs& pairs() const {
        return m_pairs;
    }
    bool arePairsUpToDate() const;
    /// Where the source deck is, in frames.
    double sourceFrame() const {
        return m_sourceFrame;
    }

    /// The tab "References" has a source of its own: if nothing plays, it is
    /// the track that was loaded last.
    void setReferencesShown(bool shown);
    /// The tracks the user has connected with the source of that tab, in
    /// the order of the list. Known while the panel is active, whichever tab
    /// it shows.
    const QList<Candidate>& references() const {
        return m_references;
    }
    /// How many different tracks these are; nothing without a source.
    std::optional<int> numReferences() const;
    /// Stores the "Reference Note". `shown` are the relations the list has a
    /// row for: texts of the others are part of the one for Misc.
    bool setReferenceText(int sourceId,
            const Reference& reference,
            const QSet<Relation>& shown,
            const QString& text);

    Thumb thumb(const Candidate& candidate) const;
    /// `context`: see PhraseThumbs::set().
    void setThumb(const Candidate& candidate, Thumb thumb, const QJsonObject& context);

    /// Loads the track and puts the deck at the start of the recommended
    /// intro. `group` empty: the first stopped deck, but not the source deck
    /// if there is another one.
#ifdef __STEM__
    void load(const Candidate& candidate,
            const QString& group,
            mixxx::StemChannelSelection stemMask,
            bool play);
#else
    void load(const Candidate& candidate, const QString& group, bool play);
#endif
    /// The candidate that is selected in the list, or null. The phrase of the
    /// source track it belongs to is marked on the phrase timeline.
    void setSelected(const Candidate* pCandidate);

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
    void pairsChanged();
    void referencesChanged();
    /// The source deck has left a phrase behind, or gone back.
    void sourcePhraseChanged();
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
        PollingControlProxy playPosition;
        PollingControlProxy trackSamples;
    };
    struct PendingSeek {
        TrackId trackId;
        double startFrame{0.0};
        bool play{false};
        /// What the track was chosen for.
        PhraseMatchMarks::Mark sourceMark;
        /// From the tab "References": the source track. The start is the
        /// first reference hotcue for it, if there is one.
        TrackId referenceTo;
    };

    void addDeckControls();
    QString stoppedOtherDeck();
    void clearChosenPhrase();
    /// Whether the chosen phrase is still on its deck.
    bool isChosenPhraseLoaded() const;
    /// The deck that leads, 0 if nothing plays.
    int playingDeck();
    int pickSourceDeck();
    int pickReferenceDeck();
    /// Whether the source has to be another one now.
    bool isNewSource(const Source& source, int deck, int* pNextDeck) const;
    Source makeSource(int deck, const TrackPointer& pTrack) const;
    void setReferenceSource(int deck, const TrackPointer& pTrack);
    void readReferences();
    PendingSeek pendingSeek(const Candidate& candidate, bool play) const;
    PhraseMatchMarks::Mark sourceMark(const Candidate& candidate) const;
    void setSource(int deck, const TrackPointer& pTrack);
    void request();
    void updateSourceFrame();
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
    QTimer m_referencesTimer;

    std::vector<std::unique_ptr<DeckControls>> m_decks;
    bool m_isActive{false};
    int m_nextDeck{0};
    struct ChosenPhrase {
        int deck{0}; // 1-based
        QString group;
        TrackId trackId;
        PhrasePointer pPhrase;
    };
    std::optional<ChosenPhrase> m_chosen;
    Source m_source;
    Recommendations m_recommendations;
    bool m_areReferencesShown{false};
    Source m_referenceSource;
    int m_nextReferenceDeck{0};
    /// 1-based, the last one at the end.
    QList<int> m_loadedDecks;
    QList<Candidate> m_references;
    bool m_arePairsWanted{false};
    PhrasePairs m_pairs;
    double m_sourceFrame{0.0};
    int m_pastPhrases{0};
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
