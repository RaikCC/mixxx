#include "library/recommendations/phraseblocks.h"

#include <algorithm>
#include <cmath>

namespace mixxx {
namespace recommendations {

QList<PhraseBlock> buildPhraseBlocks(
        QList<PhraseSpan> phrases, PhraseType type, double framesPerBeat) {
    std::stable_sort(phrases.begin(),
            phrases.end(),
            [](const PhraseSpan& a, const PhraseSpan& b) {
                return a.startFrame < b.startFrame;
            });
    QList<PhraseBlock> blocks;
    const PhraseSpan* pPrevious = nullptr;
    int number = 0;
    for (const PhraseSpan& phrase : std::as_const(phrases)) {
        if (phrase.type == type) {
            ++number;
            const bool adjoins = pPrevious && pPrevious->type == type &&
                    (phrase.startFrame <= pPrevious->endFrame ||
                            phrase.startFrame - pPrevious->endFrame < framesPerBeat);
            if (!adjoins) {
                PhraseBlock block;
                block.type = type;
                block.firstNumber = number;
                blocks.append(block);
            }
            blocks.last().phrases.append(phrase);
        }
        pPrevious = &phrase;
    }
    return blocks;
}

SourceBlocks buildSourceBlocks(const QList<PhraseSpan>& phrases, double framesPerBeat) {
    SourceBlocks result;
    result.blocks = buildPhraseBlocks(phrases, PhraseType::Outro, framesPerBeat);
    if (result.blocks.isEmpty()) {
        const QList<PhraseBlock> grooves =
                buildPhraseBlocks(phrases, PhraseType::Groove, framesPerBeat);
        if (!grooves.isEmpty()) {
            result.blocks.append(grooves.last());
            result.isGrooveFallback = true;
        }
    }
    return result;
}

// static
PhraseKey PhraseKey::fromFrames(int trackId, double startFrame, double endFrame) {
    // nearbyint() rounds halves to even, as Python does.
    return PhraseKey{trackId,
            static_cast<qint64>(std::nearbyint(startFrame)),
            static_cast<qint64>(std::nearbyint(endFrame))};
}

std::optional<double> tempoDeviationPercent(double candidateBpm, double sourceBpm) {
    if (!(candidateBpm > 0.0) || !(sourceBpm > 0.0)) {
        return std::nullopt;
    }
    return (candidateBpm / sourceBpm - 1.0) * 100.0;
}

bool passesTempoFilter(std::optional<double> deviationPercent,
        TempoFilterMode mode,
        double limitPercent) {
    if (!deviationPercent) {
        return true;
    }
    // Room for rounding, so that equal tempos pass both one-sided filters.
    constexpr double kEpsilon = 0.005;
    if (std::abs(*deviationPercent) > limitPercent + kEpsilon) {
        return false;
    }
    switch (mode) {
    case TempoFilterMode::FasterOnly:
        return *deviationPercent >= -kEpsilon;
    case TempoFilterMode::SlowerOnly:
        return *deviationPercent <= kEpsilon;
    case TempoFilterMode::Both:
        break;
    }
    return true;
}

} // namespace recommendations
} // namespace mixxx
