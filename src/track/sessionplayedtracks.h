#pragma once

#include <QIcon>
#include <QObject>
#include <QSet>

#include "track/trackid.h"

/// The tracks that were played since Mixxx was started. Kept in memory only:
/// the `played` column of the library is not reset if Mixxx did not quit
/// properly, and a new start has to be a new session.
///
/// Filled by Track whenever its played flag changes, so ticking or clearing
/// "played" by hand counts as well. Only used in the GUI thread, apart from
/// set().
class SessionPlayedTracks : public QObject {
    Q_OBJECT
  public:
    static SessionPlayedTracks& instance();

    /// The green check mark.
    static const QIcon& icon();

    /// May be called from any thread.
    void set(TrackId trackId, bool played);

    bool contains(TrackId trackId) const {
        return m_tracks.contains(trackId);
    }

  signals:
    void changed();

  private:
    QSet<TrackId> m_tracks;
};
