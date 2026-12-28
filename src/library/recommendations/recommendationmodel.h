#pragma once

#include <QAbstractTableModel>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>

#include "library/recommendations/phraseblocks.h"
#include "library/recommendations/recommendationservice.h"
#include "util/color/colorpalette.h"

namespace mixxx {
namespace recommendations {

/// The tabs of the panel. The numbers are stored in the settings.
enum class RecommendationTab {
    /// Out of an outro into an intro, one after the other.
    OutroIntro = 0,
    /// Two quiet phrases at the same time.
    Blend = 1,
    /// A quiet phrase over a groove.
    Layer = 2,
    /// Two grooves at the same time.
    Groove = 3,
    /// The tracks the user has connected with this one: by a note that refers
    /// to the other track, or by reference hotcues.
    References = 4,
};
constexpr int kNumRecommendationTabs = 5;

/// The rows of the recommendations list: per outro block a heading, below it
/// the intros that pass the tempo filter, best first, thumbs down last. In the
/// other tabs a heading per way to combine two phrases, and below it one row
/// per track, with the best pair of phrases. In the tab "References" a heading
/// per relation.
class RecommendationModel : public QAbstractTableModel {
    Q_OBJECT
  public:
    enum Column {
        ColumnCover = 0,
        /// Check mark: played since Mixxx was started.
        ColumnSession,
        ColumnTitle,
        ColumnArtist,
        ColumnKey,
        ColumnBpm,
        ColumnDeviation,
        /// The phrase of the source track.
        ColumnSource,
        ColumnKeyFit,
        ColumnVocals,
        ColumnMert,
        ColumnClap,
        ColumnBlocks,
        ColumnThumb,
        /// What the user has written about the two tracks.
        ColumnReferenceNote,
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
    bool setData(const QModelIndex& index,
            const QVariant& value,
            int role = Qt::EditRole) override;

    void setTab(RecommendationTab tab);
    RecommendationTab tab() const {
        return m_tab;
    }
    /// Only phrases of the source track that are not over yet.
    void setLive(bool live);
    /// Only phrases that start within the first `percent` of the other tracks.
    void setTargetRange(int percent);
    /// Phrases of less than 16 beats, too.
    void setWithShort(bool withShort);
    /// Which columns the current tab has a use for.
    bool isColumnUsed(int column) const;
    /// The one that gets the width the others leave.
    int stretchedColumn() const;
    /// While a cell is being edited the rows stay as they are. What has changed
    /// meanwhile follows afterwards.
    void setEditing(bool editing);

    void setTempoFilter(TempoFilterMode mode, double limitPercent, bool useFileBpm);
    /// The tempo of the source track the candidates are compared with.
    double sourceBpm() const;

    /// Null for headings and notes.
    const Candidate* candidate(int row) const;
    const SourceGroup* sourceGroup(int row) const;
    /// Headings and notes span all columns.
    bool isTextRow(int row) const;

    /// How the candidate got into the list, to be stored with its thumb.
    QJsonObject thumbContext(int row) const;

    /// A candidate can be found again after the list was rebuilt.
    struct CandidateKey {
        RecommendationTab tab{RecommendationTab::OutroIntro};
        int group{0};
        double sourceStart{0.0};
        int trackId{-1};
        double introStart{0.0};
        std::optional<Relation> relation;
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

    /// Whether the tab compares single phrases.
    bool isPairsTab() const;
    QList<Row> buildRows() const;
    void buildReferenceGroups();
    /// Fills m_groups from the pairs of single phrases.
    void buildPairGroups();
    QString headingText(const SourceGroup& group) const;
    QString pairToolTip(const Candidate& candidate) const;
    QString toolTip(const SourceGroup& group, const Candidate& candidate) const;

    RecommendationService* const m_pService;
    const UserSettingsPointer m_pConfig;

    RecommendationTab m_tab{RecommendationTab::OutroIntro};
    bool m_isLive{false};
    int m_targetRange{100};
    bool m_isWithShort{false};
    TempoFilterMode m_tempoMode{TempoFilterMode::Both};
    double m_tempoLimit{6.0};
    bool m_useFileBpm{false};

    ColorPalette m_keyPalette;
    bool m_keyColorsEnabled{false};

    /// A copy: the rows refer to it by index.
    QList<SourceGroup> m_groups;
    struct PairGroup {
        QString heading;
        /// Why there are no candidates.
        QString note;
    };
    /// Belongs to m_groups in the tabs that compare single phrases.
    QList<PairGroup> m_pairGroups;
    double m_sampleRate{0.0};
    /// The track the rows of the tab "References" are for.
    int m_referenceSourceId{-1};
    bool m_isEditing{false};
    bool m_isRebuildPending{false};
    QList<Row> m_rows;
};

} // namespace recommendations
} // namespace mixxx
