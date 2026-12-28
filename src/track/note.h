#pragma once

#include <QMutex>
#include <QObject>
#include <QString>
#include <memory>

#include "audio/frame.h"
#include "track/trackid.h"
#include "util/db/dbid.h"

/// What a transition note, i.e. one that refers to another track, is about.
/// The numbers are stored in the database.
enum class NoteDirection {
    Other = 0,
    /// Out of the track of the note, into the other one.
    Outgoing = 1,
    /// Out of the other track, into the one of the note.
    Incoming = 2,
};

inline NoteDirection noteDirectionFromInt(int value) {
    switch (value) {
    case static_cast<int>(NoteDirection::Outgoing):
        return NoteDirection::Outgoing;
    case static_cast<int>(NoteDirection::Incoming):
        return NoteDirection::Incoming;
    }
    return NoteDirection::Other;
}

/// Drawn in front of the text. Not the triangles that some fonts have as
/// coloured emoji.
inline QString noteDirectionSymbol(NoteDirection direction) {
    switch (direction) {
    case NoteDirection::Outgoing:
        return QStringLiteral("\u25ba");
    case NoteDirection::Incoming:
        return QStringLiteral("\u25c4");
    case NoteDirection::Other:
        break;
    }
    return QString();
}

/// A free-form, timecode-anchored text note attached to a track's waveform
/// (the "ETA Notes" feature, see the concept document section 4).
///
/// A note carries only its content, its position in the track and an optional
/// reference to *another* track (for transition notes, concept section 8).
/// Colors are intentionally NOT stored per note: they are global per-deck
/// settings that are applied at render time (concept section 9). Markdown
/// formatting is part of the content string and a rendering concern.
class Note : public QObject {
    Q_OBJECT

  public:
    Note() = delete;

    /// Load an existing note from the database.
    Note(
            DbId id,
            mixxx::audio::FramePos position,
            const QString& content,
            TrackId refTrackId,
            NoteDirection direction = NoteDirection::Other);

    /// Initialize a new note that has not been saved yet.
    Note(
            mixxx::audio::FramePos position,
            const QString& content,
            TrackId refTrackId,
            NoteDirection direction = NoteDirection::Other);

    ~Note() override = default;

    bool isDirty() const;
    DbId getId() const;

    mixxx::audio::FramePos getPosition() const;
    void setPosition(mixxx::audio::FramePos position);

    QString getContent() const;
    void setContent(const QString& content);

    /// Optional reference to *another* track this note relates to. An invalid
    /// TrackId means the note refers to its own track (the default).
    TrackId getRefTrackId() const;
    void setRefTrackId(TrackId refTrackId);

    /// Only means something if there is a reference.
    NoteDirection getDirection() const;
    void setDirection(NoteDirection direction);

  signals:
    void updated();

  private:
    void setDirty(bool dirty);
    void setId(DbId id);

    mutable QMutex m_mutex;

    bool m_bDirty;
    DbId m_dbId;
    mixxx::audio::FramePos m_position;
    QString m_content;
    TrackId m_refTrackId;
    NoteDirection m_direction;

    friend class Track;
    friend class NotesDAO;
};

class NotePointer : public std::shared_ptr<Note> {
  public:
    NotePointer() = default;
    explicit NotePointer(Note* pNote)
            : std::shared_ptr<Note>(pNote, deleteLater) {
    }

  private:
    static void deleteLater(Note* pNote);
};
