#include "waveform/phrasealignmentsnapshot.h"

#include <QElapsedTimer>
#include <QHash>
#include <cmath>
#include <memory>

#include "control/pollingcontrolproxy.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "track/track.h"
#include "util/math.h"
#include "waveform/phrasestyle.h"
#include "waveform/visualplayposition.h"

namespace {

/// How long a snapshot is reused. Well below the duration of a frame.
constexpr qint64 kMaxAgeMs = 8;

/// Duration of one swing of the pulsing highlight.
constexpr double kPulsePeriodMs = 1100.0;

struct DeckControls {
    explicit DeckControls(const QString& group)
            : trackSamples(group, QStringLiteral("track_samples"), ControlFlag::AllowMissingOrInvalid),
              trackSampleRate(group,
                      QStringLiteral("track_samplerate"),
                      ControlFlag::AllowMissingOrInvalid),
              rateRatio(group, QStringLiteral("rate_ratio"), ControlFlag::AllowMissingOrInvalid),
              pVisualPlayPosition(VisualPlayPosition::getVisualPlayPosition(group)) {
    }
    PollingControlProxy trackSamples;
    PollingControlProxy trackSampleRate;
    PollingControlProxy rateRatio;
    QSharedPointer<VisualPlayPosition> pVisualPlayPosition;
};

struct State {
    QElapsedTimer clock;
    qint64 computedAtMs{-1};
    PhraseAlignmentSnapshot::Snapshot snapshot;
    QHash<QString, std::shared_ptr<DeckControls>> controls;
};

State& state() {
    static State s_state;
    if (!s_state.clock.isValid()) {
        s_state.clock.start();
    }
    return s_state;
}

void compute(State* pState) {
    PhraseAlignmentSnapshot::Snapshot snapshot;
    PlayerInfo& playerInfo = PlayerInfo::instance();
    const int numDecks = playerInfo.numDecks();
    for (int i = 0; i < numDecks; ++i) {
        const QString group = PlayerManager::groupForDeck(i);
        const TrackPointer pTrack = playerInfo.getTrackInfo(group);
        if (!pTrack) {
            continue;
        }
        auto& pControls = pState->controls[group];
        if (!pControls) {
            pControls = std::make_shared<DeckControls>(group);
        }
        const double trackSamples = pControls->trackSamples.get();
        const double sampleRate = pControls->trackSampleRate.get();
        const double rateRatio = pControls->rateRatio.get();
        // The position of the last audio callback, as a fraction of the track.
        // All decks are updated in the same callback, so the positions of two
        // decks read here belong to the same moment.
        const double playPosition = pControls->pVisualPlayPosition
                ? pControls->pVisualPlayPosition->getEnginePlayPos()
                : -1.0;
        if (trackSamples <= 0.0 || sampleRate <= 0.0 || rateRatio <= 0.0 ||
                !pControls->pVisualPlayPosition->isValid()) {
            continue;
        }
        PhraseAlignmentSnapshot::DeckState deckState;
        deckState.group = group;
        deckState.number = i + 1;
        deckState.pTrack = pTrack;
        deckState.trackEnd = mixxx::audio::FramePos::fromEngineSamplePos(trackSamples);
        deckState.pBeats = pTrack->getBeats();
        deckState.deck.phrases = pTrack->getPhrases();
        deckState.deck.position =
                mixxx::audio::FramePos::fromEngineSamplePos(playPosition * trackSamples);
        deckState.deck.framesPerSecond = sampleRate * rateRatio;
        snapshot.decks.append(deckState);
    }

    // Every pair of decks, in both directions, over the whole of the tracks.
    QList<QSet<const Phrase*>> perDeck;
    perDeck.resize(snapshot.decks.size());
    for (int a = 0; a < snapshot.decks.size(); ++a) {
        for (int b = a + 1; b < snapshot.decks.size(); ++b) {
            mixxx::PhraseAlignment::collectCoinciding(
                    snapshot.decks.at(a).deck,
                    snapshot.decks.at(b).deck,
                    PhraseStyle::kCoincideToleranceSeconds,
                    &perDeck[a],
                    &perDeck[b]);
        }
    }
    for (const auto& phrases : std::as_const(perDeck)) {
        snapshot.coinciding.unite(phrases);
    }
    pState->snapshot = snapshot;
}

} // namespace

namespace PhraseAlignmentSnapshot {

const Snapshot& get() {
    State& s = state();
    const qint64 now = s.clock.elapsed();
    if (s.computedAtMs < 0 || now - s.computedAtMs > kMaxAgeMs) {
        compute(&s);
        s.computedAtMs = now;
    }
    return s.snapshot;
}

float pulse() {
    const double phase = static_cast<double>(state().clock.elapsed()) / kPulsePeriodMs;
    return static_cast<float>(0.5 - 0.5 * std::cos(2.0 * M_PI * phase));
}

} // namespace PhraseAlignmentSnapshot
