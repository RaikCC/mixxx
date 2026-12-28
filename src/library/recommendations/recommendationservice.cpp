#include "library/recommendations/recommendationservice.h"

#include <QDir>
#include <algorithm>
#include <cmath>

#include "control/controlobject.h"
#include "library/library.h"
#include "library/recommendations/phraseatlasindex.h"
#include "library/recommendations/phrasepreview.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "mixer/referencehotcues.h"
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
/// Several changes at once are read once.
constexpr int kReferencesSettleMs = 100;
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
    connect(&PlayerInfo::instance(),
            &PlayerInfo::trackChanged,
            this,
            [this](const QString& group, const TrackPointer& pTrack) {
                int deck = 0;
                if (PlayerManager::isDeckGroup(group, &deck)) {
                    m_loadedDecks.removeAll(deck);
                    if (pTrack) {
                        m_loadedDecks.append(deck);
                    }
                }
            });
    m_referencesTimer.setSingleShot(true);
    m_referencesTimer.setInterval(kReferencesSettleMs);
    connect(&m_referencesTimer,
            &QTimer::timeout,
            this,
            &RecommendationService::readReferences);
    const TrackCollection* pCollection =
            m_pLibrary->trackCollectionManager()->internalCollection();
    const auto refresh = [this]() {
        // Not started again: it must come to an end during a long series.
        if (m_isActive && !m_referencesTimer.isActive()) {
            m_referencesTimer.start();
        }
    };
    connect(pCollection, &TrackCollection::tracksChanged, this, refresh);
    connect(pCollection, &TrackCollection::multipleTracksChanged, this, refresh);
    connect(pCollection, &TrackCollection::tracksRemoved, this, refresh);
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
        readReferences();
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
        if (static_cast<int>(i) + 1 != source().deck && !m_decks[i]->play.toBool()) {
            return m_decks[i]->group;
        }
    }
    return QString();
}

int RecommendationService::playingDeck() {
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
    const int loudest = playerInfo.getCurrentPlayingDeck();
    return loudest >= 0 ? loudest + 1 : 0;
}

int RecommendationService::pickReferenceDeck() {
    const int playing = playingDeck();
    if (playing > 0) {
        return playing;
    }
    return m_loadedDecks.isEmpty() ? m_referenceSource.deck : m_loadedDecks.last();
}

int RecommendationService::pickSourceDeck() {
    const int playing = playingDeck();
    if (playing > 0) {
        return playing;
    }
    // Nothing plays: stay.
    if (m_source.deck > 0) {
        return m_source.deck;
    }
    auto& playerInfo = PlayerInfo::instance();
    for (int i = 0; i < playerInfo.numDecks(); ++i) {
        if (playerInfo.getTrackInfo(m_decks[i]->group)) {
            return i + 1;
        }
    }
    return 0;
}

bool RecommendationService::isNewSource(
        const Source& source, int deck, int* pNextDeck) const {
    const TrackPointer pTrack = deck > 0
            ? PlayerInfo::instance().getTrackInfo(m_decks[deck - 1]->group)
            : TrackPointer();
    if (!pTrack || (deck == source.deck && pTrack->getId() == source.trackId)) {
        *pNextDeck = 0;
        return false;
    }
    // Seen twice in a row, so a deck that leads for a moment does not turn the
    // list over. The very first one is taken at once.
    if (source.deck == 0 || *pNextDeck == deck) {
        *pNextDeck = 0;
        return true;
    }
    *pNextDeck = deck;
    return false;
}

void RecommendationService::slotTick() {
    const int deck = pickSourceDeck();
    const int referenceDeck = pickReferenceDeck();
    if (isNewSource(m_source, deck, &m_nextDeck)) {
        setSource(deck, PlayerInfo::instance().getTrackInfo(m_decks[deck - 1]->group));
    }
    if (isNewSource(m_referenceSource, referenceDeck, &m_nextReferenceDeck)) {
        setReferenceSource(referenceDeck,
                PlayerInfo::instance().getTrackInfo(m_decks[referenceDeck - 1]->group));
    }
    if (m_arePairsWanted && m_source.deck > 0) {
        const TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(m_source.group);
        if (pTrack && pTrack->getId() == m_source.trackId) {
            updateSourceFrame();
        }
    }
    bool bpmChanged = false;
    for (Source* pSource : {&m_source, &m_referenceSource}) {
        const TrackPointer pTrack = pSource->deck > 0
                ? PlayerInfo::instance().getTrackInfo(pSource->group)
                : TrackPointer();
        if (!pTrack || pTrack->getId() != pSource->trackId) {
            // Ejected; the last source stays, with the tempo it had.
            continue;
        }
        const double bpm = m_decks[pSource->deck - 1]->bpm.get();
        const double fileBpm = pTrack->getBpm();
        if (std::abs(bpm - pSource->currentBpm) > kBpmTolerance ||
                std::abs(fileBpm - pSource->fileBpm) > kBpmTolerance) {
            pSource->currentBpm = bpm;
            pSource->fileBpm = fileBpm;
            bpmChanged = true;
        }
    }
    if (bpmChanged) {
        emit currentBpmChanged();
    }
}

RecommendationService::Source RecommendationService::makeSource(
        int deck, const TrackPointer& pTrack) const {
    Source source;
    source.deck = deck;
    source.group = m_decks[deck - 1]->group;
    source.trackId = pTrack->getId();
    source.artist = pTrack->getArtist();
    source.title = pTrack->getTitle();
    source.cover = pTrack->getCoverInfoWithLocation();
    source.fileBpm = pTrack->getBpm();
    source.currentBpm = m_decks[deck - 1]->bpm.get();
    return source;
}

void RecommendationService::setSource(int deck, const TrackPointer& pTrack) {
    m_source = makeSource(deck, pTrack);
    emit sourceChanged();
    request();
}

void RecommendationService::setReferenceSource(int deck, const TrackPointer& pTrack) {
    m_referenceSource = makeSource(deck, pTrack);
    // Both at once: the list must not show those of the track before.
    readReferences();
    emit sourceChanged();
}

void RecommendationService::setReferencesShown(bool shown) {
    if (shown != m_areReferencesShown) {
        m_areReferencesShown = shown;
        emit sourceChanged();
    }
}

std::optional<int> RecommendationService::numReferences() const {
    if (m_referenceSource.deck == 0) {
        return std::nullopt;
    }
    QSet<int> trackIds;
    for (const Candidate& candidate : m_references) {
        trackIds.insert(candidate.track.trackId);
    }
    return static_cast<int>(trackIds.size());
}

void RecommendationService::readReferences() {
    m_referencesTimer.stop();
    if (!m_isActive || m_referenceSource.deck == 0) {
        return;
    }
    const TrackCollection* pCollection =
            m_pLibrary->trackCollectionManager()->internalCollection();
    ReferenceData data = m_pLibrary->trackCollectionManager()
                                 ->internalCollection()
                                 ->getReferencesDAO()
                                 .getReferencesOfTrack(m_referenceSource.trackId);
    // Tracks in a player may have been edited and not been saved yet.
    QSet<int> live;
    const QMap<QString, TrackPointer> loaded = PlayerInfo::instance().getLoadedTracks();
    for (const TrackPointer& pTrack : loaded) {
        const int id = pTrack ? toInt(pTrack->getId()) : -1;
        if (id < 0 || live.contains(id)) {
            continue;
        }
        live.insert(id);
        const auto isOfTrack = [id](const auto& row) { return row.trackId == id; };
        data.notes.removeIf(isOfTrack);
        data.cues.removeIf(isOfTrack);
        const QList<NotePointer> notes = pTrack->getNotes();
        for (const NotePointer& pNote : notes) {
            if (pNote->getRefTrackId().isValid()) {
                data.notes.append(ReferenceData::Note{
                        id, toInt(pNote->getRefTrackId()), pNote->getDirection()});
            }
        }
        const QList<CuePointer> cues = pTrack->getReferenceCues();
        for (const CuePointer& pCue : cues) {
            data.cues.append(ReferenceData::Cue{id, toInt(pCue->getRefTrackId())});
        }
    }

    const QList<Reference> references =
            buildReferences(toInt(m_referenceSource.trackId), data);
    QStringList ids;
    for (const Reference& reference : references) {
        ids.append(QString::number(reference.trackId));
    }
    const auto infos = readTrackInfos(pCollection->database(),
            QStringLiteral("library.id IN (%1)").arg(ids.join(QLatin1Char(','))));
    QList<Candidate> candidates;
    for (const Reference& reference : references) {
        // Notes and hotcues outlive a track that is deleted from the library.
        if (infos && infos->contains(reference.trackId)) {
            Candidate candidate;
            candidate.track = infos->value(reference.trackId);
            candidate.reference = reference;
            candidates.append(candidate);
        }
    }
    // They are in the order of the relations already.
    std::stable_sort(candidates.begin(),
            candidates.end(),
            [](const Candidate& a, const Candidate& b) {
                return a.reference->relation == b.reference->relation &&
                        a.track.title.localeAwareCompare(b.track.title) < 0;
            });
    m_references = candidates;
    emit referencesChanged();
}

bool RecommendationService::setReferenceText(int sourceId,
        const Reference& reference,
        const QSet<Relation>& shown,
        const QString& text) {
    const ReferencesDAO& dao = m_pLibrary->trackCollectionManager()
                                       ->internalCollection()
                                       ->getReferencesDAO();
    const TrackId trackId{QVariant(sourceId)};
    const TrackId refTrackId{QVariant(reference.trackId)};
    if (!dao.saveText(trackId, refTrackId, reference.relation, text)) {
        return false;
    }
    if (reference.relation == Relation::Misc) {
        // They were part of the text that was edited.
        for (const Relation relation : {Relation::In, Relation::Out}) {
            if (!shown.contains(relation)) {
                dao.saveText(trackId, refTrackId, relation, QString());
            }
        }
    }
    readReferences();
    return true;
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
    PhraseMatchMarks::setSelected(pCandidate && !pCandidate->reference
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
            for (const auto signal : {&Track::notesUpdated, &Track::cuesUpdated}) {
                m_phraseConnections.append(connect(pTrack.get(), signal, this, [this]() {
                    if (m_isActive && !m_referencesTimer.isActive()) {
                        m_referencesTimer.start();
                    }
                }));
            }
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
    if (pending.referenceTo.isValid()) {
        const auto bank = HotcueBank::reference(pending.referenceTo);
        CuePointer pFirst;
        const QList<CuePointer> cues = pTrack->getCuePoints(bank);
        for (const CuePointer& pCue : cues) {
            if (pCue->getHotCue() >= 0 && pCue->getPosition().isValid() &&
                    (!pFirst || pCue->getPosition() < pFirst->getPosition())) {
                pFirst = pCue;
            }
        }
        // ReferenceHotcues has switched the deck already, unless the source
        // is not on the deck next to it.
        if (pFirst && ReferenceHotcues::currentBank(group) == bank) {
            const ConfigKey key(group,
                    QStringLiteral("hotcue_%1_goto").arg(pFirst->getHotCue() + 1));
            ControlObject::set(key, 1.0);
            ControlObject::set(key, 0.0);
        }
        if (pending.play) {
            ControlObject::set(ConfigKey(group, QStringLiteral("play")), 1.0);
        }
        return;
    }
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

RecommendationService::PendingSeek RecommendationService::pendingSeek(
        const Candidate& candidate, bool play) const {
    PendingSeek pending;
    pending.trackId = TrackId(QVariant(candidate.track.trackId));
    pending.play = play;
    if (candidate.reference) {
        pending.referenceTo = m_referenceSource.trackId;
    } else {
        pending.startFrame = candidate.intro.startFrame();
        pending.sourceMark = sourceMark(candidate);
    }
    return pending;
}

void RecommendationService::setDragged(const Candidate* pCandidate) {
    if (pCandidate) {
        m_dragged = pendingSeek(*pCandidate, false);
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
    const PendingSeek pending = pendingSeek(candidate, play);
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
