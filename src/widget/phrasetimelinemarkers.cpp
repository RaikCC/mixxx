#include "widget/phrasetimelinemarkers.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace PhraseTimelineMarkers {

namespace {

/// The positions move with the play marker and are not exact. Two squares that
/// just touch must not count as overlapping in one frame and not in the next.
constexpr qreal kTolerance = 0.01;

/// Between a square and a name.
constexpr qreal kLabelGap = 2.0;

} // anonymous namespace

int size(qreal rowHeight, int minSize) {
    const int available = std::max(0, static_cast<int>(rowHeight));
    return std::min(std::max(static_cast<int>(rowHeight / 3.0), minSize), available);
}

int levels(qreal rowHeight, int size) {
    if (size <= 0) {
        return 1;
    }
    return std::max(1, static_cast<int>((rowHeight + kTolerance) / size));
}

QList<Slot> place(const QList<qreal>& lefts, int size, int levels) {
    QList<Slot> result;
    result.reserve(lefts.size());
    // Where the last square of each level ends.
    QList<qreal> ends(std::max(1, levels), std::numeric_limits<qreal>::lowest());
    for (const qreal left : lefts) {
        auto level = std::find_if(ends.begin(), ends.end(), [left](qreal end) {
            return end <= left + kTolerance;
        });
        Slot slot;
        if (level != ends.end()) {
            slot.left = left;
        } else {
            level = std::min_element(ends.begin(), ends.end(), [](qreal a, qreal b) {
                return a < b - kTolerance;
            });
            slot.left = *level;
        }
        slot.level = static_cast<int>(level - ends.begin());
        *level = slot.left + size;
        result.append(slot);
    }
    return result;
}

std::optional<qreal> roomForLabel(
        qreal from, qreal to, qreal width, const QList<Taken>& taken) {
    QList<Taken> sorted = taken;
    std::sort(sorted.begin(), sorted.end(), [](const Taken& a, const Taken& b) {
        return a.left < b.left;
    });
    qreal left = from;
    for (const Taken& square : std::as_const(sorted)) {
        if (square.left >= left + width + kLabelGap) {
            break;
        }
        // Not if the square has been passed already.
        left = std::max(left, square.right + kLabelGap);
    }
    if (left + width > to) {
        return std::nullopt;
    }
    return left;
}

} // namespace PhraseTimelineMarkers
