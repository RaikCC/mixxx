#include "mixer/referencehotcues.h"

#include "control/controlobject.h"
#include "mixer/basetrackplayer.h"
#include "moc_referencehotcues.cpp"
#include "track/track.h"

namespace {
const QString kIsReference = QStringLiteral("reference_hotcues");
const QString kPartner = QStringLiteral("reference_partner");
const QString kAvailable = QStringLiteral("reference_hotcues_available");
} // anonymous namespace

ReferenceHotcues::DeckState::DeckState(const QString& group)
        : isReference(group, kIsReference),
          partner(group, kPartner),
          available(group, kAvailable) {
}

ReferenceHotcues::ReferenceHotcues(QObject* pParent)
        : QObject(pParent) {
}

ReferenceHotcues::~ReferenceHotcues() = default;

// static
mixxx::HotcueBank ReferenceHotcues::currentBank(const QString& group) {
    const ConfigKey key(group, kIsReference);
    if (!ControlObject::exists(key) || ControlObject::get(key) == 0.0) {
        return mixxx::HotcueBank();
    }
    return mixxx::HotcueBank::reference(mixxx::HotcueBank::partnerFromControl(
            ControlObject::get(ConfigKey(group, kPartner))));
}

void ReferenceHotcues::addDeck(BaseTrackPlayer* pDeck) {
    const size_t deck = m_decks.size();
    m_decks.push_back(std::make_unique<DeckState>(pDeck->getGroup()));
    // Not loadingTrack(): until the new track has arrived the deck still
    // plays the old one.
    connect(pDeck,
            &BaseTrackPlayer::newTrackLoaded,
            this,
            [this, deck](TrackPointer pTrack) { setTrack(deck, pTrack); });
    connect(pDeck, &BaseTrackPlayer::playerEmpty, this, [this, deck]() {
        setTrack(deck, TrackPointer());
    });
}

void ReferenceHotcues::setTrack(size_t deck, const TrackPointer& pTrack) {
    DeckState& state = *m_decks[deck];
    disconnect(state.cuesConnection);
    state.pTrack = pTrack;
    if (pTrack) {
        // Hotcues are also set from the thread of the controllers; this
        // object only works in its own.
        state.cuesConnection = connect(pTrack.get(),
                &Track::cuesUpdated,
                this,
                [this, deck]() { updatePair(deck, false); });
    }
    updatePair(deck, true);
}

void ReferenceHotcues::updatePair(size_t deck, bool trackChanged) {
    const size_t first = deck - deck % 2;
    if (first + 1 >= m_decks.size()) {
        return;
    }
    DeckState& a = *m_decks[first];
    DeckState& b = *m_decks[first + 1];
    const TrackPointer pTrackA = a.pTrack.lock();
    const TrackPointer pTrackB = b.pTrack.lock();
    TrackId idA;
    TrackId idB;
    // The same track twice is no pair.
    if (pTrackA && pTrackB && pTrackA->getId() != pTrackB->getId()) {
        idA = pTrackA->getId();
        idB = pTrackB->getId();
    }
    const bool isAvailable = idA.isValid() && idB.isValid() &&
            (pTrackA->hasReferenceCues(idB) || pTrackB->hasReferenceCues(idA));
    const bool wasAvailable = a.available.toBool();

    a.partner.set(mixxx::HotcueBank::partnerToControl(idB));
    b.partner.set(mixxx::HotcueBank::partnerToControl(idA));
    a.available.set(isAvailable ? 1.0 : 0.0);
    b.available.set(isAvailable ? 1.0 : 0.0);
    if (trackChanged || (isAvailable && !wasAvailable)) {
        a.isReference.set(isAvailable ? 1.0 : 0.0);
        b.isReference.set(isAvailable ? 1.0 : 0.0);
    }
}
