#include "library/recommendations/recommendationworker.h"

#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <algorithm>

#include "library/recommendations/phrasethumbs.h"
#include "moc_recommendationworker.cpp"
#include "util/db/dbconnectionpooled.h"
#include "util/logger.h"
#include "util/performancetimer.h"

namespace mixxx {
namespace recommendations {

namespace {

const Logger kLogger("RecommendationWorker");

/// How long the atlas must have been left alone before it is read again.
/// atlas.py writes track by track, for minutes.
constexpr qint64 kAtlasSettleSeconds = 15;

/// The number of phrases of each kind the ranks are based on, i.e. up to
/// 40,000 pairs.
constexpr int kScalePhrases = 200;

} // anonymous namespace

std::optional<QHash<int, TrackInfo>> readTrackInfos(
        const QSqlDatabase& database, const QString& condition) {
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.exec(QStringLiteral(
                "SELECT library.id, library.artist, library.title, library.key, "
                "library.key_id, library.bpm, library.samplerate, "
                "library.coverart_source, library.coverart_type, "
                "library.coverart_location, library.coverart_color, "
                "library.coverart_digest, library.coverart_hash, "
                "track_locations.location, library.duration "
                "FROM library JOIN track_locations ON library.location=track_locations.id "
                "WHERE library.mixxx_deleted=0 AND track_locations.fs_deleted=0 "
                "AND ") +
                condition)) {
        kLogger.warning() << "Cannot read the library:" << query.lastError();
        return std::nullopt;
    }
    QHash<int, TrackInfo> infos;
    while (query.next()) {
        TrackInfo info;
        info.trackId = query.value(0).toInt();
        info.artist = query.value(1).toString();
        info.title = query.value(2).toString();
        info.keyText = query.value(3).toString();
        info.keyId = query.value(4).toInt();
        info.bpm = query.value(5).toDouble();
        info.sampleRate = query.value(6).toDouble();
        info.location = query.value(13).toString();
        info.endFrame = query.value(14).toDouble() * info.sampleRate;
        info.cover.setImageDigest(query.value(11).toByteArray(),
                static_cast<quint16>(query.value(12).toUInt()));
        info.cover.color = RgbColor::fromQVariant(query.value(10));
        if (info.cover.hasCacheKey()) {
            info.cover.source = static_cast<CoverInfo::Source>(query.value(7).toInt());
            info.cover.type = static_cast<CoverInfo::Type>(query.value(8).toInt());
            info.cover.coverLocation = query.value(9).toString();
            info.cover.trackLocation = info.location;
        }
        if (info.title.isEmpty()) {
            info.title = QFileInfo(info.location).completeBaseName();
        }
        infos.insert(info.trackId, info);
    }
    return infos;
}

RecommendationWorker::RecommendationWorker(DbConnectionPoolPtr pDbConnectionPool,
        const std::atomic<bool>& cancel,
        const std::atomic<int>& latestSerial)
        : m_pDbConnectionPool(std::move(pDbConnectionPool)),
          m_cancel(cancel),
          m_latestSerial(latestSerial) {
}

RecommendationWorker::~RecommendationWorker() = default;

void RecommendationWorker::checkAtlas(const QString& path) {
    if (m_cancel.load() || m_atlas.status() == PhraseAtlas::Status::NotLoaded ||
            !m_atlas.isOutdated(path)) {
        return;
    }
    const QFileInfo info(path);
    if (info.exists() &&
            info.lastModified().secsTo(QDateTime::currentDateTime()) < kAtlasSettleSeconds) {
        return;
    }
    emit atlasOutdated();
}

void RecommendationWorker::saveThumbs(const QString& path, const QByteArray& json) {
    PhraseThumbs::save(path, json);
}

bool RecommendationWorker::readLibrary(QHash<int, LibraryTrack>* pTracks) {
    if (!m_dbConnectionPooler) {
        // Creates the connection of this thread; it goes with this object,
        // which is destroyed in this thread.
        m_dbConnectionPooler.emplace(m_pDbConnectionPool);
    }
    const QSqlDatabase database = DbConnectionPooled(m_pDbConnectionPool);
    if (!database.isOpen()) {
        kLogger.warning() << "No connection to the library";
        return false;
    }
    const auto infos = readTrackInfos(database,
            QStringLiteral("library.id IN (SELECT track_id FROM track_phrases)"));
    if (!infos) {
        return false;
    }
    for (auto it = infos->cbegin(); it != infos->cend(); ++it) {
        pTracks->insert(it.key(), LibraryTrack{it.value(), {}});
    }
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.exec(QStringLiteral(
                "SELECT track_id, type, position, end_position FROM track_phrases"))) {
        kLogger.warning() << "Cannot read the phrases:" << query.lastError();
        return false;
    }
    while (query.next()) {
        const auto it = pTracks->find(query.value(0).toInt());
        if (it == pTracks->end()) {
            continue;
        }
        // Stored in engine samples, two per frame.
        it->phrases.append(PhraseSpan{phraseTypeFromInt(query.value(1).toInt()),
                query.value(2).toDouble() / 2.0,
                query.value(3).toDouble() / 2.0});
    }
    return true;
}

bool RecommendationWorker::updateTable(const QHash<int, LibraryTrack>& tracks) {
    QList<SimilarityTable::Entry> sources;
    QList<SimilarityTable::Entry> intros;
    const auto collect = [this](QList<SimilarityTable::Entry>* pEntries,
                                 int trackId,
                                 const QList<PhraseBlock>& blocks) {
        for (const PhraseBlock& block : blocks) {
            for (const PhraseSpan& phrase : block.phrases) {
                const int id = m_atlas.index().value(PhraseKey::fromFrames(trackId,
                                                             phrase.startFrame,
                                                             phrase.endFrame),
                        -1);
                if (id >= 0) {
                    pEntries->append({id, trackId});
                }
            }
        }
    };
    for (const LibraryTrack& track : tracks) {
        const double framesPerBeat = track.framesPerBeat();
        collect(&sources,
                track.info.trackId,
                buildSourceBlocks(track.phrases, framesPerBeat).blocks);
        collect(&intros,
                track.info.trackId,
                buildTargetBlocks(track.phrases, framesPerBeat));
    }
    const auto sortedIds = [](QList<SimilarityTable::Entry>* pEntries) {
        std::sort(pEntries->begin(), pEntries->end(), [](const auto& a, const auto& b) {
            return a.phraseId < b.phraseId;
        });
        QList<int> ids;
        ids.reserve(pEntries->size());
        for (const auto& entry : std::as_const(*pEntries)) {
            ids.append(entry.phraseId);
        }
        return ids;
    };
    const QList<int> sourceIds = sortedIds(&sources);
    const QList<int> introIds = sortedIds(&intros);
    if (sourceIds == m_tableSources && introIds == m_tableIntros) {
        return true;
    }

    PerformanceTimer timer;
    timer.start();
    m_table.clear();
    m_tableSources.clear();
    m_tableIntros.clear();
    QSet<int> all(sourceIds.cbegin(), sourceIds.cend());
    all.unite(QSet<int>(introIds.cbegin(), introIds.cend()));
    if (!m_atlas.fetchVectors(all, m_cancel) ||
            !m_table.build(m_atlas, sources, intros, m_cancel)) {
        return false;
    }
    m_tableSources = sourceIds;
    m_tableIntros = introIds;
    kLogger.info() << "Compared" << sourceIds.size() << "outro with"
                   << introIds.size() << "intro phrases in"
                   << timer.elapsed().debugMillisWithUnit();
    return true;
}

void RecommendationWorker::process(const RecommendationRequest& request) {
    if (m_cancel.load() || request.serial != m_latestSerial.load()) {
        return;
    }
    if (m_atlas.isOutdated(request.atlasPath)) {
        m_table.clear();
        m_tableSources.clear();
        m_tableIntros.clear();
        m_scaleQuiet.clear();
        m_scaleGrooves.clear();
        m_atlas.load(request.atlasPath, m_cancel);
        if (m_cancel.load()) {
            return;
        }
        emit atlasLoaded(m_atlas.status(), m_atlas.index());
    }

    Recommendations result;
    result.atlasStatus = m_atlas.status();
    result.atlasPath = request.atlasPath;
    result.trackId = request.trackId;
    result.chosenStart = request.chosenStart;

    QHash<int, LibraryTrack> tracks;
    if (result.atlasStatus == PhraseAtlas::Status::Ok && !readLibrary(&tracks)) {
        result.atlasStatus = PhraseAtlas::Status::Unreadable;
    }
    if (result.atlasStatus != PhraseAtlas::Status::Ok) {
        emit finished(result);
        return;
    }
    for (auto it = request.livePhrases.cbegin(); it != request.livePhrases.cend(); ++it) {
        const auto track = tracks.find(it.key());
        if (track != tracks.end()) {
            track->phrases = it.value();
        }
    }
    if (!updateTable(tracks)) {
        if (!m_cancel.load()) {
            result.atlasStatus = PhraseAtlas::Status::Unreadable;
            emit finished(result);
        }
        return;
    }

    const auto sourceTrack = tracks.constFind(request.trackId);
    if (sourceTrack != tracks.constEnd()) {
        result.sampleRate = sourceTrack->info.sampleRate;
        SourceBlocks sources;
        if (request.chosenStart) {
            const std::optional<PhraseBlock> chosen =
                    buildSingleBlock(sourceTrack->phrases, *request.chosenStart);
            if (chosen) {
                sources.blocks.append(*chosen);
                const int id = m_atlas.index().value(PhraseKey::fromFrames(request.trackId,
                                                             chosen->startFrame(),
                                                             chosen->endFrame()),
                        -1);
                if (id >= 0 && !m_tableSources.contains(id) && !m_tableIntros.isEmpty()) {
                    const std::vector<PairSimilarity> similarities =
                            m_atlas.compare({id}, m_tableIntros, m_cancel);
                    if (m_cancel.load()) {
                        return;
                    }
                    if (similarities.empty()) {
                        result.atlasStatus = PhraseAtlas::Status::Unreadable;
                        emit finished(result);
                        return;
                    }
                    m_table.setExtraSource(id, similarities);
                }
            }
        } else {
            sources = buildSourceBlocks(
                    sourceTrack->phrases, sourceTrack->framesPerBeat());
        }
        for (const PhraseBlock& block : sources.blocks) {
            SourceGroup group;
            group.block = block;
            group.isGrooveFallback = sources.isGrooveFallback;
            group.isChosen = request.chosenStart.has_value();
            group.hasVectors = std::any_of(block.phrases.cbegin(),
                    block.phrases.cend(),
                    [&](const PhraseSpan& phrase) {
                        return m_atlas.index().contains(PhraseKey::fromFrames(
                                request.trackId, phrase.startFrame, phrase.endFrame));
                    });
            for (const LibraryTrack& track : std::as_const(tracks)) {
                if (track.info.trackId == request.trackId) {
                    continue;
                }
                const QList<PhraseBlock> intros = buildTargetBlocks(
                        track.phrases, track.framesPerBeat());
                TrackInfo info = track.info;
                if (!intros.isEmpty()) {
                    info.blocks = buildAllBlocks(track.phrases, track.framesPerBeat());
                }
                for (const PhraseBlock& intro : intros) {
                    const std::optional<BlockMatch> match = matchBlocks(m_table,
                            m_atlas.index(),
                            request.trackId,
                            block,
                            track.info.trackId,
                            intro);
                    if (match) {
                        Candidate candidate;
                        candidate.track = info;
                        candidate.source = block;
                        candidate.intro = intro;
                        candidate.match = *match;
                        group.candidates.append(candidate);
                    }
                }
            }
            std::sort(group.candidates.begin(),
                    group.candidates.end(),
                    [](const Candidate& a, const Candidate& b) {
                        if (a.match.score() != b.match.score()) {
                            return a.match.score() > b.match.score();
                        }
                        // The hash has no order: keep the list stable.
                        return std::pair(a.track.trackId, a.intro.startFrame()) <
                                std::pair(b.track.trackId, b.intro.startFrame());
                    });
            result.groups.append(group);
        }
    }
    emit finished(result);

    // Afterwards: this takes longer, and the first tab need not wait for it.
    if (request.withPairs && sourceTrack != tracks.constEnd()) {
        processPairs(request, tracks);
    }
}

bool RecommendationWorker::updateScales(const QHash<int, QList<AnalyzedPhrase>>& phrases) {
    QList<int> quiet;
    QList<int> grooves;
    QHash<int, int> trackIds;
    QHash<int, PhraseTraits> traits;
    for (auto it = phrases.cbegin(); it != phrases.cend(); ++it) {
        for (const AnalyzedPhrase& phrase : it.value()) {
            if (phrase.atlasId < 0 || phrase.traits.isShort ||
                    (phrase.traits.role != PhraseRole::Quiet &&
                            phrase.traits.role != PhraseRole::Groove)) {
                continue;
            }
            (phrase.traits.role == PhraseRole::Quiet ? quiet : grooves).append(phrase.atlasId);
            trackIds.insert(phrase.atlasId, it.key());
            traits.insert(phrase.atlasId, phrase.traits);
        }
    }
    std::sort(quiet.begin(), quiet.end());
    std::sort(grooves.begin(), grooves.end());
    if (quiet == m_scaleQuiet && grooves == m_scaleGrooves) {
        return true;
    }
    m_scaleQuiet.clear();
    m_scaleGrooves.clear();

    const QList<int> quietSample = spreadSample(quiet, kScalePhrases);
    const QList<int> grooveSample = spreadSample(grooves, kScalePhrases);
    // Only pairs of different tracks: those are the ones that can be
    // recommended.
    const auto buildScales = [&](const QList<int>& sample, Scales* pScales) {
        const std::vector<PairSimilarity> similarities =
                m_atlas.compare(sample, sample, m_cancel);
        if (similarities.empty() && !sample.isEmpty()) {
            return false;
        }
        std::vector<float> mert;
        std::vector<float> clap;
        for (qsizetype a = 0; a < sample.size(); ++a) {
            for (qsizetype b = 0; b < a; ++b) {
                if (trackIds.value(sample[a]) != trackIds.value(sample[b])) {
                    const PairSimilarity& pair = similarities[a * sample.size() + b];
                    mert.push_back(pair.mert);
                    clap.push_back(pair.clap);
                }
            }
        }
        *pScales = Scales{RankScale(std::move(mert)), RankScale(std::move(clap))};
        return true;
    };
    if (!buildScales(quietSample, &m_blendScales) ||
            !buildScales(grooveSample, &m_grooveScales)) {
        return false;
    }
    std::vector<float> keys;
    for (const int a : quietSample) {
        for (const int b : grooveSample) {
            if (trackIds.value(a) == trackIds.value(b)) {
                continue;
            }
            if (const std::optional<float> fit = keyFit(traits[a], traits[b])) {
                keys.push_back(*fit);
            }
        }
    }
    m_keyScale = RankScale(std::move(keys));
    m_scaleQuiet = quiet;
    m_scaleGrooves = grooves;
    return true;
}

void RecommendationWorker::processPairs(const RecommendationRequest& request,
        const QHash<int, LibraryTrack>& tracks) {
    PerformanceTimer timer;
    timer.start();
    PhrasePairs result;
    result.trackId = request.trackId;
    result.sampleRate = tracks.value(request.trackId).info.sampleRate;

    QHash<int, QList<AnalyzedPhrase>> phrases;
    for (const LibraryTrack& track : tracks) {
        phrases.insert(track.info.trackId,
                analyzePhrases(track.info.trackId,
                        track.phrases,
                        track.framesPerBeat(),
                        m_atlas));
    }
    result.sourcePhrases = phrases.value(request.trackId);
    if (!updateScales(phrases)) {
        if (!m_cancel.load()) {
            emit pairsFinished(result);
        }
        return;
    }

    // Everything that can be compared at all. What sounds alike is only of
    // interest within one role, but the few more do not matter.
    QList<int> sourceIds;
    QHash<int, int> sourceRows;
    for (const AnalyzedPhrase& phrase : std::as_const(result.sourcePhrases)) {
        if (phrase.atlasId >= 0 && phrase.traits.role != PhraseRole::None) {
            sourceRows.insert(phrase.atlasId, static_cast<int>(sourceIds.size()));
            sourceIds.append(phrase.atlasId);
        }
    }
    QList<int> targetIds;
    QHash<int, int> targetColumns;
    for (auto it = phrases.cbegin(); it != phrases.cend(); ++it) {
        if (it.key() == request.trackId) {
            continue;
        }
        for (const AnalyzedPhrase& phrase : it.value()) {
            if (phrase.atlasId >= 0 && phrase.traits.role != PhraseRole::None) {
                targetColumns.insert(phrase.atlasId, static_cast<int>(targetIds.size()));
                targetIds.append(phrase.atlasId);
            }
        }
    }
    const std::vector<PairSimilarity> similarities =
            sourceIds.isEmpty() || targetIds.isEmpty()
            ? std::vector<PairSimilarity>()
            : m_atlas.compare(sourceIds, targetIds, m_cancel);
    if (similarities.empty()) {
        if (!m_cancel.load()) {
            emit pairsFinished(result);
        }
        return;
    }

    for (const LibraryTrack& track : tracks) {
        if (track.info.trackId == request.trackId) {
            continue;
        }
        TrackPairs entry;
        entry.info = track.info;
        entry.phrases = phrases.value(track.info.trackId);
        for (const AnalyzedPhrase& phrase : std::as_const(entry.phrases)) {
            entry.info.blocks.append(phrase.block.phrases.first());
        }
        for (int s = 0; s < result.sourcePhrases.size(); ++s) {
            const AnalyzedPhrase& source = result.sourcePhrases[s];
            const int row = sourceRows.value(source.atlasId, -1);
            if (row < 0) {
                continue;
            }
            for (int t = 0; t < entry.phrases.size(); ++t) {
                const AnalyzedPhrase& target = entry.phrases[t];
                const int column = targetColumns.value(target.atlasId, -1);
                const std::optional<PairKind> kind =
                        pairKind(source.traits.role, target.traits.role);
                if (column < 0 || !kind) {
                    continue;
                }
                PhrasePair pair;
                pair.source = s;
                pair.target = t;
                pair.kind = *kind;
                const std::optional<float> fit = keyFit(source.traits, target.traits);
                if (fit) {
                    pair.key = m_keyScale.rank(*fit);
                }
                if (isLayer(*kind)) {
                    if (!fit) {
                        // Nothing to go by.
                        continue;
                    }
                    pair.score = *fit;
                } else {
                    const PairSimilarity& similarity = similarities
                            [static_cast<size_t>(row) * targetIds.size() + column];
                    const Scales& scales =
                            *kind == PairKind::Blend ? m_blendScales : m_grooveScales;
                    pair.score = similarity.mert;
                    pair.mert = scales.mert.rank(similarity.mert);
                    pair.clap = scales.clap.rank(similarity.clap);
                }
                entry.pairs.append(pair);
            }
        }
        if (!entry.pairs.isEmpty()) {
            result.tracks.append(entry);
        }
    }
    // The hash has no order: keep the lists stable.
    std::sort(result.tracks.begin(),
            result.tracks.end(),
            [](const TrackPairs& a, const TrackPairs& b) {
                return a.info.trackId < b.info.trackId;
            });
    kLogger.info() << "Compared" << sourceIds.size() << "with" << targetIds.size()
                   << "phrases in" << timer.elapsed().debugMillisWithUnit();
    emit pairsFinished(result);
}

} // namespace recommendations
} // namespace mixxx
