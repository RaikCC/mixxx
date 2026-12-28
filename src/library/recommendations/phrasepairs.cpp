#include "library/recommendations/phrasepairs.h"

#include <algorithm>
#include <cmath>

namespace mixxx {
namespace recommendations {

namespace {

/// Below this level (LUFS, the loudest phrase of a track being at -14) drums
/// and bass do not count. In techno the kick is mostly in the drums stem.
constexpr float kQuietLevel = -24.f;
constexpr float kVocalsLevel = -26.f;
/// Shorter phrases are fills, nothing to mix over.
constexpr double kMinBeats = 15.5;
/// From this strength on (of Essentia's KeyExtractor) a key is clear.
constexpr float kClearKeyStrength = 0.6f;
/// How far to look for a key if the phrase has none.
constexpr int kNeighbours = 2;
/// Other phrases light up from this rank on.
constexpr double kAlsoFittingRank = 0.9;

/// Mean 0 and length 1, so that a dot product is a correlation.
KeyProfile normalized(KeyProfile profile) {
    float mean = 0.f;
    for (const float value : profile) {
        mean += value;
    }
    mean /= static_cast<float>(profile.size());
    float sum = 0.f;
    for (float& value : profile) {
        value -= mean;
        sum += value * value;
    }
    // Not a comparison with 0: a constant profile leaves rounding errors.
    const float scale = sum > 1e-9f ? 1.f / std::sqrt(sum) : 0.f;
    for (float& value : profile) {
        value *= scale;
    }
    return profile;
}

PhraseRole roleOf(const PhraseSpan& phrase, const PhraseSound* pSound) {
    if (phrase.type == PhraseType::Trim) {
        return PhraseRole::None;
    }
    const bool isGrooveType =
            phrase.type == PhraseType::Groove || phrase.type == PhraseType::Drop;
    const bool isBeatType =
            phrase.type == PhraseType::Intro || phrase.type == PhraseType::Outro;
    if (!pSound || !pSound->hasStems) {
        // Without stems there is only the type to go by.
        if (isGrooveType) {
            return PhraseRole::Groove;
        }
        if (isBeatType) {
            return PhraseRole::Beat;
        }
        return phrase.type == PhraseType::Breakdown || phrase.type == PhraseType::Break
                ? PhraseRole::Quiet
                : PhraseRole::None;
    }
    if (pSound->drums < kQuietLevel && pSound->bass < kQuietLevel) {
        return PhraseRole::Quiet;
    }
    if (pSound->drums < kQuietLevel) {
        return PhraseRole::None;
    }
    return isGrooveType      ? PhraseRole::Groove
            : isBeatType ? PhraseRole::Beat
                         : PhraseRole::None;
}

} // anonymous namespace

bool PhraseTraits::hasKey() const {
    return std::any_of(keyProfile.cbegin(), keyProfile.cend(), [](float value) {
        return value != 0.f;
    });
}

int PhraseTraits::keyId() const {
    if (!hasKey()) {
        return 0;
    }
    return static_cast<int>(std::max_element(keyProfile.cbegin(), keyProfile.cend()) -
                   keyProfile.cbegin()) +
            1;
}

QList<AnalyzedPhrase> analyzePhrases(int trackId,
        QList<PhraseSpan> phrases,
        double framesPerBeat,
        const PhraseAtlas& atlas) {
    std::stable_sort(phrases.begin(),
            phrases.end(),
            [](const PhraseSpan& a, const PhraseSpan& b) {
                return a.startFrame < b.startFrame;
            });
    QList<AnalyzedPhrase> result;
    QList<const PhraseSound*> sounds;
    QHash<int, int> numbers;
    for (const PhraseSpan& phrase : std::as_const(phrases)) {
        AnalyzedPhrase analyzed;
        analyzed.block.type = phrase.type;
        analyzed.block.firstNumber = ++numbers[static_cast<int>(phrase.type)];
        analyzed.block.phrases.append(phrase);
        analyzed.atlasId = atlas.index().value(
                PhraseKey::fromFrames(trackId, phrase.startFrame, phrase.endFrame), -1);
        const auto sound = atlas.sounds().constFind(analyzed.atlasId);
        const PhraseSound* pSound =
                sound == atlas.sounds().constEnd() ? nullptr : &sound.value();
        analyzed.traits.role = roleOf(phrase, pSound);
        analyzed.traits.isShort = framesPerBeat > 0.0 &&
                phrase.endFrame - phrase.startFrame < kMinBeats * framesPerBeat;
        analyzed.traits.hasVocals =
                pSound && pSound->hasStems && pSound->vocals >= kVocalsLevel;
        sounds.append(pSound);
        result.append(analyzed);
    }

    for (int i = 0; i < result.size(); ++i) {
        PhraseTraits& traits = result[i].traits;
        if (sounds[i] && sounds[i]->hasKey && sounds[i]->keyStrength >= kClearKeyStrength) {
            traits.keyOrigin = KeyOrigin::Phrase;
            traits.keyProfile = normalized(sounds[i]->keyProfile);
            continue;
        }
        // The clearer and the closer, the more it counts.
        KeyProfile sum{};
        bool isClear = false;
        for (int distance = -kNeighbours; distance <= kNeighbours; ++distance) {
            const int j = i + distance;
            if (j < 0 || j >= result.size() || !sounds[j] || !sounds[j]->hasKey ||
                    phrases[j].type == PhraseType::Trim) {
                continue;
            }
            const float strength = sounds[j]->keyStrength;
            const float weight = strength * strength / static_cast<float>(1 + std::abs(distance));
            const KeyProfile profile = normalized(sounds[j]->keyProfile);
            for (size_t k = 0; k < sum.size(); ++k) {
                sum[k] += weight * profile[k];
            }
            isClear = isClear || strength >= kClearKeyStrength;
        }
        traits.keyOrigin = isClear ? KeyOrigin::Neighbours : KeyOrigin::Uncertain;
        traits.keyProfile = normalized(sum);
    }
    return result;
}

std::optional<float> keyFit(const PhraseTraits& a, const PhraseTraits& b) {
    if (!a.hasKey() || !b.hasKey()) {
        return std::nullopt;
    }
    float sum = 0.f;
    for (size_t i = 0; i < a.keyProfile.size(); ++i) {
        sum += a.keyProfile[i] * b.keyProfile[i];
    }
    return sum;
}

std::optional<PairKind> pairKind(PhraseRole source, PhraseRole target) {
    if (source == PhraseRole::None || target == PhraseRole::None) {
        return std::nullopt;
    }
    if (source == PhraseRole::Quiet) {
        return target == PhraseRole::Quiet ? PairKind::Blend : PairKind::LayerOverTarget;
    }
    if (target == PhraseRole::Quiet) {
        return PairKind::LayerOverSource;
    }
    return source == PhraseRole::Groove && target == PhraseRole::Groove
            ? std::optional<PairKind>(PairKind::Groove)
            : std::nullopt;
}

RankScale::RankScale(std::vector<float> sample)
        : m_sorted(std::move(sample)) {
    std::sort(m_sorted.begin(), m_sorted.end());
}

double RankScale::rank(float value) const {
    if (m_sorted.empty()) {
        return 0.0;
    }
    const auto [lower, upper] = std::equal_range(m_sorted.cbegin(), m_sorted.cend(), value);
    const double below = static_cast<double>(lower - m_sorted.cbegin());
    const double equal = static_cast<double>(upper - lower);
    return (below + equal / 2.0) / static_cast<double>(m_sorted.size());
}

std::optional<BestPair> bestPair(const QList<PhrasePair>& pairs,
        PairKind kind,
        const QList<AnalyzedPhrase>& sourcePhrases,
        const QList<AnalyzedPhrase>& targetPhrases,
        const PairLimits& limits) {
    const auto isTargetAllowed = [&](const PhrasePair& pair) {
        const AnalyzedPhrase& target = targetPhrases[pair.target];
        return (limits.withShort || !target.traits.isShort) &&
                (!limits.targetUntilFrame ||
                        target.block.startFrame() < *limits.targetUntilFrame);
    };
    const auto isSourceAllowed = [&](const PhrasePair& pair) {
        if (limits.source) {
            return pair.source == *limits.source;
        }
        const AnalyzedPhrase& source = sourcePhrases[pair.source];
        return (limits.withShort || !source.traits.isShort) &&
                (!limits.sourceFromFrame ||
                        source.block.endFrame() > *limits.sourceFromFrame);
    };
    const PhrasePair* pBest = nullptr;
    for (const PhrasePair& pair : pairs) {
        if (pair.kind != kind || !isTargetAllowed(pair) || !isSourceAllowed(pair)) {
            continue;
        }
        if (!pBest || pair.score > pBest->score) {
            pBest = &pair;
        }
    }
    if (!pBest) {
        return std::nullopt;
    }
    BestPair result{*pBest, {}};
    for (const PhrasePair& pair : pairs) {
        const double rank = isLayer(kind) ? pair.key.value_or(0.0) : pair.mert;
        if (pair.kind == kind && pair.source == pBest->source &&
                pair.target != pBest->target && isTargetAllowed(pair) && rank >= kAlsoFittingRank) {
            result.alsoFitting.append(pair.target);
        }
    }
    return result;
}

QList<int> spreadSample(const QList<int>& values, int count) {
    if (values.size() <= count) {
        return values;
    }
    QList<int> result;
    result.reserve(count);
    for (int i = 0; i < count; ++i) {
        result.append(values[static_cast<qsizetype>(
                static_cast<qint64>(i) * values.size() / count)]);
    }
    return result;
}

} // namespace recommendations
} // namespace mixxx
