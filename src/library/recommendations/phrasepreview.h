#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include "track/track_decl.h"
#include "track/trackid.h"

class Library;
class PlayerManager;

namespace mixxx {
namespace recommendations {

/// Plays one block of a track in the preview deck, from its start to its end.
/// Meanwhile the headphones carry nothing but the preview deck, see
/// [Master],headphone_preview_solo in EngineMixer.
class PhrasePreview : public QObject {
    Q_OBJECT
  public:
    PhrasePreview(Library* pLibrary, PlayerManager* pPlayerManager, QObject* pParent);

    /// Starts the block, in place of the one that is playing.
    void start(TrackId trackId, double startFrame, double endFrame);
    void stop();

    bool isActive() const {
        return m_state != State::Idle;
    }
    /// Whether this block is playing or about to.
    bool isActive(TrackId trackId, double startFrame) const {
        return isActive() && m_trackId == trackId && m_startFrame == startFrame;
    }
    TrackId trackId() const {
        return m_trackId;
    }

  signals:
    void changed();

  private:
    enum class State {
        Idle,
        Loading,
        Playing,
    };

    void onTrackLoaded(const TrackPointer& pTrack);
    void onLoadRequested(const TrackPointer& pTrack, const QString& group);
    void begin();
    void slotTick();
    void finish();

    Library* const m_pLibrary;
    PlayerManager* const m_pPlayerManager;
    const QString m_group;
    QTimer m_timer;
    bool m_isConnected{false};
    bool m_isLoading{false};

    State m_state{State::Idle};
    TrackId m_trackId;
    double m_startFrame{0.0};
    double m_endFrame{0.0};
    /// The deck was seen inside the block: from then on, leaving it is the end.
    bool m_hasArrived{false};
    int m_ticks{0};
};

} // namespace recommendations
} // namespace mixxx
