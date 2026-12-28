#include "track/sessionplayedtracks.h"

#include <QCoreApplication>
#include <QThread>

#include "moc_sessionplayedtracks.cpp"

// static
SessionPlayedTracks& SessionPlayedTracks::instance() {
    static SessionPlayedTracks s_instance;
    return s_instance;
}

// static
const QIcon& SessionPlayedTracks::icon() {
    static const QIcon s_icon = []() {
        const QString file =
                QStringLiteral(":/images/library/ic_library_session_played.svg");
        QIcon icon(file);
        // Not tinted in the selected row.
        icon.addFile(file, QSize(), QIcon::Selected);
        return icon;
    }();
    return s_icon;
}

void SessionPlayedTracks::set(TrackId trackId, bool played) {
    if (!trackId.isValid()) {
        return;
    }
    const auto* pApp = QCoreApplication::instance();
    if (pApp && QThread::currentThread() != pApp->thread()) {
        QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [this, trackId, played]() { set(trackId, played); },
                Qt::QueuedConnection);
        return;
    }
    if (played == m_tracks.contains(trackId)) {
        return;
    }
    if (played) {
        m_tracks.insert(trackId);
    } else {
        m_tracks.remove(trackId);
    }
    emit changed();
}
