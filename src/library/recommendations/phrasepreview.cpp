#include "library/recommendations/phrasepreview.h"

#include "control/controlobject.h"
#include "library/library.h"
#include "library/trackcollectionmanager.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "mixer/previewdeck.h"
#include "moc_phrasepreview.cpp"
#include "track/track.h"
#include "util/logger.h"

namespace mixxx {
namespace recommendations {

namespace {

const Logger kLogger("PhrasePreview");

constexpr int kTickMs = 30;
/// Give up if the track is not there or not at its place after that long.
constexpr int kLoadTimeoutTicks = 10000 / kTickMs;
constexpr int kArriveTimeoutTicks = 2000 / kTickMs;

const ConfigKey kSoloKey(
        QStringLiteral("[Master]"), QStringLiteral("headphone_preview_solo"));

} // anonymous namespace

PhrasePreview::PhrasePreview(
        Library* pLibrary, PlayerManager* pPlayerManager, QObject* pParent)
        : QObject(pParent),
          m_pLibrary(pLibrary),
          m_pPlayerManager(pPlayerManager),
          m_group(PlayerManager::groupForPreviewDeck(0)) {
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &PhrasePreview::slotTick);
    // Something else goes to the preview deck, e.g. from the library.
    connect(m_pLibrary,
            &Library::loadTrackToPlayer,
            this,
            [this](TrackPointer pTrack, const QString& group) {
                onLoadRequested(pTrack, group);
            });
}

void PhrasePreview::start(TrackId trackId, double startFrame, double endFrame) {
    BaseTrackPlayer* pPlayer = m_pPlayerManager->getPlayer(m_group);
    if (!pPlayer) {
        kLogger.warning() << "There is no preview deck";
        return;
    }
    if (!m_isConnected) {
        m_isConnected = true;
        connect(pPlayer,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                [this](TrackPointer pTrack) { onTrackLoaded(pTrack); });
    }
    const TrackPointer pTrack =
            m_pLibrary->trackCollectionManager()->getTrackById(trackId);
    if (!pTrack) {
        kLogger.warning() << "Cannot load track" << trackId;
        stop();
        return;
    }

    ControlObject::set(ConfigKey(m_group, QStringLiteral("play")), 0.0);
    m_trackId = trackId;
    m_startFrame = startFrame;
    m_endFrame = endFrame;
    m_ticks = 0;
    m_timer.start();
    if (pPlayer->getLoadedTrack() == pTrack) {
        begin();
    } else {
        // The headphones stay as they are until there is something to hear.
        m_state = State::Loading;
        ControlObject::set(kSoloKey, 0.0);
        m_isLoading = true;
#ifdef __STEM__
        m_pLibrary->slotLoadTrackToPlayer(
                pTrack, m_group, mixxx::StemChannelSelection(), false);
#else
        m_pLibrary->slotLoadTrackToPlayer(pTrack, m_group, false);
#endif
        m_isLoading = false;
    }
    emit changed();
}

void PhrasePreview::stop() {
    if (m_state == State::Idle) {
        return;
    }
    ControlObject::set(ConfigKey(m_group, QStringLiteral("play")), 0.0);
    finish();
}

void PhrasePreview::finish() {
    m_timer.stop();
    m_state = State::Idle;
    ControlObject::set(kSoloKey, 0.0);
    emit changed();
}

void PhrasePreview::onLoadRequested(const TrackPointer& pTrack, const QString& group) {
    Q_UNUSED(pTrack);
    if (group == m_group && !m_isLoading && m_state != State::Idle) {
        // Whoever loads the track also decides whether it plays.
        finish();
    }
}

void PhrasePreview::onTrackLoaded(const TrackPointer& pTrack) {
    if (m_state == State::Loading && pTrack && pTrack->getId() == m_trackId) {
        begin();
    }
}

void PhrasePreview::begin() {
    m_state = State::Playing;
    m_hasArrived = false;
    m_ticks = 0;
    ControlObject::set(kSoloKey, 1.0);
    // The start of the phrase at this position, in engine samples, two per
    // frame. One frame inside, clear of the border.
    ControlObject::set(ConfigKey(m_group, QStringLiteral("phrase_goto")),
            (m_startFrame + 1.0) * 2.0);
    ControlObject::set(ConfigKey(m_group, QStringLiteral("play")), 1.0);
}

void PhrasePreview::slotTick() {
    ++m_ticks;
    if (m_state == State::Loading) {
        if (m_ticks > kLoadTimeoutTicks) {
            stop();
        }
        return;
    }
    if (ControlObject::get(ConfigKey(m_group, QStringLiteral("play"))) <= 0.0) {
        // Stopped by someone else, ejected, or at the end of the track.
        finish();
        return;
    }
    const double frame =
            ControlObject::get(ConfigKey(m_group, QStringLiteral("playposition"))) *
            ControlObject::get(ConfigKey(m_group, QStringLiteral("track_samples"))) / 2.0;
    if (!m_hasArrived) {
        // The seek takes effect with the next audio buffer. Until then the
        // position is that of the block before.
        m_hasArrived = frame >= m_startFrame && frame < m_endFrame;
        if (!m_hasArrived && m_ticks > kArriveTimeoutTicks) {
            stop();
        }
        return;
    }
    if (frame >= m_endFrame) {
        stop();
    }
}

} // namespace recommendations
} // namespace mixxx
