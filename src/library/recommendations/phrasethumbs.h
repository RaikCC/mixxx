#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include "library/recommendations/phraseblocks.h"

namespace mixxx {
namespace recommendations {

enum class Thumb {
    Down = -1,
    None = 0,
    Up = 1,
};

/// One end of a rated transition: a block of a track.
struct ThumbEnd {
    int trackId{-1};
    double startFrame{0.0};
    double endFrame{0.0};
    /// "Artist - Title", only for people who read the file.
    QString name;
};

/// The user's thumbs up and down. A thumb belongs to exactly one combination
/// of a source block and an intro block, not to the two tracks. Stored in a
/// JSON file of its own next to the Mixxx database.
class PhraseThumbs {
  public:
    Thumb get(const ThumbEnd& source, const ThumbEnd& intro) const;
    /// `context`: how the transition was recommended. Only stored, for later
    /// evaluation; a new thumb replaces that of the old one.
    void set(const ThumbEnd& source,
            const ThumbEnd& intro,
            Thumb thumb,
            const QJsonObject& context = {});

    qsizetype size() const {
        return m_entries.size();
    }

    QByteArray toJson() const;
    /// Returns false, and changes nothing, if this is not a thumbs file.
    bool fromJson(const QByteArray& json);

    /// Reads the file. A missing file is fine. One that cannot be read is
    /// moved aside instead of being overwritten with the next thumb.
    void load(const QString& path);
    static bool save(const QString& path, const QByteArray& json);

  private:
    struct Entry {
        ThumbEnd source;
        ThumbEnd intro;
        Thumb thumb{Thumb::None};
        QString date;
        QJsonObject context;
    };

    int find(const ThumbEnd& source, const ThumbEnd& intro) const;

    QList<Entry> m_entries;
};

} // namespace recommendations
} // namespace mixxx
