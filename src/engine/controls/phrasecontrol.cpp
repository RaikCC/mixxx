#include "engine/controls/phrasecontrol.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>

#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "engine/cachingreader/cachingreader.h"
#include "engine/channels/enginechannel.h"
#include "engine/enginebuffer.h"
#include "engine/enginemixer.h"
#include "engine/phraseprogram.h"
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

/// After a jump the deck counts as "put there" rather than "played up to
/// there" for points this close behind the place it landed, in seconds of
/// the track. Covers the run-up a programmed jump lands with and the shift a
/// quantized jump may get, half a beat at most.
constexpr double kQuietZoneSeconds = 0.5;

/// A seek that moves the deck less than this, in seconds of the track, is
/// not a jump but a correction: lining up the beats when sync is switched on
/// or a deck is started with quantize. The deck goes on playing what it was
/// playing.
constexpr double kNudgeSeconds = 0.3;

/// Steps of phrase_next/phrase_previous that follow each other within this
/// time count from the phrase the last one went to.
constexpr qint64 kStepChainMs = 1500;

/// How much around the target of a programmed jump is kept in the read cache:
/// 0.19 s in front of it and 0.37 s behind at 44.1 kHz. After the jump the
/// position the deck plays at is kept in the cache anyway.
constexpr SINT kProgramHintFramesBefore = 8192;
constexpr SINT kProgramHintFramesAfter = 16384;

/// The number of the deck from 0, or -1: only the decks take part, not
/// samplers or the preview deck.
int primaryDeckIndex(const QString& group) {
    static const QRegularExpression re(QStringLiteral("^\\[Channel(\\d+)\\]$"));
    const QRegularExpressionMatch match = re.match(group);
    if (!match.hasMatch()) {
        return -1;
    }
    return match.captured(1).toInt() - 1;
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
    m_pCOAlignDeck = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_align_deck"));
    m_pCOAlignEnd = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_align_end"));
    m_pCOAlign = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_align"), false, false, false, -1.0);
    connect(m_pCOAlign.get(),
            &ControlObject::valueChanged,
            this,
            &PhraseControl::slotAlign);
    m_pCOHotcueAlign = std::make_unique<ControlObject>(
            ConfigKey(group, "hotcue_align"), false, false, false, -1.0);
    connect(m_pCOHotcueAlign.get(),
            &ControlObject::valueChanged,
            this,
            &PhraseControl::slotHotcueAlign);
    // bIgnoreNops = false: a controller sets these to 1 with every step.
    m_pCONext = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_next"), false);
    connect(m_pCONext.get(),
            &ControlObject::valueChanged,
            this,
            &PhraseControl::slotNext);
    m_pCOPrevious = std::make_unique<ControlObject>(
            ConfigKey(group, "phrase_previous"), false);
    connect(m_pCOPrevious.get(),
            &ControlObject::valueChanged,
            this,
            &PhraseControl::slotPrevious);
    m_pPlay = std::make_unique<ControlProxy>(group, "play", this);
    m_pSlipEnabled = std::make_unique<ControlProxy>(
            group, "slip_enabled", this, ControlFlag::NoAssertIfMissing);
    m_pScratch2Enable = std::make_unique<ControlProxy>(
            group, "scratch2_enable", this, ControlFlag::NoAssertIfMissing);
    m_pScratchPositionEnable = std::make_unique<ControlProxy>(
            group, "scratch_position_enable", this, ControlFlag::NoAssertIfMissing);
    m_pReverse = std::make_unique<ControlProxy>(
            group, "reverse", this, ControlFlag::NoAssertIfMissing);
    m_quietFrom = std::numeric_limits<double>::quiet_NaN();

    m_snapWindowSeconds = PhraseSettings::snapWindowMs(pConfig) / 1000.0;
    m_snapClock.start();
    const int deck = primaryDeckIndex(group);
    if (deck >= 0) {
        connect(&m_snapTimer, &QTimer::timeout, this, &PhraseControl::slotSnapTimer);
        m_snapTimer.start(kSnapModeLookupIntervalMs);
        if (deck < PhraseProgram::kMaxDecks) {
            m_programDeck = deck;
            PhraseProgram::instance().registerDeck(deck, this);
        }
    }
}

PhraseControl::~PhraseControl() {
    if (m_programDeck >= 0) {
        PhraseProgram::instance().unregisterDeck(m_programDeck, this);
    }
}

void PhraseControl::process(const double rate,
        mixxx::audio::FramePos currentPosition,
        const std::size_t bufferSize) {
    Q_UNUSED(currentPosition);
    Q_UNUSED(bufferSize);
    m_lastRate = rate;
    m_bSlipWasEnabled = m_pSlipEnabled->valid() && m_pSlipEnabled->toBool();
}

void PhraseControl::notifySeek(mixxx::audio::FramePos position) {
    // Called while the buffer is being processed; frameInfo() still tells
    // where the deck was at the end of the buffer before.
    const FrameInfo info = frameInfo();
    const bool slipEnabled = m_pSlipEnabled->valid() && m_pSlipEnabled->toBool();
    if (m_bSlipWasEnabled && !slipEnabled) {
        // Slip mode was switched off: the deck returns to where it would be
        // had it kept playing, e.g. after a loop roll. For what follows it
        // has played up to there.
        return;
    }
    if (position.isValid() && info.currentPosition.isValid() && info.sampleRate.isValid() &&
            std::abs(position - info.currentPosition) <
                    kNudgeSeconds * info.sampleRate.value()) {
        return;
    }
    ++m_seekSerial;
    m_quietFrom = position.isValid()
            ? position.value()
            : std::numeric_limits<double>::quiet_NaN();
}

void PhraseControl::trackLoaded(TrackPointer pNewTrack) {
    Q_UNUSED(pNewTrack);
    m_lastStepTarget = mixxx::audio::kInvalidFramePos;
    m_bAlignRequested.store(false);
    if (m_programDeck >= 0) {
        PhraseProgram::instance().notifyTrackChanged(m_programDeck);
    }
}

PhraseControl::ProgramTransport PhraseControl::programTransport(double engineSampleRate) {
    ProgramTransport transport;
    EngineBuffer* pBuffer = getEngineBuffer();
    const FrameInfo info = frameInfo();
    if (!pBuffer || !pBuffer->isTrackLoaded() || !info.currentPosition.isValid() ||
            !info.sampleRate.isValid() || engineSampleRate <= 0.0) {
        return transport;
    }
    transport.valid = true;
    transport.position = info.currentPosition.value();
    transport.framesPerSecond = m_lastRate * engineSampleRate;
    transport.idleFramesPerSecond = info.sampleRate.value() * pBuffer->getRateRatio();
    transport.playing = m_pPlay->toBool();
    const auto isOn = [](const std::unique_ptr<ControlProxy>& pControl) {
        return pControl->valid() && pControl->toBool();
    };
    transport.scratching = pBuffer->getScratching() ||
            isOn(m_pScratch2Enable) || isOn(m_pScratchPositionEnable);
    transport.reverse = m_lastRate < 0.0 || isOn(m_pReverse);
    mixxx::audio::FramePos loopStart;
    mixxx::audio::FramePos loopEnd;
    if (pBuffer->getActiveLoop(&loopStart, &loopEnd)) {
        transport.loopEnabled = true;
        transport.loopStart = loopStart.value();
        transport.loopEnd = loopEnd.value();
    }
    transport.seekSerial = m_seekSerial;
    transport.quietLength = kQuietZoneSeconds * info.sampleRate.value();
    // The place of the last jump only matters while the deck is near it.
    if (!(m_quietFrom <= transport.position &&
                transport.position < m_quietFrom + transport.quietLength)) {
        m_quietFrom = std::numeric_limits<double>::quiet_NaN();
    }
    transport.quietFrom = m_quietFrom;
    return transport;
}

void PhraseControl::programJump(double position, double target) {
    EngineBuffer* pBuffer = getEngineBuffer();
    if (!pBuffer || !std::isfinite(position) || !std::isfinite(target)) {
        return;
    }
    pBuffer->setProgramSeek(mixxx::audio::FramePos(position),
            mixxx::audio::FramePos(target));
    pBuffer->seekExactAndPlay(mixxx::audio::FramePos(position));
}

void PhraseControl::programStartMuted(double position, double audibleFrom) {
    EngineBuffer* pBuffer = getEngineBuffer();
    if (!pBuffer || !std::isfinite(position) || !std::isfinite(audibleFrom)) {
        return;
    }
    pBuffer->setProgramSeek(mixxx::audio::FramePos(position),
            mixxx::audio::FramePos(audibleFrom));
    pBuffer->seekExactAndPlayMutedUntil(mixxx::audio::FramePos(position),
            mixxx::audio::FramePos(audibleFrom));
}

void PhraseControl::programArmJump(double trigger, double target) {
    EngineBuffer* pBuffer = getEngineBuffer();
    if (!pBuffer || !std::isfinite(trigger) || !std::isfinite(target)) {
        return;
    }
    pBuffer->setProgramJump(mixxx::audio::FramePos(trigger),
            mixxx::audio::FramePos(target));
}

void PhraseControl::programDisarmJump() {
    if (EngineBuffer* pBuffer = getEngineBuffer()) {
        pBuffer->clearProgramJump();
    }
}

bool PhraseControl::programTakeJumpTaken() {
    EngineBuffer* pBuffer = getEngineBuffer();
    return pBuffer && pBuffer->takeProgramJumpTaken();
}

void PhraseControl::programSetQuietZone(double position) {
    m_quietFrom = position;
}

void PhraseControl::programSetTargets(const double* pPositions, int count) {
    m_programTargetCount = std::clamp(count, 0, kMaxProgramTargets);
    for (int i = 0; i < m_programTargetCount; ++i) {
        m_programTargets[i] = pPositions[i];
    }
}

void PhraseControl::hintReader(gsl::not_null<HintVector*> pHintList) {
    for (int i = 0; i < m_programTargetCount; ++i) {
        const double target = m_programTargets[i];
        if (!std::isfinite(target)) {
            continue;
        }
        // From a little in front of the target - a jump fades in what lies
        // there, and a deck that is started is put there - to well behind it.
        Hint hint;
        hint.type = Hint::Type::HotCue;
        hint.frame = static_cast<SINT>(std::floor(target)) - kProgramHintFramesBefore;
        hint.frameCount = kProgramHintFramesBefore + kProgramHintFramesAfter;
        if (hint.frame < 0) {
            hint.frameCount += hint.frame;
            hint.frame = 0;
        }
        if (hint.frameCount > 0) {
            pHintList->append(hint);
        }
    }
}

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
    const mixxx::audio::FramePos otherBoundary = mixxx::PhraseLayout::nextBoundary(
            pOtherTrack->getPhrases(), pOtherBuffer->getExactPlayPos());
    if (!otherBoundary.isValid()) {
        kLogger.debug() << "The other deck has no phrase boundary ahead";
        return;
    }
    alignTo(pOtherBuffer, otherBoundary, pPhrase->getStartPosition());
}

void PhraseControl::slotAlign(double enginePosition) {
    alignToPicked(enginePosition, PassedPoint::Ignore);
}

void PhraseControl::slotHotcueAlign(double enginePosition) {
    alignToPicked(enginePosition, PassedPoint::Allow);
}

void PhraseControl::alignToPicked(double enginePosition, PassedPoint passedPoint) {
    if (!std::isfinite(enginePosition)) {
        return;
    }
    const double otherEnd = m_pCOAlignEnd->get();
    const int otherDeck = static_cast<int>(m_pCOAlignDeck->get());
    EngineMixer* pEngineMixer = getEngineMixer();
    if (!pEngineMixer || !std::isfinite(otherEnd) || otherDeck < 1) {
        return;
    }
    const QString otherGroup = QStringLiteral("[Channel%1]").arg(otherDeck);
    if (otherGroup == getGroup()) {
        // A deck cannot be lined up against itself.
        return;
    }
    EngineChannel* pChannel = pEngineMixer->getChannel(otherGroup);
    EngineBuffer* pOtherBuffer = pChannel ? pChannel->getEngineBuffer() : nullptr;
    if (!pOtherBuffer) {
        return;
    }
    alignTo(pOtherBuffer,
            mixxx::audio::FramePos::fromEngineSamplePos(otherEnd),
            mixxx::audio::FramePos::fromEngineSamplePos(enginePosition),
            passedPoint);
}

void PhraseControl::alignTo(EngineBuffer* pOtherBuffer,
        mixxx::audio::FramePos otherBoundary,
        mixxx::audio::FramePos ownTarget,
        PassedPoint passedPoint,
        AfterNudge afterNudge) {
    const TrackPointer pOtherTrack = pOtherBuffer ? pOtherBuffer->getLoadedTrack() : TrackPointer();
    if (!pOtherTrack || !pOtherTrack->getSampleRate().isValid()) {
        return;
    }
    AlignRequest request;
    request.pOtherBuffer = pOtherBuffer;
    request.otherBoundary = otherBoundary;
    request.ownTarget = ownTarget;
    request.otherSampleRate = pOtherTrack->getSampleRate().value();
    request.passedPoint = passedPoint;
    request.afterNudge = afterNudge;
    m_alignRequest.setValue(request);
    m_bAlignRequested.store(true);
}

void PhraseControl::processAlignRequest() {
    if (!m_bAlignRequested.exchange(false)) {
        return;
    }
    const AlignRequest request = m_alignRequest.getValue();
    EngineBuffer* pOwnBuffer = getEngineBuffer();
    EngineBuffer* pOtherBuffer = request.pOtherBuffer;
    if (!pOwnBuffer || !pOwnBuffer->isTrackLoaded() ||
            !pOtherBuffer || !pOtherBuffer->isTrackLoaded()) {
        return;
    }
    // The position the other deck starts this buffer with. Our seek takes
    // effect at the start of the same buffer, so the two positions refer to
    // the same moment.
    const mixxx::audio::FramePos otherPosition = pOtherBuffer->getExactPlayPos();

    // The speed each deck plays at, or will play at once it is started: the
    // rate ratio covers the tempo fader and a tempo taken over by sync, but
    // not a momentary nudge on the jog wheel.
    const FrameInfo info = frameInfo();
    const double ownFramesPerSecond = info.sampleRate.isValid()
            ? info.sampleRate.value() * pOwnBuffer->getRateRatio()
            : 0.0;
    const double otherFramesPerSecond =
            request.otherSampleRate * pOtherBuffer->getRateRatio();

    const auto calculate = request.passedPoint == PassedPoint::Allow
            ? &mixxx::alignedPosition
            : &mixxx::phrasePreAlignPosition;
    const mixxx::audio::FramePos position = calculate(request.ownTarget,
            ownFramesPerSecond,
            otherPosition,
            request.otherBoundary,
            otherFramesPerSecond);
    if (!position.isValid() ||
            (info.trackEndPosition.isValid() && position >= info.trackEndPosition)) {
        return;
    }

    // Sync would undo the alignment if one of the decks has been nudged since
    // it is on: it brings them back to the distance they had after that.
    pOwnBuffer->keepAlignment();
    pOtherBuffer->keepAlignment();
    if (request.afterNudge == AfterNudge::End) {
        pOwnBuffer->endNudge();
        pOtherBuffer->endNudge();
    }

    // An exact seek, not an ordinary one. With quantize on an ordinary seek
    // of a playing deck is shifted afterwards to put its beats in phase with
    // the other deck, by up to half a beat. At different tempos that would
    // undo the alignment; at equal tempos, with the phrases on the beats, the
    // exact position has the beats in phase anyway. The same goes for
    // starting the deck: pressing play with quantize on shifts it likewise.
    if (pOtherBuffer->getSpeed() != 0.0 && !m_pPlay->toBool()) {
        pOwnBuffer->seekExactAndPlay(position);
    } else {
        seekExact(position);
    }
}

void PhraseControl::slotNext(double pressed) {
    if (pressed > 0.0) {
        stepPhrase(1);
    }
}

void PhraseControl::slotPrevious(double pressed) {
    if (pressed > 0.0) {
        stepPhrase(-1);
    }
}

void PhraseControl::stepPhrase(int direction) {
    EngineBuffer* pBuffer = getEngineBuffer();
    const TrackPointer pTrack = pBuffer ? pBuffer->getLoadedTrack() : TrackPointer();
    const FrameInfo info = frameInfo();
    if (!pTrack || !info.currentPosition.isValid()) {
        return;
    }
    // From the phrase the step before went to, if that was a moment ago: the
    // deck may not even have jumped there yet, and a playing deck is past it.
    const bool chained = m_lastStepTarget.isValid() && m_lastStepTimer.isValid() &&
            m_lastStepTimer.elapsed() < kStepChainMs;
    const mixxx::audio::FramePos from = chained ? m_lastStepTarget : info.currentPosition;

    mixxx::audio::FramePos target;
    for (const auto& pPhrase : pTrack->getPhrases()) {
        const mixxx::audio::FramePos start = pPhrase->getStartPosition();
        if (direction > 0) {
            // The closest start behind.
            if (start > from && (!target.isValid() || start < target)) {
                target = start;
            }
        } else {
            // The closest start in front; on the first step that is the
            // start of the phrase the deck is in, unless it stands exactly
            // on it.
            if (start < from && (!target.isValid() || start > target)) {
                target = start;
            }
        }
    }
    if (!target.isValid()) {
        return; // no phrase that way
    }
    m_lastStepTarget = target;
    m_lastStepTimer.start();
    // The same seek CueControl::hotcueGoto() does, as in slotGoto().
    seekAbs(target);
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
    EngineBuffer* pBestOther = nullptr;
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
            pBestOther = pOtherBuffer;
        }
    }

    if (!best.isValid() || std::abs(best.offsetSeconds) > m_snapWindowSeconds) {
        standDown();
        return;
    }

    const auto snap = [this, &best, pBestOther]() {
        alignTo(pBestOther,
                best.pEndPhrase->getEndPosition(),
                best.pStartPhrase->getStartPosition(),
                PassedPoint::Ignore,
                AfterNudge::FadeOut);
    };

    // Inside the snap window of `best`.
    if (scratching) {
        // The platter is held: wait until it is let go.
        m_bSnapSettlePending = true;
        return;
    }
    if (moved) {
        if (m_bSnapArmed) {
            // Nudged into the window: snap at once, so it is felt and seen.
            snap();
            m_bSnapArmed = false;
        }
        m_bSnapSettlePending = true;
        return;
    }
    // The deck plays at its normal speed. If it was moved inside the window
    // and the movement is over, put it exactly on the spot.
    if (m_bSnapSettlePending && nowMs - m_lastMovedMs >= kSettleDelayMs) {
        snap();
        m_bSnapArmed = false;
        m_bSnapSettlePending = false;
    }
}
