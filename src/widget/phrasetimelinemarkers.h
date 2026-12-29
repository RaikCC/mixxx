#pragma once

#include <QList>
#include <optional>

/// Where the hotcues go on a row of the phrase timeline (WPhraseTimeline), and
/// where the names of the phrases still find room next to them. Only the
/// arithmetic, in pixels.
namespace PhraseTimelineMarkers {

/// The side of a hotcue's square: a third of the row, but no less than the
/// user wants, and no more than the row is high. 0 if the row is too low for
/// anything.
int size(qreal rowHeight, int minSize);

/// How many squares fit on top of each other in the row, at least 1.
int levels(qreal rowHeight, int size);

/// The place of one square.
struct Slot {
    qreal left{0.0};
    /// 0 is the top of the row.
    int level{0};
};

/// Finds a place for squares that start at `lefts`, which has to be in
/// ascending order. Each starts where its hotcue is, as long as there is room:
/// one that would cover another goes below it. If that is not possible within
/// the row it is attached to the right of those that are in the way, and is
/// then no longer where its hotcue is. No two squares ever overlap.
QList<Slot> place(const QList<qreal>& lefts, int size, int levels);

/// A stretch of the row that is taken by a square.
struct Taken {
    qreal left{0.0};
    qreal right{0.0};
};

/// The leftmost place between `from` and `to` where a name `width` wide does
/// not touch a square, or nothing.
std::optional<qreal> roomForLabel(
        qreal from, qreal to, qreal width, const QList<Taken>& taken);

} // namespace PhraseTimelineMarkers
