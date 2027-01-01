#include "companion/companionsync.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSqlQuery>

#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "moc_companionsync.cpp"
#include "track/beats.h"
#include "track/phrase.h"
#include "track/track.h"
#include "util/logger.h"

namespace mixxx {

namespace {

const Logger kLogger("CompanionSync");

const ConfigKey kCommandConfigKey(
        QStringLiteral("[Companion]"), QStringLiteral("SyncCommand"));

constexpr int kTerminateMillis = 2000;

const QString kOrders = QStringLiteral("auftraege");
const QString kDone = QStringLiteral("erledigt");

CompanionSync::Result failed(const QString& message) {
    kLogger.warning() << message;
    return {CompanionSync::Status::Failed, message, QString()};
}

QByteArray beatsInDatabase(const QSqlDatabase& database, TrackId trackId) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT beats FROM library WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId.toVariant());
    return query.exec() && query.next() ? query.value(0).toByteArray() : QByteArray();
}

/// Returns true once the new grid is in the database.
bool applyBeatgrid(TrackCollectionManager* pTrackCollectionManager,
        TrackId trackId,
        const QJsonObject& content) {
    const TrackPointer pTrack = pTrackCollectionManager->getTrackById(trackId);
    if (!pTrack || !pTrack->getSampleRate().isValid()) {
        kLogger.warning() << "Cannot load track" << trackId;
        return false;
    }
    const QByteArray serialized = QByteArray::fromBase64(
            content.value(QLatin1String("beats")).toString().toLatin1());
    const BeatsPointer pBeats = Beats::fromByteArray(pTrack->getSampleRate(),
            content.value(QLatin1String("beats_version")).toString(),
            content.value(QLatin1String("beats_sub_version")).toString(),
            serialized);
    if (!pBeats) {
        kLogger.warning() << "Cannot read the new beatgrid of" << pTrack->getLocation();
        return false;
    }
    QList<PhrasePointer> phrases;
    const QJsonArray phraseValues = content.value(QLatin1String("phrasen")).toArray();
    for (const auto& value : phraseValues) {
        const QJsonObject phrase = value.toObject();
        phrases.append(PhrasePointer(new Phrase(
                phraseTypeFromInt(phrase.value(QLatin1String("type")).toInt()),
                audio::FramePos::fromEngineSamplePos(
                        phrase.value(QLatin1String("position")).toDouble()),
                audio::FramePos::fromEngineSamplePos(
                        phrase.value(QLatin1String("end_position")).toDouble()),
                static_cast<PhraseSource>(
                        phrase.value(QLatin1String("source")).toInt()))));
    }

    // The markers follow in here. The lock is part of what comes from the
    // server, it does not protect the track from its own new grid.
    pTrack->setBpmLocked(false);
    pTrack->trySetBeats(pBeats);
    // These have been made for the new grid already.
    pTrack->setDownbeatPosition(audio::FramePos::fromEngineSamplePosMaybeInvalid(
            content.value(QLatin1String("downbeat_position")).toDouble()));
    pTrack->setPhrases(phrases);
    pTrack->setBpmLocked(content.value(QLatin1String("bpm_lock")).toInt() != 0);

    pTrackCollectionManager->saveTrack(pTrack);
    return beatsInDatabase(pTrackCollectionManager->internalCollection()->database(),
                   trackId) == pBeats->toByteArray();
}

} // namespace

CompanionSync::CompanionSync(UserSettingsPointer pConfig, QObject* pParent)
        : QObject(pParent),
          m_pConfig(std::move(pConfig)),
          m_pProcess(nullptr) {
}

CompanionSync::~CompanionSync() {
    if (m_pProcess) {
        // Mixxx exits while the program is still running. Let it finish its
        // work, only the answer is of no use anymore.
        m_pProcess->disconnect(this);
        m_pProcess->waitForFinished(kTimeoutMillis);
    }
}

bool CompanionSync::isEnabled() const {
    return !m_pConfig->getValueString(kCommandConfigKey).trimmed().isEmpty();
}

bool CompanionSync::prepare(QProcess* pProcess) const {
    QStringList command = QProcess::splitCommand(m_pConfig->getValueString(kCommandConfigKey));
    if (command.isEmpty()) {
        return false;
    }
    pProcess->setProgram(command.takeFirst());
    // The program refuses to work on a database it is not configured for.
    // An instance with another settings path, like a development build,
    // cannot mix up the two.
    command << QStringLiteral("--mixxx-db")
            << QDir(m_pConfig->getSettingsPath()).filePath(QStringLiteral("mixxxdb.sqlite"));
    pProcess->setArguments(command);
    pProcess->setStandardInputFile(QProcess::nullDevice());
    return true;
}

CompanionSync::Result CompanionSync::run(int timeoutMillis) {
    QProcess process;
    if (!prepare(&process)) {
        return {};
    }
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    process.start();
    if (!process.waitForStarted()) {
        return failed(tr("The sync program could not be started: %1").arg(process.errorString()));
    }
    if (!process.waitForFinished(timeoutMillis)) {
        // It must not go on while Mixxx opens the database.
        process.terminate();
        if (!process.waitForFinished(kTerminateMillis)) {
            process.kill();
            process.waitForFinished();
        }
        return failed(tr("The sync program did not finish in time."));
    }
    const QByteArray output = process.readAllStandardOutput();
    kLogger.info().noquote() << QString::fromUtf8(output).trimmed();
    return parseOutput(output);
}

void CompanionSync::startDetached() const {
    QProcess process;
    if (!prepare(&process)) {
        return;
    }
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    if (!process.startDetached()) {
        kLogger.warning() << "The sync program could not be started:" << process.errorString();
    }
}

void CompanionSync::start() {
    if (m_pProcess) {
        return;
    }
    m_pProcess = new QProcess(this);
    if (!prepare(m_pProcess)) {
        delete m_pProcess;
        m_pProcess = nullptr;
        return;
    }
    m_pProcess->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    const auto done = [this](const Result& result) {
        m_pProcess->disconnect(this);
        m_pProcess->deleteLater();
        m_pProcess = nullptr;
        emit finished(result);
    };
    connect(m_pProcess, &QProcess::finished, this, [this, done] {
        const QByteArray output = m_pProcess->readAllStandardOutput();
        kLogger.info().noquote() << QString::fromUtf8(output).trimmed();
        done(parseOutput(output));
    });
    connect(m_pProcess, &QProcess::errorOccurred, this, [this, done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(failed(tr("The sync program could not be started: %1")
                                .arg(m_pProcess->errorString())));
        }
    });
    m_pProcess->start();
}

// static
CompanionSync::Result CompanionSync::parseOutput(const QByteArray& output) {
    const QByteArray trimmed = output.trimmed();
    const QJsonObject json =
            QJsonDocument::fromJson(trimmed.mid(trimmed.lastIndexOf('\n') + 1)).object();
    const QString status = json.value(QLatin1String("status")).toString();
    Result result{Status::Failed,
            json.value(QLatin1String("meldung")).toString(),
            json.value(QLatin1String("bericht")).toString()};
    if (status == QLatin1String("ok")) {
        result.status = Status::Ok;
    } else if (status == QLatin1String("offline")) {
        result.status = Status::Offline;
    } else if (result.message.isEmpty()) {
        result.message = tr("The sync program failed without an answer.");
    }
    return result;
}

// static
QString CompanionSync::beatgridsFilePath(const QString& settingsPath) {
    return QDir(settingsPath).filePath(QStringLiteral("abgleich-raster.json"));
}

int CompanionSync::applyBeatgrids(TrackCollectionManager* pTrackCollectionManager) const {
    const QString filePath = beatgridsFilePath(m_pConfig->getSettingsPath());
    QFile file(filePath);
    if (!isEnabled() || !file.exists()) {
        return 0;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        kLogger.warning() << "Cannot read" << filePath << file.errorString();
        return 0;
    }
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();

    QJsonArray orders = root.value(kOrders).toArray();
    int count = 0;
    for (int i = 0; i < orders.size(); ++i) {
        QJsonObject order = orders.at(i).toObject();
        if (order.value(kDone).toBool()) {
            continue;
        }
        const TrackId trackId(order.value(QLatin1String("track_id")).toVariant());
        if (!trackId.isValid() ||
                !applyBeatgrid(pTrackCollectionManager,
                        trackId,
                        order.value(QLatin1String("inhalt")).toObject())) {
            continue;
        }
        order.insert(kDone, true);
        orders.replace(i, order);
        ++count;
    }
    if (count > 0) {
        // The program takes the new grids as known from here on.
        root.insert(kOrders, orders);
        QSaveFile saveFile(filePath);
        if (!saveFile.open(QIODevice::WriteOnly) ||
                saveFile.write(QJsonDocument(root).toJson()) < 0 ||
                !saveFile.commit()) {
            kLogger.warning() << "Cannot write" << filePath << saveFile.errorString();
        }
        kLogger.info() << "Applied" << count << "beatgrids";
    }
    return count;
}

} // namespace mixxx
