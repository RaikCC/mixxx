#include "library/recommendations/recommendationservice.h"

#include <QDir>
#include <algorithm>
#include <cmath>

#include "control/controlobject.h"
#include "library/library.h"
#include "library/recommendations/phraseatlasindex.h"
#include "library/recommendations/phrasepreview.h"
#include "library/trackcollectionmanager.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "moc_recommendationservice.cpp"
#include "track/track.h"
#include "util/assert.h"
#include "util/logger.h"
#include "waveform/phrasesettings.h"

namespace mixxx {
namespace recommendations {

namespace {

const Logger kLogger("RecommendationService");

/// How often the decks are looked at: which one leads, and how fast it runs.
constexpr int kTickMs = 250;
constexpr int kAtlasCheckMs = 5000;
/// Phrases are dragged around with the mouse; wait until that is over.
constexpr int kPhrasesSettleMs = 1000;
/// Smaller changes of the tempo are not shown anyway.
constexpr double kBpmTolerance = 0.005;

ThumbEnd toThumbEnd(int trackId, const PhraseBlock& block, const QString& artist, const QString& title) {
    return ThumbEnd{trackId,
            block.startFrame(),
            block.endFrame(),
            artist + QStringLiteral(" - ") + title};
}

int toInt(TrackId trackId) {
    return trackId.isValid() ? trackId.toVariant().toInt() : -1;
}

QList<PhraseSpan> phraseSpans(const Track& track) {
    QList<PhraseSpan> spans;
    const QList<PhrasePointer> phrases = track.getPhrases();
    spans.reserve(phrases.size());
    for (const PhrasePointer& pPhrase : phrases) {
        spans.append(PhraseSpan{pPhrase->getType(),
                pPhrase->getStartPosition().value(),
                pPhrase->getEndPosition().value()});
    }
    return spans;
}

} // anonymous namespace

RecommendationService::DeckControls::DeckControls(const QString& deckGroup)
        : group(deckGroup),
          play(deckGroup, QStringLiteral("play")),
          syncLeader(deckGroup, QStringLiteral("sync_leader")),
          bpm(deckGroup, QStringLiteral("bpm")),
          playPosition(deckGroup, QStringLiteral("playposition")),
          trackSamples(deckGroup, QStringLiteral("track_samples")) {
}

RecommendationService::RecommendationService(Library* pLibrary,
        PlayerManager* pPlayerManager,
        UserSettingsPointer pConfig,
        DbConnectionPoolPtr pDbConnectionPool)
        : m_pLibrary(pLibrary),
          m_pPlayerManager(pPlayerManager),
          m_pPreview(new PhrasePreview(pLibrary, pPlayerManager, this)),
          m_pConfig(pConfig),
          m_thumbsPath(QDir(pConfig->getSettingsPath())
                          .filePath(QStringLiteral("phrase_thumbs.json"))) {
    m_thumbs.load(m_thumbsPath);

    qRegisterMetaType<RecommendationRequest>();
    qRegisterMetaType<Recommendations>();
    qRegisterMetaType<PhrasePairs>();

    auto* pWorker = new RecommendationWorker(
            std::move(pDbConnectionPool), m_cancel, m_latestSerial);
    pWorker->moveToThread(&m_thread);
    // Destroyed in its own thread, the database connections belong to it.
    connect(&m_thread, &QThread::finished, pWorker, &QObject::deleteLater);
    connect(this,
            &RecommendationService::processRequested,
            pWorker,
            &RecommendationWorker::process);
    connect(this,
            &RecommendationService::checkAtlasRequested,
            pWorker,
            &RecommendationWorker::checkAtlas);
    connect(this,
            &RecommendationService::saveThumbsRequested,
            pWorker,
            &RecommendationWorker::saveThumbs);
    connect(pWorker,
            &RecommendationWorker::atlasLoaded,
            this,
            [](PhraseAtlas::Status status, const QHash<PhraseKey, int>& index) {
                if (status == PhraseAtlas::Status::Ok) {
                    PhraseAtlasIndex::set(index);
                } else {
                    PhraseAtlasIndex::reset();
                }
            });
    connect(pWorker,
            &RecommendationWorker::atlasOutdated,
            this,
            &RecommendationService::request);
    connect(pWorker,
            &RecommendationWorker::finished,
            this,
            [this](const Recommendations& recommendations) {
                m_recommendations = recommendations;
                emit recommendationsChanged();
            });
    connect(pWorker,
            &RecommendationWorker::pairsFinished,
            this,
            [this](const PhrasePairs& pairs) {
                m_pairs = pairs;
                updateSourceFrame();
                emit pairsChanged();
            });
    m_thread.setObjectName(QStringLiteral("Recommendations"));
    // On Linux this is SCHED_IDLE: the thread only gets what nobody else
    // wants. The audio comes first.
    m_thread.start(QThread::IdlePriority);

    connect(&PlayerInfo::instance(),
            &PlayerInfo::trackChanged,
            this,
            &RecommendationService::watchPhrases);
    // A track that is loaded from elsewhere does not start at a recommended
    // intro, even if it was about to.
    connect(m_pLibrary,
            &Library::loadTrackToPlayer,
            this,
            [this](TrackPointer pTrack, const QString& group) {
                onLoadRequested(pTrack, group);
            });
    connect(m_pLibrary, &Library::loadTrack, this, [this](TrackPointer pTrack) {
        onLoadRequested(pTrack, QString());
    });

    m_phrasesTimer.setSingleShot(true);
    m_phrasesTimer.setInterval(kPhrasesSettleMs);
    connect(&m_phrasesTimer, &QTimer::timeout, this, &RecommendationService::request);
    connect(&m_tickTimer, &QTimer::timeout, this, &RecommendationService::slotTick);
    m_tickTimer.setInterval(kTickMs);
    connect(&m_atlasTimer, &QTimer::timeout, this, [this]() {
        emit checkAtlasRequested(PhraseSettings::atlasPath(m_pConfig));
    });
    m_atlasTimer.start(kAtlasCheckMs);

    // Get everything ready before the first track plays.
    request();
}

RecommendationService::~RecommendationService() {
    PhraseMatchMarks::setSelected(std::nullopt);
    PhraseMatchMarks::setChosen(QString(), nullptr);
    PhraseMatchMarks::retain({});
    m_cancel.store(true);
    m_thread.quit();
    m_thread.wait();
    if (m_thumbsEdited) {
        // The thread may have quit before it wrote the last ones.
        PhraseThumbs::save(m_thumbsPath, m_thumbs.toJson());
    }
    PhraseAtlasIndex::reset();
}

void RecommendationService::setActive(bool active) {
    if (active == m_isActive) {
        return;
    }
    m_isActive = active;
    if (active) {
        m_tickTimer.start();
        slotTick();
        request();
    } else {
        m_tickTimer.stop();
        // The stop button is gone with the list.
        m_pPreview->stop();
    }
}

bool RecommendationService::isUpToDate() const {
    return m_source.deck > 0 && m_recommendations.trackId == toInt(m_source.trackId) &&
            m_recommendations.chosenStart == chosenStart();
}

std::optional<double> RecommendationService::chosenStart() const {
    return m_chosen ? std::optional<double>(m_chosen->pPhrase->getStartPosition().value())
                    : std::nullopt;
}

void RecommendationService::toggleChosenPhrase(
        const QString& group, const PhrasePointer& pPhrase) {
    if (m_chosen && m_chosen->group == group && m_chosen->pPhrase == pPhrase) {
        clearChosenPhrase();
        request();
        return;
    }
    addDeckControls();
    const TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(group);
    const auto deck = std::find_if(m_decks.cbegin(),
            m_decks.cend(),
            [&group](const auto& pDeck) { return pDeck->group == group; });
    if (!pPhrase || !pTrack || deck == m_decks.cend()) {
        return;
    }
    const int number = static_cast<int>(deck - m_decks.cbegin()) + 1;
    m_chosen = ChosenPhrase{number, group, pTrack->getId(), pPhrase};
    PhraseMatchMarks::setChosen(group, pPhrase.get());
    m_nextDeck = 0;
    setSource(number, pTrack);
}

void RecommendationService::clearChosenPhrase() {
    m_chosen.reset();
    PhraseMatchMarks::setChosen(QString(), nullptr);
    emit sourceChanged();
}

bool RecommendationService::isChosenPhraseLoaded() const {
    const TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(m_chosen->group);
    return pTrack && pTrack->getId() == m_chosen->trackId &&
            pTrack->getPhrases().contains(m_chosen->pPhrase);
}

void RecommendationService::setPairsWanted(bool wanted) {
    if (wanted == m_arePairsWanted) {
        return;
    }
    m_arePairsWanted = wanted;
    // Those from before may be of an older state of the phrases.
    if (wanted && m_isActive) {
        request();
    }
}

bool RecommendationService::arePairsUpToDate() const {
    if (m_source.deck == 0 || m_pairs.trackId != toInt(m_source.trackId)) {
        return false;
    }
    // The chosen phrase may have been edited just now.
    const std::optional<double> start = chosenStart();
    return !start ||
            std::any_of(m_pairs.sourcePhrases.cbegin(),
                    m_pairs.sourcePhrases.cend(),
                    [&start](const AnalyzedPhrase& phrase) {
                        return phrase.block.startFrame() == *start;
                    });
}

void RecommendationService::updateSourceFrame() {
    if (m_source.deck == 0) {
        return;
    }
    const auto& pDeck = m_decks[m_source.deck - 1];
    m_sourceFrame = pDeck->playPosition.get() * pDeck->trackSamples.get() / 2.0;
    const int past = static_cast<int>(std::count_if(m_pairs.sourcePhrases.cbegin(),
            m_pairs.sourcePhrases.cend(),
            [this](const AnalyzedPhrase& phrase) {
                return phrase.block.endFrame() <= m_sourceFrame;
            }));
    if (past != m_pastPhrases) {
        m_pastPhrases = past;
        emit sourcePhraseChanged();
    }
}

void RecommendationService::addDeckControls() {
    const int numDecks = PlayerInfo::instance().numDecks();
    while (static_cast<int>(m_decks.size()) < numDecks) {
        m_decks.push_back(std::make_unique<DeckControls>(
                PlayerManager::groupForDeck(static_cast<int>(m_decks.size()))));
    }
}

QString RecommendationService::stoppedOtherDeck() {
    addDeckControls();
    // Not to a deck that cannot be seen.
    const ConfigKey fourDecksKey(QStringLiteral("[Skin]"), QStringLiteral("show_4decks"));
    const size_t visible = ControlObject::exists(fourDecksKey) &&
                    ControlObject::get(fourDecksKey) == 0.0
            ? 2
            : m_decks.size();
    for (size_t i = 0; i < std::min(visible, m_decks.size()); ++i) {
        if (static_cast<int>(i) + 1 != m_source.deck && !m_decks[i]->play.toBool()) {
            return m_decks[i]->group;
        }
    }
    return QString();
}

int RecommendationService::pickSourceDeck() {
    addDeckControls();
    if (m_chosen) {
        return m_chosen->deck;
    }
    auto& playerInfo = PlayerInfo::instance();
    const int numDecks = playerInfo.numDecks();
    // The sync leader sets the tempo of the mix.
    for (int i = 0; i < numDecks; ++i) {
        if (m_decks[i]->syncLeader.toBool() && m_decks[i]->play.toBool()) {
            return i + 1;
        }
    }
    // Without sync: the loudest one, as everywhere else in Mixxx.
    const int playingDeck = playerInfo.getCurrentPlayingDeck();
    if (playingDeck >= 0) {
        return playingDeck + 1;
    }
    // Nothing plays: stay.
    if (m_source.deck > 0) {
        return m_source.deck;
    }
    for (int i = 0; i < numDecks; ++i) {
        if (playerInfo.getTrackInfo(m_decks[i]->group)) {
            return i + 1;
        }
    }
    return 0;
}

void RecommendationService::slotTick() {
    const int deck = pickSourceDeck();
    if (deck == 0) {
        return;
    }
    const TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(m_decks[deck - 1]->group);
    const bool changed = pTrack &&
            (deck != m_source.deck || pTrack->getId() != m_source.trackId);
    if (changed) {
        // Seen twice in a row, so a deck that leads for a moment does not
        // turn the list over. The very first one is taken at once.
        if (m_source.deck == 0 || m_nextDeck == deck) {
            m_nextDeck = 0;
            setSource(deck, pTrack);
        } else {
            m_nextDeck = deck;
        }
        return;
    }
    m_nextDeck = 0;
    if (!pTrack) {
        // Ejected; the last source stays, with the tempo it had.
        return;
    }
    if (m_arePairsWanted) {
        updateSourceFrame();
    }
    const double bpm = m_decks[deck - 1]->bpm.get();
    const double fileBpm = pTrack->getBpm();
    if (std::abs(bpm - m_source.currentBpm) > kBpmTolerance ||
            std::abs(fileBpm - m_source.fileBpm) > kBpmTolerance) {
        m_source.currentBpm = bpm;
        m_source.fileBpm = fileBpm;
        emit currentBpmChanged();
    }
}

void RecommendationService::setSource(int deck, const TrackPointer& pTrack) {
    m_source.deck = deck;
    m_source.group = m_decks[deck - 1]->group;
    m_source.trackId = pTrack->getId();
    m_source.artist = pTrack->getArtist();
    m_source.title = pTrack->getTitle();
    m_source.cover = pTrack->getCoverInfoWithLocation();
    m_source.fileBpm = pTrack->getBpm();
    m_source.currentBpm = m_decks[deck - 1]->bpm.get();
    emit sourceChanged();
    request();
}

void RecommendationService::request() {
    if (m_chosen && !isChosenPhraseLoaded()) {
        // Deleted.
        clearChosenPhrase();
    }
    RecommendationRequest request;
    request.serial = m_latestSerial.fetch_add(1) + 1;
    request.atlasPath = PhraseSettings::atlasPath(m_pConfig);
    request.trackId = m_isActive ? toInt(m_source.trackId) : -1;
    request.withPairs = m_arePairsWanted;
    request.chosenStart = chosenStart();
    const QMap<QString, TrackPointer> loaded = PlayerInfo::instance().getLoadedTracks();
    for (const TrackPointer& pTrack : loaded) {
        if (pTrack && pTrack->getId().isValid()) {
            request.livePhrases.insert(toInt(pTrack->getId()), phraseSpans(*pTrack));
        }
    }
    emit processRequested(request);
}

PhraseMatchMarks::Mark RecommendationService::sourceMark(const Candidate& candidate) const {
    return PhraseMatchMarks::Mark{m_source.trackId,
            candidate.source.startFrame(),
            candidate.source.endFrame()};
}

void RecommendationService::setSelected(const Candidate* pCandidate) {
    PhraseMatchMarks::setSelected(pCandidate
                    ? std::optional<PhraseMatchMarks::Mark>(sourceMark(*pCandidate))
                    : std::nullopt);
}

void RecommendationService::watchPhrases() {
    for (const auto& connection : std::as_const(m_phraseConnections)) {
        disconnect(connection);
    }
    m_phraseConnections.clear();
    const QMap<QString, TrackPointer> loaded = PlayerInfo::instance().getLoadedTracks();
    for (const TrackPointer& pTrack : loaded) {
        if (pTrack) {
            m_phraseConnections.append(connect(pTrack.get(),
                    &Track::phrasesUpdated,
                    this,
                    [this]() { m_phrasesTimer.start(); }));
        }
    }
    QSet<TrackId> onDecks;
    for (int i = 0; i < PlayerInfo::instance().numDecks(); ++i) {
        const TrackPointer pTrack = loaded.value(PlayerManager::groupForDeck(i));
        if (pTrack) {
            onDecks.insert(pTrack->getId());
        }
    }
    PhraseMatchMarks::retain(onDecks);
    if (m_chosen && !isChosenPhraseLoaded()) {
        // Ejected or replaced.
        clearChosenPhrase();
        request();
    }
}

void RecommendationService::onLoadRequested(const TrackPointer& pTrack, const QString& group) {
    m_pendingSeeks.remove(group);
    m_pendingSeeks.remove(QString());
    if (m_dragged && pTrack && pTrack->getId() == m_dragged->trackId) {
        setPendingSeek(group, *m_dragged);
    }
}

void RecommendationService::setPendingSeek(const QString& group, const PendingSeek& pending) {
    QStringList groups;
    if (group.isEmpty()) {
        for (int i = 0; i < PlayerInfo::instance().numDecks(); ++i) {
            groups.append(PlayerManager::groupForDeck(i));
        }
    } else {
        groups.append(group);
    }
    for (const QString& playerGroup : std::as_const(groups)) {
        BaseTrackPlayer* pPlayer = m_pPlayerManager->getPlayer(playerGroup);
        if (!pPlayer || m_watchedPlayers.contains(playerGroup)) {
            continue;
        }
        m_watchedPlayers.insert(playerGroup);
        // Not PlayerInfo::trackChanged(): with two loads in quick succession
        // that one reports the second track when only the first has arrived.
        connect(pPlayer,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                [this, playerGroup](TrackPointer pTrack) {
                    onTrackLoaded(playerGroup, pTrack);
                });
    }
    m_pendingSeeks.insert(group, pending);
}

void RecommendationService::onTrackLoaded(const QString& group, const TrackPointer& pTrack) {
    if (!pTrack) {
        return;
    }
    auto it = m_pendingSeeks.find(group);
    if (it == m_pendingSeeks.end() && PlayerManager::isDeckGroup(group)) {
        it = m_pendingSeeks.find(QString());
    }
    if (it == m_pendingSeeks.end() || it->trackId != pTrack->getId()) {
        return;
    }
    const PendingSeek pending = it.value();
    m_pendingSeeks.erase(it);
    // The start of the phrase at this position, i.e. of the intro; in engine
    // samples, two per frame. One frame inside, clear of the border.
    ControlObject::set(ConfigKey(group, QStringLiteral("phrase_goto")),
            (pending.startFrame + 1.0) * 2.0);
    if (PlayerManager::isDeckGroup(group)) {
        PhraseMatchMarks::setLoaded(pending.sourceMark);
    }
    if (pending.play) {
        ControlObject::set(ConfigKey(group, QStringLiteral("play")), 1.0);
    }
}

void RecommendationService::setDragged(const Candidate* pCandidate) {
    if (pCandidate) {
        m_dragged = PendingSeek{TrackId(QVariant(pCandidate->track.trackId)),
                pCandidate->intro.startFrame(),
                false,
                sourceMark(*pCandidate)};
    } else {
        m_dragged.reset();
    }
}

#ifdef __STEM__
void RecommendationService::load(const Candidate& candidate,
        const QString& wantedGroup,
        mixxx::StemChannelSelection stemMask,
        bool play) {
#else
void RecommendationService::load(
        const Candidate& candidate, const QString& wantedGroup, bool play) {
#endif
    const TrackId trackId(QVariant(candidate.track.trackId));
    const TrackPointer pTrack =
            m_pLibrary->trackCollectionManager()->getTrackById(trackId);
    if (!pTrack) {
        kLogger.warning() << "Cannot load track" << trackId;
        return;
    }
    const QString group = wantedGroup.isEmpty() ? stoppedOtherDeck() : wantedGroup;
    // The seek is registered after the load is requested: requesting it
    // clears what was pending. The track arrives later, through the event
    // loop, so this is in time.
    const PendingSeek pending{
            trackId, candidate.intro.startFrame(), play, sourceMark(candidate)};
    if (group.isEmpty()) {
        m_pLibrary->slotLoadTrack(pTrack);
        setPendingSeek(QString(), pending);
        return;
    }
    // Playing starts after the seek. The exception is the preview deck, where
    // the same button also stops the track that is already loaded.
    const bool togglesPreview = play && PlayerManager::isPreviewDeckGroup(group) &&
            PlayerInfo::instance().getTrackInfo(group) == pTrack;
#ifdef __STEM__
    m_pLibrary->slotLoadTrackToPlayer(pTrack, group, stemMask, togglesPreview);
#else
    m_pLibrary->slotLoadTrackToPlayer(pTrack, group, togglesPreview);
#endif
    if (!togglesPreview) {
        setPendingSeek(group, pending);
    }
}

Thumb RecommendationService::thumb(const Candidate& candidate) const {
    return m_thumbs.get(toThumbEnd(toInt(m_source.trackId), candidate.source, QString(), QString()),
            toThumbEnd(candidate.track.trackId, candidate.intro, QString(), QString()));
}

void RecommendationService::setThumb(
        const Candidate& candidate, Thumb thumb, const QJsonObject& context) {
    m_thumbs.set(toThumbEnd(toInt(m_source.trackId),
                         candidate.source,
                         m_source.artist,
                         m_source.title),
            toThumbEnd(candidate.track.trackId,
                    candidate.intro,
                    candidate.track.artist,
                    candidate.track.title),
            thumb,
            context);
    m_thumbsEdited = true;
    emit saveThumbsRequested(m_thumbsPath, m_thumbs.toJson());
    emit thumbsChanged();
}

} // namespace recommendations
} // namespace mixxx
