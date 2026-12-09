#include "engine/controls/phrasecontrol.h"

#include <QRegularExpression>
#include <cmath>

#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "engine/channels/enginechannel.h"
#include "engine/enginebuffer.h"
#include "engine/enginemixer.h"
#include "moc_phrasecontrol.cpp"
#include "track/phrase.h"
#include "track/track.h"
#include "util/logger.h"
#include "waveform/phrasesettings.h"

namespace {
const mixxx::Logger kLogger("PhraseControl");

const QString kSkinGroup = QStringLiteral("[Skin]");
const QString kSnapControl = QStringLiteral("snap_phrases");
/// How often the snap looks at the decks while the mode is on.
constexpr int kSnapIntervalMs = 20;
/// How often it looks for the mode control while that does not exist yet:
/// the decks are created before the skin controls.
constexpr int kSnapModeLookupIntervalMs = 500;

/// A deck counts as being moved by hand while its speed differs from the
/// speed its tempo setting asks for by more than this (as a ratio).
constexpr double kMovedSpeedTolerance = 0.001;
/// The movement counts as over once the speed has been normal for this long.
constexpr qint64 kSettleDelayMs = 80;

/// Only the decks take part, not samplers or the preview deck.
bool isPrimaryDeckGroup(const QString& group) {
    static const QRegularExpression re(QStringLiteral("^\\[Channel\\d+\\]$"));
    return re.match(group).hasMatch();
}
} // namespace

PhraseControl::PhraseControl(const QString& group, UserSettingsPointer pConfig)
        : EngineControl(group, pConfig) {
    // bIgnoreNops = false: pre-aligning the same phrase twice in a row has to
    // work, the other deck has moved on in the meantime.
    m_pCOPreAlign = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_prealign"), false, false, false, -1.0);
    connect(m_pCOPreAlign.get(),
            &ControlObject::valueChanged,
            this,
            &PhraseControl::slotPreAlign);
    m_pCOGoto = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_goto"), false, false, false, -1.0);
    connect(m_pCOGoto.get(),
            &ControlObject::valueChanged,
            this,
            &PhraseControl::slotGoto);
    m_pPlay = std::make_unique<ControlProxy>(group, "play", this);

    m_snapWindowSeconds = PhraseSettings::snapWindowMs(pConfig) / 1000.0;
    m_snapClock.start();
    if (isPrimaryDeckGroup(group)) {
        connect(&m_snapTimer, &QTimer::timeout, this, &PhraseControl::slotSnapTimer);
        m_snapTimer.start(kSnapModeLookupIntervalMs);
    }
}

PhraseControl::~PhraseControl() = default;

PhrasePointer PhraseControl::phraseAtEnginePosition(double enginePosition) {
    // Any finite value is a position: a phrase may start in front of the
    // track, so negative positions are valid here.
    if (!std::isfinite(enginePosition)) {
        return {};
    }
    EngineBuffer* pOwnBuffer = getEngineBuffer();
    if (!pOwnBuffer) {
        return {};
    }
    const TrackPointer pOwnTrack = pOwnBuffer->getLoadedTrack();
    if (!pOwnTrack) {
        return {};
    }
    return mixxx::PhraseLayout::phraseAt(pOwnTrack->getPhrases(),
            mixxx::audio::FramePos::fromEngineSamplePos(enginePosition));
}

void PhraseControl::slotGoto(double enginePosition) {
    const PhrasePointer pPhrase = phraseAtEnginePosition(enginePosition);
    if (!pPhrase) {
        return;
    }
    // The same seek CueControl::hotcueGoto() does.
    seekAbs(pPhrase->getStartPosition());
}

void PhraseControl::slotPreAlign(double enginePosition) {
    const PhrasePointer pPhrase = phraseAtEnginePosition(enginePosition);
    if (!pPhrase) {
        return;
    }
    EngineBuffer* pOwnBuffer = getEngineBuffer();
    const TrackPointer pOwnTrack = pOwnBuffer ? pOwnBuffer->getLoadedTrack() : TrackPointer();
    if (!pOwnTrack) {
        return;
    }

    EngineBuffer* pOtherBuffer = pickSyncTarget();
    if (!pOtherBuffer) {
        kLogger.debug() << "No other deck to pre-align" << getGroup() << "to";
        return;
    }
    const TrackPointer pOtherTrack = pOtherBuffer->getLoadedTrack();
    if (!pOtherTrack) {
        return;
    }
    // The position the other deck starts its next buffer with. Our seek
    // takes effect at the start of that same buffer, so the two positions
    // refer to the same moment.
    const mixxx::audio::FramePos otherPosition = pOtherBuffer->getExactPlayPos();
    const mixxx::audio::FramePos otherBoundary =
            mixxx::PhraseLayout::nextBoundary(pOtherTrack->getPhrases(), otherPosition);
    if (!otherBoundary.isValid()) {
        kLogger.debug() << "The other deck has no phrase boundary ahead";
        return;
    }

    // The speed each deck plays at, or will play at once it is started: the
    // rate ratio covers the tempo fader and a tempo taken over by sync, but
    // not a momentary nudge on the jog wheel.
    const FrameInfo info = frameInfo();
    const double ownFramesPerSecond = info.sampleRate.isValid()
            ? info.sampleRate.value() * pOwnBuffer->getRateRatio()
            : 0.0;
    const mixxx::audio::SampleRate otherSampleRate = pOtherTrack->getSampleRate();
    const double otherFramesPerSecond = otherSampleRate.isValid()
            ? otherSampleRate.value() * pOtherBuffer->getRateRatio()
            : 0.0;

    const mixxx::audio::FramePos position = mixxx::phrasePreAlignPosition(
            pPhrase->getStartPosition(),
            ownFramesPerSecond,
            otherPosition,
            otherBoundary,
            otherFramesPerSecond);
    if (!position.isValid()) {
        return;
    }

    // An exact seek, not an ordinary one. With quantize on an ordinary seek
    // of a playing deck is shifted afterwards to put its beats in phase with
    // the other deck, by up to half a beat. At different tempos that would
    // undo the alignment; at equal tempos, with the phrases on the beats, the
    // exact position has the beats in phase anyway.
    seekExact(position);
    if (pOtherBuffer->getSpeed() != 0.0 && !m_pPlay->toBool()) {
        m_pPlay->set(1.0);
    }
}

void PhraseControl::slotSnapTimer() {
    if (!m_pSnapMode) {
        // The mode control belongs to the skin controls, which are created
        // after the decks. Look for it until it is there.
        auto pSnapMode = std::make_unique<ControlProxy>(
                kSkinGroup, kSnapControl, this, ControlFlag::NoWarnIfMissing);
        if (!pSnapMode->valid()) {
            return;
        }
        m_pSnapMode = std::move(pSnapMode);
        m_pSnapMode->connectValueChanged(this, &PhraseControl::slotSnapModeChanged);
        slotSnapModeChanged(m_pSnapMode->get());
        return;
    }
    // The window can be changed in the preferences while the mode is on.
    m_snapWindowSeconds = PhraseSettings::snapWindowMs(getConfig()) / 1000.0;
    updateSnap(m_snapClock.elapsed());
}

void PhraseControl::slotSnapModeChanged(double enabled) {
    // The timer only runs while the mode is on.
    if (enabled > 0) {
        m_bSnapArmed = true;
        m_bSnapSettlePending = false;
        m_snapTimer.start(kSnapIntervalMs);
    } else {
        m_snapTimer.stop();
    }
}

// static
mixxx::PhraseAlignment::Deck PhraseControl::alignmentDeck(EngineBuffer* pBuffer) {
    mixxx::PhraseAlignment::Deck deck;
    if (!pBuffer) {
        return deck;
    }
    const TrackPointer pTrack = pBuffer->getLoadedTrack();
    if (!pTrack) {
        return deck;
    }
    const mixxx::audio::SampleRate sampleRate = pTrack->getSampleRate();
    if (!sampleRate.isValid()) {
        return deck;
    }
    deck.phrases = pTrack->getPhrases();
    // The position the deck starts its next buffer with; a seek issued now
    // takes effect at the start of that same buffer.
    deck.position = pBuffer->getExactPlayPos();
    deck.framesPerSecond = sampleRate.value() * pBuffer->getRateRatio();
    return deck;
}

void PhraseControl::updateSnap(qint64 nowMs) {
    EngineBuffer* pOwnBuffer = getEngineBuffer();
    EngineMixer* pEngineMixer = getEngineMixer();
    const auto standDown = [this]() {
        m_bSnapArmed = true;
        m_bSnapSettlePending = false;
    };
    // Only a playing deck snaps.
    if (!pOwnBuffer || !pEngineMixer || !m_pPlay->toBool()) {
        standDown();
        return;
    }
    const mixxx::PhraseAlignment::Deck own = alignmentDeck(pOwnBuffer);
    if (!own.isValid() || own.phrases.isEmpty()) {
        standDown();
        return;
    }

    // Is the deck being moved by hand? Scratching, or playing at another
    // speed than its tempo setting asks for: that is the jog wheel nudging
    // it, or the last of a scratch running out.
    const bool scratching = pOwnBuffer->getScratching();
    const bool moved = scratching ||
            std::abs(pOwnBuffer->getSpeed() - pOwnBuffer->getRateRatio()) >
                    kMovedSpeedTolerance;
    if (moved) {
        m_lastMovedMs = nowMs;
    }

    // The closest pair of one of our phrase starts and a phrase end of any
    // other playing deck, over the whole of the tracks.
    mixxx::PhraseAlignment::Match best;
    mixxx::PhraseAlignment::Deck bestOther;
    const int numDecks = static_cast<int>(
            ControlObject::get(ConfigKey(QStringLiteral("[App]"), QStringLiteral("num_decks"))));
    for (int i = 1; i <= numDecks; ++i) {
        const QString group = QStringLiteral("[Channel%1]").arg(i);
        if (group == getGroup()) {
            continue;
        }
        EngineChannel* pChannel = pEngineMixer->getChannel(group);
        EngineBuffer* pOtherBuffer = pChannel ? pChannel->getEngineBuffer() : nullptr;
        if (!pOtherBuffer || pOtherBuffer->getSpeed() == 0.0) {
            continue; // not playing: its phrase ends never arrive
        }
        const mixxx::PhraseAlignment::Deck other = alignmentDeck(pOtherBuffer);
        const mixxx::PhraseAlignment::Match match =
                mixxx::PhraseAlignment::closestStartToEnd(own, other);
        if (match.isValid() &&
                (!best.isValid() ||
                        std::abs(match.offsetSeconds) < std::abs(best.offsetSeconds))) {
            best = match;
            bestOther = other;
        }
    }

    if (!best.isValid() || std::abs(best.offsetSeconds) > m_snapWindowSeconds) {
        standDown();
        return;
    }

    // Inside the snap window of `best`.
    if (scratching) {
        // The platter is held: wait until it is let go.
        m_bSnapSettlePending = true;
        return;
    }
    if (moved) {
        if (m_bSnapArmed) {
            // Nudged into the window: snap at once, so it is felt and seen.
            snapTo(own, bestOther, best);
            m_bSnapArmed = false;
        }
        m_bSnapSettlePending = true;
        return;
    }
    // The deck plays at its normal speed. If it was moved inside the window
    // and the movement is over, put it exactly on the spot.
    if (m_bSnapSettlePending && nowMs - m_lastMovedMs >= kSettleDelayMs) {
        snapTo(own, bestOther, best);
        m_bSnapArmed = false;
        m_bSnapSettlePending = false;
    }
}

void PhraseControl::snapTo(const mixxx::PhraseAlignment::Deck& own,
        const mixxx::PhraseAlignment::Deck& other,
        const mixxx::PhraseAlignment::Match& match) {
    const mixxx::audio::FramePos position =
            mixxx::PhraseAlignment::alignedPosition(own, other, match);
    if (!position.isValid()) {
        return;
    }
    // Exact, for the same reason as in slotPreAlign().
    seekExact(position);
}
