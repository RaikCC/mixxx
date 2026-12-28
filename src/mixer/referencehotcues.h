#pragma once

#include <QObject>
#include <memory>
#include <vector>

#include "control/controlproxy.h"
#include "track/hotcuebank.h"
#include "track/track_decl.h"

class BaseTrackPlayer;

/// Looks after the reference hotcues (see track/hotcuebank.h) of two decks
/// that are mixed with each other, 1 and 2 or 3 and 4: tells either deck which
/// track is on the other one, and switches both of them.
///
/// - Loading a track decides anew: if the pair has a reference hotcue in
///   either track, both decks work with the reference hotcues, otherwise with
///   the ordinary ones.
/// - The first reference hotcue of a pair switches both decks, too.
/// - Apart from that a deck stays as it is. The user switches it with
///   `reference_hotcues`, independently of the other one.
class ReferenceHotcues : public QObject {
    Q_OBJECT
  public:
    explicit ReferenceHotcues(QObject* pParent);
    ~ReferenceHotcues() override;

    /// To be called for each deck, in the order of their numbers.
    void addDeck(BaseTrackPlayer* pDeck);

    /// The hotcues this deck works with at the moment. Those of the track for
    /// players that are not decks.
    static mixxx::HotcueBank currentBank(const QString& group);

  private:
    struct DeckState {
        explicit DeckState(const QString& group);

        /// Weak: a track is saved when nobody holds it any more.
        TrackWeakPointer pTrack;
        QMetaObject::Connection cuesConnection;
        ControlProxy isReference;
        ControlProxy partner;
        ControlProxy available;
    };

    void setTrack(size_t deck, const TrackPointer& pTrack);
    void updatePair(size_t deck, bool trackChanged);

    std::vector<std::unique_ptr<DeckState>> m_decks;
};
