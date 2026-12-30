#include "engine/phraseprogram.h"

#include <algorithm>

#include "engine/controls/phrasecontrol.h"
#include "util/assert.h"

namespace {

/// Room for commands and events that pile up between two audio callbacks.
constexpr int kQueueSize = 64;

/// A target deck that stands still is started once the trigger is less than
/// this many buffers away. With two, the buffer in which the deck is started
/// and faded in has ended before the trigger is reached.
constexpr double kLeadBuffers = 2.0;

/// A target deck that is playing is told where to jump once the trigger is
/// less than this many seconds away. Early enough for a time stretcher that
/// reads far ahead; late enough for the speeds of the decks to be what they
/// will be at the end.
constexpr double kArmSeconds = 2.0;

bool isValidDeck(int deck) {
    return deck >= 0 && deck < PhraseProgram::kMaxDecks;
}

} // namespace

// static
PhraseProgram& PhraseProgram::instance() {
    static PhraseProgram s_instance;
    return s_instance;
}

PhraseProgram::PhraseProgram()
        : m_commands(kQueueSize),
          m_events(kQueueSize) {
    for (auto& pDeck : m_decks) {
        pDeck.store(nullptr);
    }
    for (auto& changed : m_trackChanged) {
        changed.store(false);
    }
}

bool PhraseProgram::addStep(const Step& step) {
    VERIFY_OR_DEBUG_ASSERT(step.id != 0 &&
            isValidDeck(step.triggerDeck) &&
            isValidDeck(step.targetDeck)) {
        return false;
    }
    Command command;
    command.type = CommandType::Add;
    command.step = step;
    return m_commands.write(&command, 1) == 1;
}

void PhraseProgram::updateStep(quint32 id, double triggerEnd, double targetStart) {
    Command command;
    command.type = CommandType::Update;
    command.step.id = id;
    command.step.triggerEnd = triggerEnd;
    command.step.targetStart = targetStart;
    m_commands.write(&command, 1);
}

void PhraseProgram::removeStep(quint32 id) {
    Command command;
    command.type = CommandType::Remove;
    command.step.id = id;
    m_commands.write(&command, 1);
}

void PhraseProgram::clear() {
    Command command;
    command.type = CommandType::Clear;
    m_commands.write(&command, 1);
}

bool PhraseProgram::takeEvent(Event* pEvent) {
    return m_events.read(pEvent, 1) == 1;
}

void PhraseProgram::registerDeck(int deck, PhraseControl* pControl) {
    if (!isValidDeck(deck)) {
        return;
    }
    m_decks[deck].store(pControl);
    // Steps left over from a deck that existed before mean nothing here.
    m_trackChanged[deck].store(true);
}

void PhraseProgram::unregisterDeck(int deck, PhraseControl* pControl) {
    if (!isValidDeck(deck)) {
        return;
    }
    PhraseControl* pExpected = pControl;
    m_decks[deck].compare_exchange_strong(pExpected, nullptr);
    m_trackChanged[deck].store(true);
}

void PhraseProgram::notifyTrackChanged(int deck) {
    if (isValidDeck(deck)) {
        m_trackChanged[deck].store(true);
    }
}

void PhraseProgram::resetForTest() {
    Command command;
    while (m_commands.read(&command, 1) == 1) {
    }
    Event event;
    while (m_events.read(&event, 1) == 1) {
    }
    for (auto& changed : m_trackChanged) {
        changed.store(false);
    }
    m_stepCount = 0;
    m_previousValid = false;
    m_armedId = 0;
    m_armedDeck = -1;
    m_targetsDirty = true;
    m_heldByLoop.store(false);
}

void PhraseProgram::removeStepAt(int index, EventType reason) {
    DEBUG_ASSERT(index >= 0 && index < m_stepCount);
    Event event;
    event.type = reason;
    event.id = m_steps[index].id;
    // If the GUI does not fetch its events the queue fills up; the GUI then
    // keeps showing steps that are gone, nothing worse.
    m_events.write(&event, 1);
    std::move(m_steps.begin() + index + 1,
            m_steps.begin() + m_stepCount,
            m_steps.begin() + index);
    --m_stepCount;
    m_targetsDirty = true;
}

void PhraseProgram::dropStepsOfChangedDecks() {
    for (int deck = 0; deck < kMaxDecks; ++deck) {
        if (!m_trackChanged[deck].exchange(false)) {
            continue;
        }
        for (int i = m_stepCount - 1; i >= 0; --i) {
            if (m_steps[i].triggerDeck == deck || m_steps[i].targetDeck == deck) {
                removeStepAt(i, EventType::Dropped);
            }
        }
    }
}

void PhraseProgram::applyCommands() {
    Command command;
    while (m_commands.read(&command, 1) == 1) {
        m_targetsDirty = true;
        switch (command.type) {
        case CommandType::Add:
            if (m_stepCount < kMaxSteps) {
                m_steps[m_stepCount++] = command.step;
            } else {
                Event event;
                event.type = EventType::Dropped;
                event.id = command.step.id;
                m_events.write(&event, 1);
            }
            break;
        case CommandType::Update:
            for (int i = 0; i < m_stepCount; ++i) {
                if (m_steps[i].id == command.step.id) {
                    m_steps[i].triggerEnd = command.step.triggerEnd;
                    m_steps[i].targetStart = command.step.targetStart;
                    break;
                }
            }
            break;
        case CommandType::Remove:
            for (int i = 0; i < m_stepCount; ++i) {
                if (m_steps[i].id == command.step.id) {
                    // The GUI removed it itself and needs no event.
                    std::move(m_steps.begin() + i + 1,
                            m_steps.begin() + m_stepCount,
                            m_steps.begin() + i);
                    --m_stepCount;
                    break;
                }
            }
            break;
        case CommandType::Clear:
            m_stepCount = 0;
            break;
        }
    }
}

void PhraseProgram::updateTargets() {
    if (!m_targetsDirty) {
        return;
    }
    m_targetsDirty = false;
    for (int deck = 0; deck < kMaxDecks; ++deck) {
        PhraseControl* pControl = m_decks[deck].load();
        if (!pControl) {
            continue;
        }
        // The next few jumps to this deck.
        std::array<double, PhraseControl::kMaxProgramTargets> targets;
        int count = 0;
        for (int i = 0; i < m_stepCount && count < PhraseControl::kMaxProgramTargets; ++i) {
            if (m_steps[i].targetDeck == deck) {
                targets[count++] = m_steps[i].targetStart;
            }
        }
        pControl->programSetTargets(targets.data(), count);
    }
}

void PhraseProgram::arm(const Step& step, int deck, double trigger, double target) {
    if (m_armedId == step.id && m_armedDeck == deck &&
            m_armedTrigger == trigger && m_armedTarget == target) {
        return;
    }
    if (m_armedId != 0 && m_armedDeck != deck) {
        disarm();
    }
    PhraseControl* pControl = m_decks[deck].load();
    if (!pControl) {
        return;
    }
    pControl->programArmJump(trigger, target);
    m_armedId = step.id;
    m_armedDeck = deck;
    m_armedTrigger = trigger;
    m_armedTarget = target;
}

void PhraseProgram::disarm() {
    if (m_armedId == 0) {
        return;
    }
    if (PhraseControl* pControl = m_decks[m_armedDeck].load()) {
        pControl->programDisarmJump();
    }
    m_armedId = 0;
    m_armedDeck = -1;
}

void PhraseProgram::finishFirstStep(double engineSampleRate) {
    const Step step = m_steps[0];
    removeStepAt(0, EventType::Fired);
    m_previousValid = false;
    if (step.triggerDeck == step.targetDeck) {
        // The deck has left the end behind by jumping.
        return;
    }
    // The end is used up. The trigger deck is still in front of it for a
    // moment - a seamless jump is decided when the audio is read, ahead of
    // when it is heard - and must not fire the next step with it.
    if (PhraseControl* pTrigger = m_decks[step.triggerDeck].load()) {
        const PhraseControl::ProgramTransport trigger =
                pTrigger->programTransport(engineSampleRate);
        if (trigger.valid) {
            pTrigger->programSetQuietZone(trigger.position);
        }
    }
}

void PhraseProgram::process(double bufferSeconds, double engineSampleRate) {
    // A jump that was armed may have been taken while the last buffer was
    // processed: that step has fired.
    if (m_armedId != 0) {
        PhraseControl* pArmed = m_decks[m_armedDeck].load();
        if (pArmed && pArmed->programTakeJumpTaken()) {
            const quint32 firedId = m_armedId;
            m_armedId = 0;
            m_armedDeck = -1;
            if (m_stepCount > 0 && m_steps[0].id == firedId) {
                finishFirstStep(engineSampleRate);
            }
        }
    }

    // Track changes first: a step that was added for the new track must not
    // be dropped for the change that preceded it.
    dropStepsOfChangedDecks();
    applyCommands();
    updateTargets();
    if (m_stepCount == 0 || bufferSeconds <= 0.0 || engineSampleRate <= 0.0) {
        disarm();
        m_previousValid = false;
        m_heldByLoop.store(false);
        return;
    }

    // Only the first step is armed.
    const Step step = m_steps[0];
    if (m_armedId != 0 && m_armedId != step.id) {
        disarm();
    }
    PhraseControl* pTrigger = m_decks[step.triggerDeck].load();
    PhraseControl* pTarget = m_decks[step.targetDeck].load();
    if (!pTrigger || !pTarget) {
        disarm();
        removeStepAt(0, EventType::Dropped);
        m_previousValid = false;
        return;
    }

    const PhraseControl::ProgramTransport transport =
            pTrigger->programTransport(engineSampleRate);
    const bool previousValid = m_previousValid &&
            m_previousStepId == step.id &&
            m_previousSeekSerial == transport.seekSerial;
    const double previousPosition = m_previousPosition;
    m_previousStepId = step.id;
    m_previousPosition = transport.position;
    m_previousSeekSerial = transport.seekSerial;
    m_previousValid = transport.valid;

    // If the deck has got into the loop during the last buffer it may have
    // played over an end in front of the loop just before.
    const bool heldByLoop = transport.valid &&
            transport.isHeldByLoop(previousValid
                            ? std::min(previousPosition, transport.position)
                            : transport.position,
                    step.triggerEnd);
    m_heldByLoop.store(heldByLoop);

    // Playing forward, nothing else: no scratching, not in a loop. And not put
    // in front of the end by a jump, nor with an end the step before has used.
    if (!transport.valid || !transport.playing || transport.scratching ||
            transport.reverse || heldByLoop ||
            transport.isInQuietZone(step.triggerEnd)) {
        disarm();
        return;
    }

    if (step.triggerDeck == step.targetDeck) {
        // The deck itself jumps when it reaches the end.
        arm(step, step.triggerDeck, step.triggerEnd, step.targetStart);
        return;
    }

    // Another deck. How long until the end is reached: at the speed of the
    // last buffer, or the speed the deck is about to play at if it has just
    // been started.
    const double triggerFramesPerSecond = transport.framesPerSecond > 0.0
            ? transport.framesPerSecond
            : transport.idleFramesPerSecond;
    if (triggerFramesPerSecond <= 0.0) {
        disarm();
        return;
    }
    const double secondsUntilEnd =
            (step.triggerEnd - transport.position) / triggerFramesPerSecond;
    const PhraseControl::ProgramTransport target =
            pTarget->programTransport(engineSampleRate);
    if (!target.valid) {
        disarm();
        return;
    }
    const bool targetMoving = target.playing && !target.scratching &&
            !target.reverse && target.framesPerSecond > 0.0;

    if (secondsUntilEnd <= 0.0) {
        // The trigger deck is behind the end. That only counts if it got
        // there by playing during the last buffer without the end having
        // been seen coming, e.g. it was started right in front of it. The
        // target deck is put as far behind its start.
        disarm();
        if (!previousValid || previousPosition >= step.triggerEnd) {
            return;
        }
        const double framesPerSecond = targetMoving
                ? target.framesPerSecond
                : target.idleFramesPerSecond;
        if (framesPerSecond <= 0.0) {
            return;
        }
        pTarget->programJump(step.targetStart - secondsUntilEnd * framesPerSecond,
                step.targetStart);
        finishFirstStep(engineSampleRate);
        return;
    }

    if (targetMoving && !target.loopEnabled) {
        // The target deck plays: it jumps when it reaches the place it will
        // have got to by the time the trigger deck reaches the end. Worked
        // out anew with every buffer until the jump has been taken, so a
        // change of speed on the way is followed.
        if (secondsUntilEnd < kArmSeconds) {
            arm(step,
                    step.targetDeck,
                    target.position + secondsUntilEnd * target.framesPerSecond,
                    step.targetStart);
        } else {
            disarm();
        }
        return;
    }
    disarm();

    if (targetMoving) {
        // Playing in a loop, which keeps the seamless jump from being taken:
        // an ordinary seek within the last buffer, so that the fade it comes
        // with leads into the target.
        if (secondsUntilEnd < bufferSeconds) {
            pTarget->programJump(
                    step.targetStart - secondsUntilEnd * target.framesPerSecond,
                    step.targetStart);
            finishFirstStep(engineSampleRate);
        }
        return;
    }

    // The target deck stands still: started early and silent up to the
    // target.
    if (secondsUntilEnd < kLeadBuffers * bufferSeconds &&
            target.idleFramesPerSecond > 0.0) {
        pTarget->programStartMuted(
                step.targetStart - secondsUntilEnd * target.idleFramesPerSecond,
                step.targetStart);
        finishFirstStep(engineSampleRate);
    }
}
