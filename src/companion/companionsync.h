#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QString>

#include "preferences/usersettings.h"
#include "track/track_decl.h"

class TrackCollectionManager;

namespace mixxx {

/// Keeps the library in step with the shared state on the user's server, so
/// tracks can be prepared in the companion app and in other instances of
/// Mixxx as well.
///
/// The work is done by a program outside of Mixxx, [Companion],SyncCommand.
/// It knows the server and compares both sides. Without that setting nothing
/// of this is active. Mixxx calls the program
/// - when it starts, before the database is opened: the program may write to
///   the database only while nobody has it open,
/// - when it exits, after the database has been closed, without waiting,
/// - when the user asks for it ("Sync Now"). Mixxx is running then, so this
///   sends the own changes; what comes from the server waits for the next
///   start. Nothing ever happens by itself while Mixxx is running.
///
/// Beatgrids are the one thing the program does not write itself: hotcues,
/// loops and notes have to follow a grid that is corrected, and only Mixxx
/// knows how (see BeatFollow). New grids are left in a file next to the
/// database, and applyBeatgrids() puts them into the tracks.
class CompanionSync : public QObject {
    Q_OBJECT

  public:
    enum class Status {
        /// Not configured
        Off,
        Ok,
        /// The server could not be reached. Not an error: Mixxx goes on with
        /// what it has, and the changes are kept until the next time.
        Offline,
        Failed,
    };

    struct Result {
        Status status = Status::Off;
        /// What the user should know. Empty if there is nothing to say.
        QString message;
        /// What has been done, for a user who asked for it.
        QString summary;
    };

    explicit CompanionSync(UserSettingsPointer pConfig, QObject* pParent = nullptr);
    ~CompanionSync() override;

    bool isEnabled() const;

    /// The program gives up by itself after a few seconds without a server.
    /// This is for the case that it hangs: Mixxx has to start anyway.
    static constexpr int kTimeoutMillis = 30000;

    /// Runs the program and waits for it. The database must not be open.
    Result run(int timeoutMillis = kTimeoutMillis);

    /// Runs the program without waiting for it, even if Mixxx exits.
    void startDetached() const;

    /// Runs the program in the background, finished() tells how it went.
    /// Ignored while it is still running.
    void start();

    /// Puts the beatgrids (and the phrases that belong to them) that have
    /// been left by the program into their tracks. Returns their number.
    int applyBeatgrids(TrackCollectionManager* pTrackCollectionManager) const;

    static QString beatgridsFilePath(const QString& settingsPath);

    /// The last line of the output is a JSON object with the result.
    static Result parseOutput(const QByteArray& output);

  signals:
    void finished(const mixxx::CompanionSync::Result& result);

  private:
    bool prepare(QProcess* pProcess) const;

    const UserSettingsPointer m_pConfig;
    QProcess* m_pProcess;
};

} // namespace mixxx
