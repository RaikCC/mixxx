#pragma once

#include <QVariant>

#include "track/trackid.h"

namespace mixxx {

/// Which set of hotcues a deck works with: the ordinary ones of its track, or
/// the reference hotcues, a set of their own for each pair of tracks. A pair
/// has two sets, one in either track.
struct HotcueBank {
    bool isReference{false};
    /// The other track of the pair. Invalid if there is none; then there are
    /// no reference hotcues, and none can be set.
    TrackId partnerId;

    static HotcueBank reference(TrackId partnerId) {
        return HotcueBank{true, partnerId};
    }

    bool canHoldCues() const {
        return !isReference || partnerId.isValid();
    }

    /// The control `reference_partner` holds the id of the partner, or -1.
    static double partnerToControl(TrackId partnerId) {
        return partnerId.isValid() ? partnerId.toVariant().toInt() : -1.0;
    }
    static TrackId partnerFromControl(double value) {
        return value >= 0.0 ? TrackId(QVariant(static_cast<int>(value))) : TrackId();
    }

    friend bool operator==(const HotcueBank& a, const HotcueBank& b) {
        return a.isReference == b.isReference && a.partnerId == b.partnerId;
    }
};

} // namespace mixxx
