#include "library/recommendations/phrasethumbs.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>

#include "util/logger.h"

namespace mixxx {
namespace recommendations {

namespace {

const Logger kLogger("PhraseThumbs");

/// The same block, even if it was shifted a little since: correcting the
/// beatgrid moves all phrases of a track, and that must not lose the thumbs.
/// Blocks of one track do not overlap, so more than half of both is unique.
bool isSameBlock(const ThumbEnd& a, const ThumbEnd& b) {
    if (a.trackId != b.trackId) {
        return false;
    }
    const double overlap = std::min(a.endFrame, b.endFrame) -
            std::max(a.startFrame, b.startFrame);
    return overlap > (a.endFrame - a.startFrame) / 2.0 &&
            overlap > (b.endFrame - b.startFrame) / 2.0;
}

QJsonObject endToJson(const ThumbEnd& end) {
    return QJsonObject{
            {QStringLiteral("track"), end.trackId},
            {QStringLiteral("start"), end.startFrame},
            {QStringLiteral("end"), end.endFrame},
            {QStringLiteral("name"), end.name},
    };
}

ThumbEnd endFromJson(const QJsonObject& object) {
    return ThumbEnd{object.value(QStringLiteral("track")).toInt(-1),
            object.value(QStringLiteral("start")).toDouble(),
            object.value(QStringLiteral("end")).toDouble(),
            object.value(QStringLiteral("name")).toString()};
}

} // anonymous namespace

int PhraseThumbs::find(const ThumbEnd& source, const ThumbEnd& intro) const {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (isSameBlock(m_entries[i].source, source) &&
                isSameBlock(m_entries[i].intro, intro)) {
            return i;
        }
    }
    return -1;
}

Thumb PhraseThumbs::get(const ThumbEnd& source, const ThumbEnd& intro) const {
    const int i = find(source, intro);
    return i < 0 ? Thumb::None : m_entries[i].thumb;
}

void PhraseThumbs::set(const ThumbEnd& source,
        const ThumbEnd& intro,
        Thumb thumb,
        const QJsonObject& context) {
    const int i = find(source, intro);
    if (i >= 0) {
        m_entries.removeAt(i);
    }
    if (thumb != Thumb::None) {
        m_entries.append(Entry{source,
                intro,
                thumb,
                QDateTime::currentDateTime().toString(Qt::ISODate),
                context});
    }
}

QByteArray PhraseThumbs::toJson() const {
    QJsonArray thumbs;
    for (const Entry& entry : m_entries) {
        QJsonObject object{
                {QStringLiteral("source"), endToJson(entry.source)},
                {QStringLiteral("intro"), endToJson(entry.intro)},
                {QStringLiteral("thumb"), static_cast<int>(entry.thumb)},
                {QStringLiteral("date"), entry.date},
        };
        if (!entry.context.isEmpty()) {
            object.insert(QStringLiteral("context"), entry.context);
        }
        thumbs.append(object);
    }
    return QJsonDocument(QJsonObject{
                                 {QStringLiteral("version"), 1},
                                 {QStringLiteral("thumbs"), thumbs},
                         })
            .toJson();
}

bool PhraseThumbs::fromJson(const QByteArray& json) {
    const QJsonDocument document = QJsonDocument::fromJson(json);
    const QJsonValue thumbs = document.object().value(QStringLiteral("thumbs"));
    if (!thumbs.isArray()) {
        return false;
    }
    QList<Entry> entries;
    const QJsonArray array = thumbs.toArray();
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        const int thumb = object.value(QStringLiteral("thumb")).toInt();
        if (thumb == 0) {
            continue;
        }
        entries.append(Entry{endFromJson(object.value(QStringLiteral("source")).toObject()),
                endFromJson(object.value(QStringLiteral("intro")).toObject()),
                thumb > 0 ? Thumb::Up : Thumb::Down,
                object.value(QStringLiteral("date")).toString(),
                object.value(QStringLiteral("context")).toObject()});
    }
    m_entries = entries;
    return true;
}

void PhraseThumbs::load(const QString& path) {
    m_entries.clear();
    QFile file(path);
    if (!file.exists()) {
        return;
    }
    if (file.open(QIODevice::ReadOnly) && fromJson(file.readAll())) {
        return;
    }
    file.close();
    const QString aside = path + QStringLiteral(".unreadable-") +
            QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    kLogger.warning() << "Cannot read" << path << "- moving it to" << aside;
    QFile::rename(path, aside);
}

// static
bool PhraseThumbs::save(const QString& path, const QByteArray& json) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() ||
            !file.commit()) {
        kLogger.warning() << "Cannot write" << path << file.errorString();
        return false;
    }
    return true;
}

} // namespace recommendations
} // namespace mixxx
