#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <optional>

#include "track/phrase.h"

namespace mixxx {
namespace recommendations {

/// One phrase as the recommendations need it: a plain value that can be
/// handed to the worker thread, unlike Phrase, which is a QObject.
struct PhraseSpan {
    PhraseType type{PhraseType::Intro};
    double startFrame{0.0};
    double endFrame{0.0};
};

/// Adjoining phrases of one type, e.g. the three phrases of a long outro.
/// They are one intro or outro to the DJ and are recommended as one.
struct PhraseBlock {
    PhraseType type{PhraseType::Intro};
    /// The number of the first phrase among all phrases of this type in the
    /// track, from 1: what "Outro 3" in the tooltip counts.
    int firstNumber{1};
    QList<PhraseSpan> phrases;

    double startFrame() const {
        return phrases.isEmpty() ? 0.0 : phrases.first().startFrame;
    }
    double endFrame() const {
        return phrases.isEmpty() ? 0.0 : phrases.last().endFrame;
    }
};

/// The blocks of phrases of `type`, in track order. Two phrases belong to the
/// same block if no other phrase is between them and the gap is less than one
/// beat (`framesPerBeat`; 0 if unknown, then only a gap of zero counts).
QList<PhraseBlock> buildPhraseBlocks(
        QList<PhraseSpan> phrases, PhraseType type, double framesPerBeat);

/// The phrase that starts at `startFrame`, as a block of its own.
std::optional<PhraseBlock> buildSingleBlock(
        const QList<PhraseSpan>& phrases, double startFrame);

/// All blocks of a track, in track order, each as one span of its type. Two
/// phrases of a type belong together under the same rule as above.
QList<PhraseSpan> buildAllBlocks(QList<PhraseSpan> phrases, double framesPerBeat);

/// Where to draw `count` blocks side by side in `width` pixels: count + 1
/// edges. The widths follow the lengths, but none is less than `minWidth`, so
/// each has room for a button; if that does not fit all are equally wide.
QList<int> layoutBlocks(const QList<PhraseSpan>& blocks, int width, int minWidth);

struct SourceBlocks {
    QList<PhraseBlock> blocks;
    /// The track has no outro; the only block is its last groove.
    bool isGrooveFallback{false};
};

/// Where one can mix out of a track: every outro block, or, without an outro,
/// the last groove block.
SourceBlocks buildSourceBlocks(const QList<PhraseSpan>& phrases, double framesPerBeat);

/// Where one can mix into a track: every intro block, or, without an intro, the
/// first groove block. The type of the blocks tells which.
QList<PhraseBlock> buildTargetBlocks(const QList<PhraseSpan>& phrases, double framesPerBeat);

/// Which phrase of the atlas a phrase of a track is: the one with the same
/// start and end.
///
/// "The same" leaves room for a millisecond. Moving a beatgrid rounds down to
/// whole frames, so moving it one step to the right and back again leaves it,
/// and all phrases, a frame off. That is nothing one could hear, the sound that
/// was measured is still the right one. A single step of the beatgrid is 5 ms
/// and does count as a change.
class PhraseIndex {
  public:
    /// In frames, 1 ms at 44.1 kHz. atlas.py has the same number.
    static constexpr qint64 kToleranceFrames = 44;

    void insert(int trackId, qint64 startFrame, qint64 endFrame, int phraseId);

    /// The id of the phrase in the atlas, or -1. If several are close enough,
    /// the closest.
    int find(int trackId, double startFrame, double endFrame) const;

    bool contains(int trackId, double startFrame, double endFrame) const {
        return find(trackId, startFrame, endFrame) >= 0;
    }

    qsizetype size() const {
        return m_size;
    }

    void clear();

  private:
    struct Entry {
        qint64 startFrame;
        qint64 endFrame;
        int phraseId;
    };
    /// Per track; a few dozen each.
    QHash<int, QList<Entry>> m_tracks;
    qsizetype m_size{0};
};

/// The tempo of a candidate relative to the source, in percent: +2.0 means the
/// candidate is 2 % faster. Nothing if one of the two is unknown.
std::optional<double> tempoDeviationPercent(double candidateBpm, double sourceBpm);

enum class TempoFilterMode {
    Both = 0,
    FasterOnly = 1,
    SlowerOnly = 2,
};

/// Whether a candidate passes the tempo filter. An unknown deviation passes:
/// the filter must not hide what it cannot judge.
bool passesTempoFilter(std::optional<double> deviationPercent,
        TempoFilterMode mode,
        double limitPercent);

} // namespace recommendations
} // namespace mixxx
