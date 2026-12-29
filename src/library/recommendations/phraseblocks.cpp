#include "library/recommendations/phraseblocks.h"

#include <algorithm>
#include <cmath>

namespace mixxx {
namespace recommendations {

namespace {

void sortByStart(QList<PhraseSpan>* pPhrases) {
    std::stable_sort(pPhrases->begin(),
            pPhrases->end(),
            [](const PhraseSpan& a, const PhraseSpan& b) {
                return a.startFrame < b.startFrame;
            });
}

/// `next` is the phrase right after `previous`.
bool adjoin(const PhraseSpan& previous, const PhraseSpan& next, double framesPerBeat) {
    return previous.type == next.type &&
            (next.startFrame <= previous.endFrame ||
                    next.startFrame - previous.endFrame < framesPerBeat);
}

} // anonymous namespace

QList<PhraseBlock> buildPhraseBlocks(
        QList<PhraseSpan> phrases, PhraseType type, double framesPerBeat) {
    sortByStart(&phrases);
    QList<PhraseBlock> blocks;
    const PhraseSpan* pPrevious = nullptr;
    int number = 0;
    for (const PhraseSpan& phrase : std::as_const(phrases)) {
        if (phrase.type == type) {
            ++number;
            if (!pPrevious || !adjoin(*pPrevious, phrase, framesPerBeat)) {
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

std::optional<PhraseBlock> buildSingleBlock(
        const QList<PhraseSpan>& phrases, double startFrame) {
    const auto it = std::find_if(phrases.cbegin(),
            phrases.cend(),
            [startFrame](const PhraseSpan& phrase) {
                return phrase.startFrame == startFrame;
            });
    if (it == phrases.cend()) {
        return std::nullopt;
    }
    PhraseBlock block;
    block.type = it->type;
    block.firstNumber = 1 +
            static_cast<int>(std::count_if(phrases.cbegin(),
                    phrases.cend(),
                    [&](const PhraseSpan& phrase) {
                        return phrase.type == it->type && phrase.startFrame < startFrame;
                    }));
    block.phrases.append(*it);
    return block;
}

QList<PhraseSpan> buildAllBlocks(QList<PhraseSpan> phrases, double framesPerBeat) {
    sortByStart(&phrases);
    QList<PhraseSpan> blocks;
    for (const PhraseSpan& phrase : std::as_const(phrases)) {
        if (!blocks.isEmpty() && adjoin(blocks.last(), phrase, framesPerBeat)) {
            blocks.last().endFrame = std::max(blocks.last().endFrame, phrase.endFrame);
        } else {
            blocks.append(phrase);
        }
    }
    return blocks;
}

QList<int> layoutBlocks(const QList<PhraseSpan>& blocks, int width, int minWidth) {
    const auto count = static_cast<int>(blocks.size());
    if (count == 0 || width <= 0) {
        return {};
    }
    double total = 0.0;
    for (const PhraseSpan& block : blocks) {
        total += std::max(0.0, block.endFrame - block.startFrame);
    }
    const double fixed = std::min<double>(minWidth, static_cast<double>(width) / count);
    const double shared = width - fixed * count;
    QList<int> edges{0};
    double x = 0.0;
    for (const PhraseSpan& block : blocks) {
        const double share = total > 0.0
                ? std::max(0.0, block.endFrame - block.startFrame) / total
                : 1.0 / count;
        x += fixed + shared * share;
        edges.append(static_cast<int>(std::lround(x)));
    }
    return edges;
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

QList<PhraseBlock> buildTargetBlocks(const QList<PhraseSpan>& phrases, double framesPerBeat) {
    QList<PhraseBlock> blocks = buildPhraseBlocks(phrases, PhraseType::Intro, framesPerBeat);
    if (blocks.isEmpty()) {
        blocks = buildPhraseBlocks(phrases, PhraseType::Groove, framesPerBeat).mid(0, 1);
    }
    return blocks;
}

// static
void PhraseIndex::insert(int trackId, qint64 startFrame, qint64 endFrame, int phraseId) {
    m_tracks[trackId].append(Entry{startFrame, endFrame, phraseId});
    ++m_size;
}

int PhraseIndex::find(int trackId, double startFrame, double endFrame) const {
    const auto track = m_tracks.constFind(trackId);
    if (track == m_tracks.constEnd()) {
        return -1;
    }
    // The atlas stores whole frames, rounded like Python's round(): nearbyint()
    // rounds halves to even, too.
    const auto start = static_cast<qint64>(std::nearbyint(startFrame));
    const auto end = static_cast<qint64>(std::nearbyint(endFrame));
    int phraseId = -1;
    qint64 closest = 0;
    for (const Entry& entry : *track) {
        const qint64 startOff = std::abs(entry.startFrame - start);
        const qint64 endOff = std::abs(entry.endFrame - end);
        if (startOff > kToleranceFrames || endOff > kToleranceFrames) {
            continue;
        }
        if (phraseId < 0 || startOff + endOff < closest) {
            phraseId = entry.phraseId;
            closest = startOff + endOff;
        }
    }
    return phraseId;
}

void PhraseIndex::clear() {
    m_tracks.clear();
    m_size = 0;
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
