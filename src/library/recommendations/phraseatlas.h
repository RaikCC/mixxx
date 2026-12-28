#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <array>
#include <atomic>
#include <optional>
#include <vector>

#include "library/recommendations/phraseblocks.h"

class QSqlDatabase;
class QSqlQuery;

namespace mixxx {
namespace recommendations {

/// The two sound models a recommendation is based on.
enum class Model {
    Mert = 0,
    Clap = 1,
};
constexpr int kNumModels = 2;

/// How well a phrase fits each of the 24 keys, in the order of ChromaticKey.
using KeyProfile = std::array<float, 24>;

/// What the atlas has measured in the stems of a phrase.
struct PhraseSound {
    /// Loudness in LUFS after the track was levelled; silence is -70.
    bool hasStems{false};
    float drums{-70.f};
    float bass{-70.f};
    float vocals{-70.f};
    /// The key without the drums.
    bool hasKey{false};
    float keyStrength{0.f};
    KeyProfile keyProfile{};
};

/// How alike two phrases sound, per model.
struct PairSimilarity {
    float mert{0.f};
    float clap{0.f};
};

/// The "Phrasen-Atlas": an SQLite database next to the Mixxx database that
/// holds, for every phrase, what two neural networks make of its sound. It is
/// written by ~/phrasen-atlas/atlas.py and only ever read here.
///
/// Not thread-safe, used by the worker thread of RecommendationService only.
/// The file is opened for the time of a read and closed again, so atlas.py
/// can write while Mixxx is running.
class PhraseAtlas {
  public:
    enum class Status {
        NotLoaded,
        Ok,
        FileMissing,
        /// Not an SQLite file, or not with the tables we need.
        Unreadable,
        Cancelled,
    };

    /// Reads the index and the average sound of each model. The vectors stay
    /// in the file until they are asked for.
    Status load(const QString& path, const std::atomic<bool>& cancel);

    /// Whether the file is another one, or was written, since load().
    bool isOutdated(const QString& path) const;

    Status status() const {
        return m_status;
    }

    /// The phrases with vectors of both models.
    const QHash<PhraseKey, int>& index() const {
        return m_index;
    }

    /// Levels and keys. Empty if the atlas has none; that is no error.
    const QHash<int, PhraseSound>& sounds() const {
        return m_sounds;
    }

    /// Compares each of `sources` with each of `targets`: one row per source.
    /// The targets are read one by one and dropped again, together they take
    /// hundreds of megabytes. All must be in the index. Empty on a
    /// read error or if cancelled.
    std::vector<PairSimilarity> compare(const QList<int>& sources,
            const QList<int>& targets,
            const std::atomic<bool>& cancel) const;

    /// The vector of one phrase: the average sound subtracted, scaled so that
    /// the dot product of two of them is their similarity (-1..1). Null if it
    /// has not been fetched.
    const std::vector<float>* vector(Model model, int phraseId) const;

    /// Makes the vectors of these phrases, and only these, available.
    /// Returns false on a read error or if cancelled.
    bool fetchVectors(const QSet<int>& phraseIds, const std::atomic<bool>& cancel);

  private:
    struct ModelData {
        /// Per layer: the mean of the normalized vectors.
        std::vector<float> mean;
        QHash<int, std::vector<float>> vectors;
    };

    Status readIndex(const std::atomic<bool>& cancel);
    void readSounds(const QSqlDatabase& database);
    static QSqlQuery vectorQuery(const QSqlDatabase& database);
    /// Reads one vector and prepares it as vector() describes.
    bool readVector(QSqlQuery* pQuery,
            int model,
            int phraseId,
            std::vector<float>* pValues) const;

    QString m_path;
    QDateTime m_modified;
    qint64 m_size{-1};
    Status m_status{Status::NotLoaded};
    QHash<PhraseKey, int> m_index;
    QHash<int, PhraseSound> m_sounds;
    ModelData m_models[kNumModels];
};

/// The similarity of every phrase one can mix out of with every intro phrase,
/// and where each stands among all of them.
///
/// The raw numbers of the two models are not comparable, neither with each
/// other nor with common sense (two arbitrary techno phrases are "95 %"
/// alike). The rank is: 0.98 means more alike than 98 % of all pairs.
class SimilarityTable {
  public:
    struct Entry {
        int phraseId{-1};
        int trackId{-1};
    };

    /// Calculates everything. This is the only expensive step; it is repeated
    /// only if the set of phrases changed. Returns false if cancelled.
    bool build(const PhraseAtlas& atlas,
            const QList<Entry>& sources,
            const QList<Entry>& intros,
            const std::atomic<bool>& cancel);

    /// One more phrase to mix out of, in place of the one added before. Its
    /// ranks are those among the pairs of the table. `similarities` has one
    /// value per intro, in the order given to build().
    void setExtraSource(int phraseId, const std::vector<PairSimilarity>& similarities);

    /// The rank of a pair per model, 0..1, or nothing if one of the phrases
    /// is not in the table.
    std::optional<PairSimilarity> rank(int sourcePhraseId, int introPhraseId) const;

    void clear();

  private:
    QHash<int, int> m_sourceRows;
    QHash<int, int> m_introColumns;
    std::vector<PairSimilarity> m_ranks;
    /// All pairs of different tracks, sorted, per model.
    std::vector<float> m_mertReference;
    std::vector<float> m_clapReference;
    int m_extraSource{-1};
    std::vector<PairSimilarity> m_extraRanks;
};

/// The best match between two blocks.
struct BlockMatch {
    /// Positions within the two blocks.
    int sourceIndex{-1};
    int introIndex{-1};
    /// Ranks of this pair, 0..1.
    double mert{0.0};
    double clap{0.0};

    double score() const {
        return (mert + clap) / 2.0;
    }
};

/// Compares every phrase of one block with every phrase of the other; the
/// best pair counts, both shown values are of that pair. Nothing if no pair
/// has vectors.
std::optional<BlockMatch> matchBlocks(const SimilarityTable& table,
        const QHash<PhraseKey, int>& index,
        int sourceTrackId,
        const PhraseBlock& source,
        int introTrackId,
        const PhraseBlock& intro);

} // namespace recommendations
} // namespace mixxx
