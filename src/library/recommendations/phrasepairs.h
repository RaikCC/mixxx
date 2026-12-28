#pragma once

#include <QHash>
#include <QList>
#include <optional>
#include <vector>

#include "library/recommendations/phraseatlas.h"
#include "library/recommendations/phraseblocks.h"

namespace mixxx {
namespace recommendations {

/// What a phrase can be used for in the tabs "Blend", "Layer" and "Groove".
enum class PhraseRole {
    None,
    /// Next to no kick and bass, whatever the type.
    Quiet,
    /// A groove or a drop with drums.
    Groove,
    /// An intro or an outro with drums: good to put a quiet phrase over, but
    /// not to run along with a groove.
    Beat,
};

/// Where the key of a phrase comes from. Never from the whole track: a track
/// may change its key.
enum class KeyOrigin {
    Phrase,
    /// The phrase has no clear key, but the phrases around it have.
    Neighbours,
    /// There is no clear key around, either.
    Uncertain,
};

struct PhraseTraits {
    PhraseRole role{PhraseRole::None};
    /// Less than 16 beats: a fill, nothing to mix over.
    bool isShort{false};
    bool hasVocals{false};
    KeyOrigin keyOrigin{KeyOrigin::Uncertain};
    /// How well each of the 24 keys fits, in the order of ChromaticKey, with a
    /// mean of 0 and a length of 1. All zero if nothing is known.
    KeyProfile keyProfile{};

    bool hasKey() const;
    /// The best key as the number of a ChromaticKey, 0 if there is none.
    int keyId() const;
};

struct AnalyzedPhrase {
    /// A block of a single phrase. The other tabs merge adjoining phrases, but
    /// here a groove would last for minutes.
    PhraseBlock block;
    /// In the atlas, or -1.
    int atlasId{-1};
    PhraseTraits traits;
};

/// All phrases of a track in track order.
QList<AnalyzedPhrase> analyzePhrases(int trackId,
        QList<PhraseSpan> phrases,
        double framesPerBeat,
        const PhraseAtlas& atlas);

/// How well the keys go together, -1..1; nothing if one is not known.
std::optional<float> keyFit(const PhraseTraits& a, const PhraseTraits& b);

/// The ways two phrases can run at the same time.
enum class PairKind {
    /// Quiet with quiet, by timbre.
    Blend = 0,
    /// A quiet phrase of the other track over a groove, drop, intro or outro
    /// of the source, by key.
    LayerOverSource,
    /// The other way round.
    LayerOverTarget,
    /// Groove with groove, by timbre.
    Groove,
};
constexpr int kNumPairKinds = 4;

constexpr bool isLayer(PairKind kind) {
    return kind == PairKind::LayerOverSource || kind == PairKind::LayerOverTarget;
}

std::optional<PairKind> pairKind(PhraseRole source, PhraseRole target);

/// Turns a similarity into a rank: 0.98 is better than 98 % of a sample of all
/// the pairs in the library.
class RankScale {
  public:
    RankScale() = default;
    explicit RankScale(std::vector<float> sample);
    double rank(float value) const;

  private:
    std::vector<float> m_sorted;
};

struct PhrasePair {
    /// Indices into the phrases of the two tracks.
    int source{-1};
    int target{-1};
    PairKind kind{PairKind::Blend};
    /// What the list is sorted by: the similarity of the timbre (MERT) or, for
    /// the two kinds of layers, how well the keys fit.
    float score{0.f};
    /// Ranks, 0..1.
    double mert{0.0};
    double clap{0.0};
    std::optional<double> key;
};

/// The best pair of each kind for one track.
struct BestPair {
    PhrasePair pair;
    /// Other phrases of the target track that suit the same source phrase.
    QList<int> alsoFitting;
};

/// Which pairs count. Nothing: all.
struct PairLimits {
    /// The source phrase has to end after this frame: what is over cannot be
    /// mixed any more.
    std::optional<double> sourceFromFrame{};
    /// The target phrase has to start before this frame.
    std::optional<double> targetUntilFrame{};
    /// Short phrases, too.
    bool withShort{false};
    /// Only this source phrase, even if it is short.
    std::optional<int> source{};
};

/// The best of `pairs` of this kind.
std::optional<BestPair> bestPair(const QList<PhrasePair>& pairs,
        PairKind kind,
        const QList<AnalyzedPhrase>& sourcePhrases,
        const QList<AnalyzedPhrase>& targetPhrases,
        const PairLimits& limits);

/// At most `count` of the values, evenly spread.
QList<int> spreadSample(const QList<int>& values, int count);

} // namespace recommendations
} // namespace mixxx
