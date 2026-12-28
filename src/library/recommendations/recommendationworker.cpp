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

} // anonymous namespace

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
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.exec(QStringLiteral(
                "SELECT library.id, library.artist, library.title, library.key, "
                "library.key_id, library.bpm, library.samplerate, "
                "library.coverart_source, library.coverart_type, "
                "library.coverart_location, library.coverart_color, "
                "library.coverart_digest, library.coverart_hash, "
                "track_locations.location "
                "FROM library JOIN track_locations ON library.location=track_locations.id "
                "WHERE library.mixxx_deleted=0 AND track_locations.fs_deleted=0 "
                "AND library.id IN (SELECT track_id FROM track_phrases)"))) {
        kLogger.warning() << "Cannot read the library:" << query.lastError();
        return false;
    }
    while (query.next()) {
        LibraryTrack track;
        TrackInfo& info = track.info;
        info.trackId = query.value(0).toInt();
        info.artist = query.value(1).toString();
        info.title = query.value(2).toString();
        info.keyText = query.value(3).toString();
        info.keyId = query.value(4).toInt();
        info.bpm = query.value(5).toDouble();
        info.sampleRate = query.value(6).toDouble();
        info.location = query.value(13).toString();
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
        pTracks->insert(info.trackId, track);
    }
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
                buildPhraseBlocks(track.phrases, PhraseType::Intro, framesPerBeat));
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
        const SourceBlocks sources = buildSourceBlocks(
                sourceTrack->phrases, sourceTrack->framesPerBeat());
        for (const PhraseBlock& block : sources.blocks) {
            SourceGroup group;
            group.block = block;
            group.isGrooveFallback = sources.isGrooveFallback;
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
                const QList<PhraseBlock> intros = buildPhraseBlocks(
                        track.phrases, PhraseType::Intro, track.framesPerBeat());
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
                        group.candidates.append(Candidate{info, intro, *match});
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
}

} // namespace recommendations
} // namespace mixxx
