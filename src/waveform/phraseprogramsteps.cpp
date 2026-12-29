#include "waveform/phraseprogramsteps.h"

#include <QCoreApplication>
#include <QPointer>
#include <cmath>

#include "control/controlobject.h"
#include "engine/phraseprogram.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "moc_phraseprogramsteps.cpp"
#include "track/track.h"

namespace {

/// How often the steps are brought up to date while nobody asks for them,
/// e.g. while the phrase strip is hidden. Phrases that are moved have to
/// reach the engine in any case.
constexpr int kSyncIntervalMs = 100;

/// The number of the deck from 0, or -1 if `group` is not a deck the engine
/// programme knows.
int deckIndex(const QString& group) {
    int number = 0;
    if (!PlayerManager::isDeckGroup(group, &number)) {
        return -1;
    }
    const int index = number - 1;
    if (index < 0 || index >= PhraseProgram::kMaxDecks) {
        return -1;
    }
    return index;
}

bool hasPhrase(const TrackPointer& pTrack, const PhrasePointer& pPhrase) {
    return pTrack && pPhrase && pTrack->getPhrases().contains(pPhrase);
}

} // namespace

// static
PhraseProgramSteps& PhraseProgramSteps::instance() {
    // Belongs to the application object, so it goes before the event loop
    // and the tracks do.
    static QPointer<PhraseProgramSteps> s_pInstance;
    if (!s_pInstance) {
        s_pInstance = new PhraseProgramSteps(QCoreApplication::instance());
    }
    return *s_pInstance;
}

PhraseProgramSteps::PhraseProgramSteps(QObject* pParent)
        : QObject(pParent) {
    connect(&m_syncTimer, &QTimer::timeout, this, &PhraseProgramSteps::slotSync);
}

void PhraseProgramSteps::slotSync() {
    sync();
}

void PhraseProgramSteps::removeAt(int index, bool tellEngine) {
    if (tellEngine) {
        PhraseProgram::instance().removeStep(m_steps.at(index).id);
    }
    m_steps.removeAt(index);
    if (m_steps.isEmpty()) {
        m_syncTimer.stop();
    }
}

void PhraseProgramSteps::sync() {
    // What the engine got rid of: fired, or a track was replaced.
    PhraseProgram::Event event;
    while (PhraseProgram::instance().takeEvent(&event)) {
        for (int i = 0; i < m_steps.size(); ++i) {
            if (m_steps.at(i).id == event.id) {
                removeAt(i, false);
                break;
            }
        }
    }

    PlayerInfo& playerInfo = PlayerInfo::instance();
    for (int i = m_steps.size() - 1; i >= 0; --i) {
        Step& step = m_steps[i];
        // The track left its deck, or the phrase was deleted.
        const TrackPointer pTriggerTrack = step.pTriggerTrack.lock();
        const TrackPointer pTargetTrack = step.pTargetTrack.lock();
        if (!pTriggerTrack || !pTargetTrack ||
                playerInfo.getTrackInfo(step.triggerGroup) != pTriggerTrack ||
                playerInfo.getTrackInfo(step.targetGroup) != pTargetTrack ||
                !hasPhrase(pTriggerTrack, step.pTrigger) ||
                !hasPhrase(pTargetTrack, step.pTarget)) {
            removeAt(i, true);
            continue;
        }
        // A phrase was moved or resized: the step goes with it.
        const double triggerEnd = step.pTrigger->getEndPosition().value();
        const double targetStart = step.pTarget->getStartPosition().value();
        if (triggerEnd != step.sentTriggerEnd || targetStart != step.sentTargetStart) {
            PhraseProgram::instance().updateStep(step.id, triggerEnd, targetStart);
            step.sentTriggerEnd = triggerEnd;
            step.sentTargetStart = targetStart;
        }
    }
}

const QList<PhraseProgramSteps::Step>& PhraseProgramSteps::steps() {
    sync();
    return m_steps;
}

bool PhraseProgramSteps::add(const QString& triggerGroup,
        const TrackPointer& pTriggerTrack,
        const PhrasePointer& pTrigger,
        const QString& targetGroup,
        const TrackPointer& pTargetTrack,
        const PhrasePointer& pTarget) {
    sync();
    const int triggerDeck = deckIndex(triggerGroup);
    const int targetDeck = deckIndex(targetGroup);
    if (triggerDeck < 0 || targetDeck < 0 ||
            !hasPhrase(pTriggerTrack, pTrigger) ||
            !hasPhrase(pTargetTrack, pTarget) ||
            m_steps.size() >= PhraseProgram::kMaxSteps) {
        return false;
    }
    Step step;
    step.id = ++m_lastId;
    step.triggerGroup = triggerGroup;
    step.pTriggerTrack = pTriggerTrack;
    step.pTrigger = pTrigger;
    step.targetGroup = targetGroup;
    step.pTargetTrack = pTargetTrack;
    step.pTarget = pTarget;
    step.sentTriggerEnd = pTrigger->getEndPosition().value();
    step.sentTargetStart = pTarget->getStartPosition().value();

    PhraseProgram::Step engineStep;
    engineStep.id = step.id;
    engineStep.triggerDeck = triggerDeck;
    engineStep.triggerEnd = step.sentTriggerEnd;
    engineStep.targetDeck = targetDeck;
    engineStep.targetStart = step.sentTargetStart;
    if (!PhraseProgram::instance().addStep(engineStep)) {
        return false;
    }
    m_steps.append(step);
    m_syncTimer.start(kSyncIntervalMs);
    return true;
}

bool PhraseProgramSteps::removeOneAt(const Phrase* pPhrase) {
    sync();
    if (!pPhrase) {
        return false;
    }
    // First what the end of the phrase would trigger, whole: the jump at its
    // partner goes with it. Only then what jumps to the phrase.
    for (int i = 0; i < m_steps.size(); ++i) {
        if (m_steps.at(i).pTrigger.get() == pPhrase) {
            removeAt(i, true);
            return true;
        }
    }
    for (int i = 0; i < m_steps.size(); ++i) {
        if (m_steps.at(i).pTarget.get() == pPhrase) {
            removeAt(i, true);
            return true;
        }
    }
    return false;
}

int PhraseProgramSteps::removeForAlign(const QString& endGroup,
        const Phrase* pEndPhrase,
        double endDeckPosition,
        const QString& startGroup,
        const Phrase* pStartPhrase,
        double startDeckPosition) {
    if (!pEndPhrase || !pStartPhrase) {
        return 0;
    }
    return removeForAlign(endGroup,
            pEndPhrase->getEndPosition().value(),
            endDeckPosition,
            startGroup,
            pStartPhrase->getStartPosition().value(),
            startDeckPosition);
}

int PhraseProgramSteps::removeForAlign(const QString& endGroup,
        double endPoint,
        double endDeckPosition,
        const QString& startGroup,
        double startPoint,
        double startDeckPosition) {
    sync();
    int removed = 0;
    for (int i = m_steps.size() - 1; i >= 0; --i) {
        const Step& step = m_steps.at(i);
        const double trigger = step.pTrigger->getEndPosition().value();
        double from = 0.0;
        double point = 0.0;
        if (step.triggerGroup == endGroup) {
            from = endDeckPosition;
            point = endPoint;
        } else if (step.triggerGroup == startGroup) {
            from = startDeckPosition;
            point = startPoint;
        } else {
            continue;
        }
        // A hotcue that sits on the edge of a phrase may be a fraction of a
        // frame off.
        const bool isSamePoint = std::abs(trigger - point) < 1.0;
        const bool onTheWay = trigger > from && trigger < point && !isSamePoint;
        const bool atThePoint =
                isSamePoint && point > from && step.targetGroup == startGroup;
        if (onTheWay || atThePoint) {
            removeAt(i, true);
            ++removed;
        }
    }
    return removed;
}

void PhraseProgramSteps::clear() {
    // Also what the engine may still have that this side no longer knows.
    PhraseProgram::instance().clear();
    m_steps.clear();
    m_syncTimer.stop();
}

QList<int> PhraseProgramSteps::triggerNumbers(const Phrase* pPhrase) {
    QList<int> numbers;
    for (int i = 0; i < m_steps.size(); ++i) {
        if (m_steps.at(i).pTrigger.get() == pPhrase) {
            numbers.append(i + 1);
        }
    }
    return numbers;
}

QList<int> PhraseProgramSteps::targetNumbers(const Phrase* pPhrase) {
    QList<int> numbers;
    for (int i = 0; i < m_steps.size(); ++i) {
        if (m_steps.at(i).pTarget.get() == pPhrase) {
            numbers.append(i + 1);
        }
    }
    return numbers;
}

bool PhraseProgramSteps::isFirstArmed() {
    if (m_steps.isEmpty()) {
        return false;
    }
    return ControlObject::get(ConfigKey(m_steps.first().triggerGroup,
                   QStringLiteral("loop_enabled"))) <= 0.0;
}
