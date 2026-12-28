#include "library/recommendations/phraseatlas.h"

#include <QFileInfo>
#include <QFloat16>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QTimeZone>
#include <QUuid>
#include <QVariant>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "util/assert.h"
#include "util/logger.h"

namespace mixxx {
namespace recommendations {

namespace {

const Logger kLogger("PhraseAtlas");

/// How a model is stored (see atlas.py). MERT yields one vector per layer of
/// the network; two phrases are compared layer by layer and the similarities
/// averaged.
struct ModelFormat {
    QLatin1String name;
    int layers;
    int dimensions;
    bool isFloat16;

    int values() const {
        return layers * dimensions;
    }
    qsizetype bytes() const {
        return static_cast<qsizetype>(values()) * (isFloat16 ? 2 : 4);
    }
};

const ModelFormat kFormats[kNumModels] = {
        {QLatin1String("mert2"), 24, 1024, true},
        {QLatin1String("clap2"), 1, 960, false},
};

/// Bytes to values, in little endian as numpy wrote them.
bool decode(const QByteArray& blob, const ModelFormat& format, std::vector<float>* pValues) {
    if (blob.size() != format.bytes()) {
        return false;
    }
    static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN);
    pValues->resize(format.values());
    if (format.isFloat16) {
        // Copied first: the blob has no guaranteed alignment.
        std::vector<qfloat16> half(format.values());
        std::memcpy(half.data(), blob.constData(), blob.size());
        qFloatFromFloat16(pValues->data(), half.data(), format.values());
    } else {
        std::memcpy(pValues->data(), blob.constData(), blob.size());
    }
    return true;
}

/// Scales every layer to `length`.
void normalizeLayers(std::vector<float>* pValues, const ModelFormat& format, float length) {
    for (int layer = 0; layer < format.layers; ++layer) {
        float* const p = pValues->data() + static_cast<size_t>(layer) * format.dimensions;
        float sum = 0.f;
        for (int i = 0; i < format.dimensions; ++i) {
            sum += p[i] * p[i];
        }
        const float scale = sum > 0.f ? length / std::sqrt(sum) : 0.f;
        for (int i = 0; i < format.dimensions; ++i) {
            p[i] *= scale;
        }
    }
}

float dot(const std::vector<float>& a, const std::vector<float>& b) {
    const float* const pA = a.data();
    const float* const pB = b.data();
    const size_t n = a.size();
    float sum = 0.f;
    for (size_t i = 0; i < n; ++i) {
        sum += pA[i] * pB[i];
    }
    return sum;
}

/// A read-only connection of its own, closed at the end of the scope.
class AtlasConnection {
  public:
    explicit AtlasConnection(const QString& path)
            : m_name(QStringLiteral("phrase-atlas-") +
                      QUuid::createUuid().toString(QUuid::WithoutBraces)) {
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        m_db.setDatabaseName(path);
        m_db.setConnectOptions(
                QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=3000"));
        if (!m_db.open()) {
            kLogger.warning() << "Cannot open" << path << m_db.lastError();
        }
    }
    AtlasConnection(const AtlasConnection&) = delete;
    AtlasConnection& operator=(const AtlasConnection&) = delete;
    ~AtlasConnection() {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_name);
    }

    const QSqlDatabase& database() const {
        return m_db;
    }

  private:
    const QString m_name;
    QSqlDatabase m_db;
};

} // anonymous namespace

bool PhraseAtlas::isOutdated(const QString& path) const {
    if (m_status == Status::NotLoaded || m_status == Status::Cancelled || path != m_path) {
        return true;
    }
    const QFileInfo info(path);
    if (!info.exists()) {
        return m_status != Status::FileMissing;
    }
    return m_status == Status::FileMissing || info.size() != m_size ||
            info.lastModified(QTimeZone::UTC) != m_modified;
}

PhraseAtlas::Status PhraseAtlas::load(const QString& path, const std::atomic<bool>& cancel) {
    m_path = path;
    m_index.clear();
    m_sounds.clear();
    for (ModelData& model : m_models) {
        model.mean.clear();
        model.vectors.clear();
    }
    const QFileInfo info(path);
    if (!info.isFile()) {
        m_size = -1;
        m_status = Status::FileMissing;
        return m_status;
    }
    // Before reading: a write during the read makes it outdated again.
    m_modified = info.lastModified(QTimeZone::UTC);
    m_size = info.size();
    m_status = readIndex(cancel);
    if (m_status != Status::Ok) {
        m_index.clear();
    }
    return m_status;
}

PhraseAtlas::Status PhraseAtlas::readIndex(const std::atomic<bool>& cancel) {
    const AtlasConnection connection(m_path);
    if (!connection.database().isOpen()) {
        return Status::Unreadable;
    }

    QSet<int> usable[kNumModels];
    for (int m = 0; m < kNumModels; ++m) {
        const ModelFormat& format = kFormats[m];
        QSqlQuery query(connection.database());
        query.setForwardOnly(true);
        query.prepare(QStringLiteral(
                "SELECT vektor.phrase_id, vektor.vec FROM vektor "
                "JOIN phrase ON phrase.id=vektor.phrase_id "
                "WHERE vektor.signal='master' AND vektor.modell=:model "
                "AND phrase.aktiv=1"));
        query.bindValue(QStringLiteral(":model"), QString(format.name));
        if (!query.exec()) {
            kLogger.warning() << "Cannot read the vectors:" << query.lastError();
            return Status::Unreadable;
        }
        std::vector<double> sum(format.values(), 0.0);
        std::vector<float> values;
        while (query.next()) {
            if (cancel.load(std::memory_order_relaxed)) {
                return Status::Cancelled;
            }
            if (!decode(query.value(1).toByteArray(), format, &values)) {
                kLogger.warning() << "Ignoring a" << format.name
                                  << "vector of unexpected size, phrase"
                                  << query.value(0).toInt();
                continue;
            }
            normalizeLayers(&values, format, 1.f);
            for (size_t i = 0; i < values.size(); ++i) {
                sum[i] += values[i];
            }
            usable[m].insert(query.value(0).toInt());
        }
        if (query.lastError().isValid()) {
            kLogger.warning() << "Reading the vectors failed:" << query.lastError();
            return Status::Unreadable;
        }
        m_models[m].mean.resize(sum.size());
        const double count = std::max<double>(1.0, usable[m].size());
        std::transform(sum.cbegin(),
                sum.cend(),
                m_models[m].mean.begin(),
                [count](double value) { return static_cast<float>(value / count); });
    }

    QSqlQuery query(connection.database());
    query.setForwardOnly(true);
    if (!query.exec(QStringLiteral(
                "SELECT id, track_id, start_f, ende_f FROM phrase WHERE aktiv=1"))) {
        kLogger.warning() << "Cannot read the phrases:" << query.lastError();
        return Status::Unreadable;
    }
    while (query.next()) {
        const int id = query.value(0).toInt();
        if (usable[0].contains(id) && usable[1].contains(id)) {
            m_index.insert(PhraseKey{query.value(1).toInt(),
                                   query.value(2).toLongLong(),
                                   query.value(3).toLongLong()},
                    id);
        }
    }
    readSounds(connection.database());
    kLogger.info() << "Loaded" << m_index.size() << "phrases from" << m_path;
    return Status::Ok;
}

void PhraseAtlas::readSounds(const QSqlDatabase& database) {
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.exec(QStringLiteral(
                "SELECT phrase_id, signal, lufs FROM pegel "
                "WHERE signal IN ('drums', 'bass', 'vocals')"))) {
        kLogger.warning() << "The atlas has no levels:" << query.lastError();
        return;
    }
    while (query.next()) {
        PhraseSound& sound = m_sounds[query.value(0).toInt()];
        const QString signal = query.value(1).toString();
        // NULL: nothing to hear.
        const float level = query.value(2).isNull() ? -70.f : query.value(2).toFloat();
        sound.hasStems = true;
        if (signal == QLatin1String("drums")) {
            sound.drums = level;
        } else if (signal == QLatin1String("bass")) {
            sound.bass = level;
        } else {
            sound.vocals = level;
        }
    }
    // Tracks without stems only have the key of the master.
    if (!query.exec(QStringLiteral(
                "SELECT phrase_id, staerke, korr24 FROM tonart "
                "WHERE signal IN ('ohne_drums', 'master') "
                "ORDER BY signal='ohne_drums'"))) {
        kLogger.warning() << "The atlas has no keys:" << query.lastError();
        return;
    }
    while (query.next()) {
        const QByteArray blob = query.value(2).toByteArray();
        PhraseSound& sound = m_sounds[query.value(0).toInt()];
        if (blob.size() == static_cast<qsizetype>(sizeof(KeyProfile))) {
            sound.hasKey = true;
            sound.keyStrength = query.value(1).toFloat();
            std::memcpy(sound.keyProfile.data(), blob.constData(), sizeof(KeyProfile));
        }
    }
}

const std::vector<float>* PhraseAtlas::vector(Model model, int phraseId) const {
    const auto& vectors = m_models[static_cast<int>(model)].vectors;
    const auto it = vectors.constFind(phraseId);
    return it == vectors.constEnd() ? nullptr : &it.value();
}

bool PhraseAtlas::fetchVectors(const QSet<int>& phraseIds, const std::atomic<bool>& cancel) {
    if (m_status != Status::Ok) {
        return false;
    }
    const AtlasConnection connection(m_path);
    if (!connection.database().isOpen()) {
        return false;
    }
    for (int m = 0; m < kNumModels; ++m) {
        ModelData& model = m_models[m];
        model.vectors.removeIf([&phraseIds](const auto& it) {
            return !phraseIds.contains(it.key());
        });
        QSqlQuery query = vectorQuery(connection.database());
        for (const int id : phraseIds) {
            if (model.vectors.contains(id)) {
                continue;
            }
            if (cancel.load(std::memory_order_relaxed)) {
                return false;
            }
            std::vector<float> values;
            if (!readVector(&query, m, id, &values)) {
                return false;
            }
            model.vectors.insert(id, std::move(values));
        }
    }
    return true;
}

// static
QSqlQuery PhraseAtlas::vectorQuery(const QSqlDatabase& database) {
    QSqlQuery query(database);
    query.setForwardOnly(true);
    query.prepare(QStringLiteral(
            "SELECT vec FROM vektor WHERE phrase_id=:id "
            "AND signal='master' AND modell=:model"));
    return query;
}

bool PhraseAtlas::readVector(
        QSqlQuery* pQuery, int model, int phraseId, std::vector<float>* pValues) const {
    const ModelFormat& format = kFormats[model];
    pQuery->bindValue(QStringLiteral(":id"), phraseId);
    pQuery->bindValue(QStringLiteral(":model"), QString(format.name));
    if (!pQuery->exec() || !pQuery->next() ||
            !decode(pQuery->value(0).toByteArray(), format, pValues)) {
        kLogger.warning() << "Cannot read the vector of phrase" << phraseId
                          << pQuery->lastError();
        return false;
    }
    pQuery->finish();
    normalizeLayers(pValues, format, 1.f);
    const std::vector<float>& mean = m_models[model].mean;
    for (size_t i = 0; i < pValues->size(); ++i) {
        (*pValues)[i] -= mean[i];
    }
    // With this length per layer the dot product over all layers is the
    // average of the similarities of the layers.
    normalizeLayers(pValues, format, 1.f / std::sqrt(static_cast<float>(format.layers)));
    return true;
}

std::vector<PairSimilarity> PhraseAtlas::compare(const QList<int>& sources,
        const QList<int>& targets,
        const std::atomic<bool>& cancel) const {
    if (m_status != Status::Ok) {
        return {};
    }
    const AtlasConnection connection(m_path);
    if (!connection.database().isOpen()) {
        return {};
    }
    std::vector<PairSimilarity> result(
            static_cast<size_t>(sources.size()) * targets.size());
    for (int m = 0; m < kNumModels; ++m) {
        const auto pMember =
                m == static_cast<int>(Model::Mert) ? &PairSimilarity::mert : &PairSimilarity::clap;
        QSqlQuery query = vectorQuery(connection.database());
        std::vector<std::vector<float>> sourceVectors(sources.size());
        for (qsizetype s = 0; s < sources.size(); ++s) {
            if (!readVector(&query, m, sources[s], &sourceVectors[s])) {
                return {};
            }
        }
        std::vector<float> values;
        for (qsizetype t = 0; t < targets.size(); ++t) {
            if (cancel.load(std::memory_order_relaxed) ||
                    !readVector(&query, m, targets[t], &values)) {
                return {};
            }
            for (qsizetype s = 0; s < sources.size(); ++s) {
                result[static_cast<size_t>(s) * targets.size() + t].*pMember =
                        dot(sourceVectors[s], values);
            }
        }
    }
    return result;
}

namespace {

/// The share of the sorted values that is below `value`.
float rankIn(const std::vector<float>& reference, float value) {
    if (reference.empty()) {
        return 0.f;
    }
    const auto [lower, upper] =
            std::equal_range(reference.cbegin(), reference.cend(), value);
    const double below = static_cast<double>(lower - reference.cbegin());
    const double equal = static_cast<double>(upper - lower);
    return static_cast<float>(
            (below + equal / 2.0) / static_cast<double>(reference.size()));
}

} // anonymous namespace

void SimilarityTable::clear() {
    m_sourceRows.clear();
    m_introColumns.clear();
    m_ranks.clear();
    m_mertReference.clear();
    m_clapReference.clear();
    m_extraSource = -1;
    m_extraRanks.clear();
}

void SimilarityTable::setExtraSource(
        int phraseId, const std::vector<PairSimilarity>& similarities) {
    VERIFY_OR_DEBUG_ASSERT(static_cast<qsizetype>(similarities.size()) ==
            m_introColumns.size()) {
        return;
    }
    m_extraSource = phraseId;
    m_extraRanks.clear();
    m_extraRanks.reserve(similarities.size());
    for (const PairSimilarity& similarity : similarities) {
        m_extraRanks.push_back(PairSimilarity{rankIn(m_mertReference, similarity.mert),
                rankIn(m_clapReference, similarity.clap)});
    }
}

bool SimilarityTable::build(const PhraseAtlas& atlas,
        const QList<Entry>& sources,
        const QList<Entry>& intros,
        const std::atomic<bool>& cancel) {
    clear();
    const size_t columns = intros.size();
    std::vector<PairSimilarity> similarities(sources.size() * columns);
    for (qsizetype row = 0; row < sources.size(); ++row) {
        const auto* pMertA = atlas.vector(Model::Mert, sources[row].phraseId);
        const auto* pClapA = atlas.vector(Model::Clap, sources[row].phraseId);
        VERIFY_OR_DEBUG_ASSERT(pMertA && pClapA) {
            return false;
        }
        for (size_t column = 0; column < columns; ++column) {
            if (cancel.load(std::memory_order_relaxed)) {
                return false;
            }
            const auto* pMertB = atlas.vector(Model::Mert, intros[column].phraseId);
            const auto* pClapB = atlas.vector(Model::Clap, intros[column].phraseId);
            VERIFY_OR_DEBUG_ASSERT(pMertB && pClapB) {
                return false;
            }
            similarities[row * columns + column] =
                    PairSimilarity{dot(*pMertA, *pMertB), dot(*pClapA, *pClapB)};
        }
    }

    // Ranks among the pairs of different tracks: those are the ones that can
    // be recommended.
    m_ranks.resize(similarities.size());
    const auto rankModel = [&](float PairSimilarity::* pMember,
                                   std::vector<float>* pReference) {
        std::vector<float>& reference = *pReference;
        reference.reserve(similarities.size());
        for (qsizetype row = 0; row < sources.size(); ++row) {
            for (size_t column = 0; column < columns; ++column) {
                if (sources[row].trackId != intros[column].trackId) {
                    reference.push_back(similarities[row * columns + column].*pMember);
                }
            }
        }
        std::sort(reference.begin(), reference.end());
        for (size_t i = 0; i < similarities.size(); ++i) {
            m_ranks[i].*pMember = rankIn(reference, similarities[i].*pMember);
        }
    };
    rankModel(&PairSimilarity::mert, &m_mertReference);
    rankModel(&PairSimilarity::clap, &m_clapReference);

    for (qsizetype row = 0; row < sources.size(); ++row) {
        m_sourceRows.insert(sources[row].phraseId, static_cast<int>(row));
    }
    for (size_t column = 0; column < columns; ++column) {
        m_introColumns.insert(intros[column].phraseId, static_cast<int>(column));
    }
    return true;
}

std::optional<PairSimilarity> SimilarityTable::rank(
        int sourcePhraseId, int introPhraseId) const {
    const int row = m_sourceRows.value(sourcePhraseId, -1);
    const int column = m_introColumns.value(introPhraseId, -1);
    if (column < 0) {
        return std::nullopt;
    }
    if (row < 0) {
        return sourcePhraseId >= 0 && sourcePhraseId == m_extraSource
                ? std::optional<PairSimilarity>(m_extraRanks[column])
                : std::nullopt;
    }
    return m_ranks[static_cast<size_t>(row) * m_introColumns.size() + column];
}

std::optional<BlockMatch> matchBlocks(const SimilarityTable& table,
        const QHash<PhraseKey, int>& index,
        int sourceTrackId,
        const PhraseBlock& source,
        int introTrackId,
        const PhraseBlock& intro) {
    std::optional<BlockMatch> best;
    for (int s = 0; s < source.phrases.size(); ++s) {
        const int sourceId = index.value(PhraseKey::fromFrames(sourceTrackId,
                                                 source.phrases[s].startFrame,
                                                 source.phrases[s].endFrame),
                -1);
        if (sourceId < 0) {
            continue;
        }
        for (int i = 0; i < intro.phrases.size(); ++i) {
            const int introId = index.value(PhraseKey::fromFrames(introTrackId,
                                                    intro.phrases[i].startFrame,
                                                    intro.phrases[i].endFrame),
                    -1);
            if (introId < 0) {
                continue;
            }
            const std::optional<PairSimilarity> rank = table.rank(sourceId, introId);
            if (!rank) {
                continue;
            }
            const BlockMatch match{s, i, rank->mert, rank->clap};
            if (!best || match.score() > best->score()) {
                best = match;
            }
        }
    }
    return best;
}

} // namespace recommendations
} // namespace mixxx
