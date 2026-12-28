#pragma once

#include <QAbstractTableModel>
#include <QList>
#include <QString>
#include <optional>

#include "library/recommendations/phraseblocks.h"
#include "library/recommendations/recommendationservice.h"
#include "util/color/colorpalette.h"

namespace mixxx {
namespace recommendations {

/// The rows of the recommendations list: per outro block a heading, below it
/// the intros that pass the tempo filter, best first, thumbs down last.
class RecommendationModel : public QAbstractTableModel {
    Q_OBJECT
  public:
    enum Column {
        ColumnCover = 0,
        ColumnTitle,
        ColumnArtist,
        ColumnKey,
        ColumnBpm,
        ColumnDeviation,
        ColumnMert,
        ColumnClap,
        ColumnBlocks,
        ColumnThumb,
        NumColumns,
    };
    enum Role {
        /// A coloured mark at the left edge of the cell (QColor).
        KeyColorRole = Qt::UserRole,
        /// Thumb as int.
        ThumbRole,
    };

    RecommendationModel(RecommendationService* pService,
            UserSettingsPointer pConfig,
            QObject* pParent);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section,
            Qt::Orientation orientation,
            int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    void setTempoFilter(TempoFilterMode mode, double limitPercent, bool useFileBpm);
    /// The tempo of the source track the candidates are compared with.
    double sourceBpm() const;

    /// Null for headings and notes.
    const Candidate* candidate(int row) const;
    const SourceGroup* sourceGroup(int row) const;
    /// Headings and notes span all columns.
    bool isTextRow(int row) const;

    /// A candidate can be found again after the list was rebuilt.
    struct CandidateKey {
        double sourceStart{0.0};
        int trackId{-1};
        double introStart{0.0};
    };
    std::optional<CandidateKey> key(int row) const;
    int findRow(const CandidateKey& key) const;
    /// The closest row with a candidate, starting at `row`, or -1.
    int firstCandidateRow(int row, int step) const;

  public slots:
    /// Builds the rows from the current state of the service.
    void rebuild();
    /// The tempo changed: only filter and percentages.
    void updateTempo();

  private slots:
    void slotSessionChanged();

  private:
    enum class RowType {
        Heading,
        Note,
        Candidate,
    };
    struct Row {
        RowType type{RowType::Candidate};
        int group{-1};
        int candidate{-1};
        QString text;
        Thumb thumb{Thumb::None};

        friend bool operator==(const Row& a, const Row& b) {
            return a.type == b.type && a.group == b.group &&
                    a.candidate == b.candidate && a.text == b.text &&
                    a.thumb == b.thumb;
        }
    };

    QList<Row> buildRows() const;
    QString headingText(const SourceGroup& group) const;
    QString toolTip(const SourceGroup& group, const Candidate& candidate) const;

    RecommendationService* const m_pService;
    const UserSettingsPointer m_pConfig;

    TempoFilterMode m_tempoMode{TempoFilterMode::Both};
    double m_tempoLimit{6.0};
    bool m_useFileBpm{false};

    ColorPalette m_keyPalette;
    bool m_keyColorsEnabled{false};

    /// A copy: the rows refer to it by index.
    QList<SourceGroup> m_groups;
    double m_sampleRate{0.0};
    QList<Row> m_rows;
};

} // namespace recommendations
} // namespace mixxx
