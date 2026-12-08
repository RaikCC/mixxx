#include "engine/controls/phrasecontrol.h"

#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "engine/enginebuffer.h"
#include "moc_phrasecontrol.cpp"
#include "track/phrase.h"
#include "track/track.h"
#include "util/logger.h"

namespace {
const mixxx::Logger kLogger("PhraseControl");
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
    m_pPlay = std::make_unique<ControlProxy>(group, "play", this);
}

PhraseControl::~PhraseControl() = default;

void PhraseControl::slotPreAlign(double enginePosition) {
    if (enginePosition < 0) {
        return;
    }
    EngineBuffer* pOwnBuffer = getEngineBuffer();
    if (!pOwnBuffer) {
        return;
    }
    const TrackPointer pOwnTrack = pOwnBuffer->getLoadedTrack();
    if (!pOwnTrack) {
        return;
    }
    const PhrasePointer pPhrase = mixxx::PhraseLayout::phraseAt(
            pOwnTrack->getPhrases(),
            mixxx::audio::FramePos::fromEngineSamplePos(enginePosition));
    if (!pPhrase) {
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

    // An ordinary seek, like a click on the overview: with quantize on and
    // this deck playing, Mixxx keeps the beats in phase with the other deck.
    seekAbs(position);
    if (pOtherBuffer->getSpeed() != 0.0 && !m_pPlay->toBool()) {
        m_pPlay->set(1.0);
    }
}
