#include "library/recommendations/recommendationmodel.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <algorithm>
#include <cmath>

#include "moc_recommendationmodel.cpp"
#include "preferences/colorpalettesettings.h"
#include "track/keyutils.h"
#include "track/sessionplayedtracks.h"
#include "track/trackid.h"

namespace mixxx {
namespace recommendations {

namespace {

/// Both models agree from this rank on: the row is marked.
constexpr double kStrongRank = 0.95;

const QColor kStrongColor(0x6f, 0xd0, 0x8c);
const QColor kFallbackColor(0xf0, 0xa0, 0x40);
const QColor kNoteColor(0x90, 0x90, 0x90);
const QColor kThumbsDownColor(0x60, 0x60, 0x60);

QString formatRank(double rank) {
    // Rounded down, "100 %" would claim to be better than itself.
    return QStringLiteral("%1 %").arg(static_cast<int>(rank * 100.0));
}

QString formatPosition(double frame, double sampleRate) {
    if (sampleRate <= 0.0) {
        return QString();
    }
    const int seconds = static_cast<int>(std::round(std::abs(frame) / sampleRate));
    return QStringLiteral("%1%2:%3")
            .arg(frame < 0.0 && seconds > 0 ? QStringLiteral("-") : QString())
            .arg(seconds / 60)
            .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

bool isStrong(const BlockMatch& match) {
    return match.mert >= kStrongRank && match.clap >= kStrongRank;
}

} // anonymous namespace

RecommendationModel::RecommendationModel(RecommendationService* pService,
        UserSettingsPointer pConfig,
        QObject* pParent)
        : QAbstractTableModel(pParent),
          m_pService(pService),
          m_pConfig(pConfig),
          m_keyPalette(ColorPaletteSettings(pConfig).getConfigKeyColorPalette()) {
    connect(m_pService,
            &RecommendationService::recommendationsChanged,
            this,
            &RecommendationModel::rebuild);
    connect(m_pService,
            &RecommendationService::sourceChanged,
            this,
            &RecommendationModel::rebuild);
    connect(m_pService,
            &RecommendationService::thumbsChanged,
            this,
            &RecommendationModel::updateTempo);
    connect(m_pService,
            &RecommendationService::currentBpmChanged,
            this,
            &RecommendationModel::updateTempo);
    // Queued: it is emitted while the track is locked.
    connect(&SessionPlayedTracks::instance(),
            &SessionPlayedTracks::changed,
            this,
            &RecommendationModel::slotSessionChanged,
            Qt::QueuedConnection);
}

void RecommendationModel::slotSessionChanged() {
    if (!m_rows.isEmpty()) {
        emit dataChanged(index(0, ColumnTitle), index(rowCount() - 1, ColumnTitle));
    }
}

int RecommendationModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int RecommendationModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : NumColumns;
}

void RecommendationModel::setTempoFilter(
        TempoFilterMode mode, double limitPercent, bool useFileBpm) {
    m_tempoMode = mode;
    m_tempoLimit = limitPercent;
    m_useFileBpm = useFileBpm;
    updateTempo();
}

double RecommendationModel::sourceBpm() const {
    const auto& source = m_pService->source();
    return m_useFileBpm ? source.fileBpm : source.currentBpm;
}

QString RecommendationModel::headingText(const SourceGroup& group) const {
    const QString type = phraseTypeName(group.block.type);
    const auto count = static_cast<int>(group.block.phrases.size());
    QString text = count > 1
            ? QStringLiteral("%1 %2–%3")
                      .arg(type)
                      .arg(group.block.firstNumber)
                      .arg(group.block.firstNumber + count - 1)
            : QStringLiteral("%1 %2").arg(type).arg(group.block.firstNumber);
    const QString position = formatPosition(group.block.startFrame(), m_sampleRate);
    if (!position.isEmpty()) {
        text = tr("%1, from %2").arg(text, position);
    }
    if (group.isGrooveFallback) {
        text = tr("No outro in this track, matching the last groove: %1").arg(text);
    }
    return text;
}

QList<RecommendationModel::Row> RecommendationModel::buildRows() const {
    QList<Row> rows;
    const double bpm = sourceBpm();
    for (int g = 0; g < m_groups.size(); ++g) {
        const SourceGroup& group = m_groups[g];
        rows.append(Row{RowType::Heading, g, -1, headingText(group), Thumb::None});
        if (!group.hasVectors) {
            rows.append(Row{RowType::Note,
                    g,
                    -1,
                    tr("These phrases are not in the atlas yet."),
                    Thumb::None});
            continue;
        }
        QList<Row> thumbsDown;
        qsizetype before = rows.size();
        for (int c = 0; c < group.candidates.size(); ++c) {
            const Candidate& candidate = group.candidates[c];
            if (!passesTempoFilter(tempoDeviationPercent(candidate.track.bpm, bpm),
                        m_tempoMode,
                        m_tempoLimit)) {
                continue;
            }
            const Thumb thumb = m_pService->thumb(group, candidate);
            Row row{RowType::Candidate, g, c, QString(), thumb};
            if (thumb == Thumb::Down) {
                thumbsDown.append(row);
            } else {
                rows.append(row);
            }
        }
        rows.append(thumbsDown);
        if (rows.size() == before) {
            rows.append(Row{RowType::Note,
                    g,
                    -1,
                    group.candidates.isEmpty()
                            ? tr("No track with an intro to compare.")
                            : tr("No intro within the tempo filter."),
                    Thumb::None});
        }
    }
    return rows;
}

void RecommendationModel::rebuild() {
    beginResetModel();
    m_keyColorsEnabled = m_pConfig->getValue(
                                 ConfigKey("[Config]", "key_colors_enabled"), 1) != 0;
    if (m_pService->isUpToDate()) {
        m_groups = m_pService->recommendations().groups;
        m_sampleRate = m_pService->recommendations().sampleRate;
    } else {
        m_groups.clear();
    }
    m_rows = buildRows();
    endResetModel();
}

void RecommendationModel::updateTempo() {
    QList<Row> rows = buildRows();
    if (rows == m_rows) {
        if (!m_rows.isEmpty()) {
            emit dataChanged(index(0, ColumnDeviation),
                    index(rowCount() - 1, ColumnDeviation));
        }
        return;
    }
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
}

const Candidate* RecommendationModel::candidate(int row) const {
    if (row < 0 || row >= m_rows.size() || m_rows[row].type != RowType::Candidate) {
        return nullptr;
    }
    return &m_groups[m_rows[row].group].candidates[m_rows[row].candidate];
}

const SourceGroup* RecommendationModel::sourceGroup(int row) const {
    if (row < 0 || row >= m_rows.size()) {
        return nullptr;
    }
    return &m_groups[m_rows[row].group];
}

bool RecommendationModel::isTextRow(int row) const {
    return row >= 0 && row < m_rows.size() && m_rows[row].type != RowType::Candidate;
}

std::optional<RecommendationModel::CandidateKey> RecommendationModel::key(int row) const {
    const Candidate* pCandidate = candidate(row);
    if (!pCandidate) {
        return std::nullopt;
    }
    return CandidateKey{sourceGroup(row)->block.startFrame(),
            pCandidate->track.trackId,
            pCandidate->intro.startFrame()};
}

int RecommendationModel::findRow(const CandidateKey& wanted) const {
    for (int row = 0; row < m_rows.size(); ++row) {
        const std::optional<CandidateKey> candidateKey = key(row);
        if (candidateKey && candidateKey->trackId == wanted.trackId &&
                candidateKey->introStart == wanted.introStart &&
                candidateKey->sourceStart == wanted.sourceStart) {
            return row;
        }
    }
    return -1;
}

int RecommendationModel::firstCandidateRow(int row, int step) const {
    for (; row >= 0 && row < m_rows.size(); row += step) {
        if (m_rows[row].type == RowType::Candidate) {
            return row;
        }
    }
    return -1;
}

Qt::ItemFlags RecommendationModel::flags(const QModelIndex& index) const {
    if (!index.isValid() || isTextRow(index.row())) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

QVariant RecommendationModel::headerData(
        int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal) {
        return QVariant();
    }
    if (role == Qt::DisplayRole) {
        switch (section) {
        case ColumnCover:
            return tr("Cover");
        case ColumnTitle:
            return tr("Title");
        case ColumnArtist:
            return tr("Artist");
        case ColumnKey:
            return tr("Key");
        case ColumnBpm:
            return tr("BPM");
        case ColumnDeviation:
            return tr("+/−");
        case ColumnMert:
            return QStringLiteral("MERT");
        case ColumnClap:
            return QStringLiteral("CLAP");
        case ColumnBlocks:
            return tr("Preview");
        case ColumnThumb:
            return QString();
        }
    } else if (role == Qt::ToolTipRole) {
        switch (section) {
        case ColumnDeviation:
            return tr("Tempo of the track relative to the source track");
        case ColumnMert:
        case ColumnClap:
            return tr("How well the sound matches: 98 % is better than 98 % of "
                      "all outro/intro pairs in the library.");
        case ColumnBlocks:
            return tr("The sections of the track. Click one to hear it in the "
                      "headphones, click it again to stop.");
        case ColumnThumb:
            return tr("Thumbs up or down for exactly this transition");
        }
    }
    return QVariant();
}

QString RecommendationModel::toolTip(
        const SourceGroup& group, const Candidate& candidate) const {
    const QString pair = QStringLiteral("%1 %2 → %3 %4")
                                 .arg(phraseTypeName(group.block.type))
                                 .arg(group.block.firstNumber + candidate.match.sourceIndex)
                                 .arg(phraseTypeName(candidate.intro.type))
                                 .arg(candidate.intro.firstNumber + candidate.match.introIndex);
    return tr("Best match: %1\nLoads at %2")
            .arg(pair,
                    formatPosition(candidate.intro.startFrame(), candidate.track.sampleRate));
}

QVariant RecommendationModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size()) {
        return QVariant();
    }
    const Row& row = m_rows[index.row()];
    const SourceGroup& group = m_groups[row.group];
    if (row.type != RowType::Candidate) {
        if (index.column() != 0) {
            return QVariant();
        }
        switch (role) {
        case Qt::DisplayRole:
            return row.text;
        case Qt::ForegroundRole:
            if (row.type == RowType::Note) {
                return QBrush(kNoteColor);
            }
            return group.isGrooveFallback ? QVariant(QBrush(kFallbackColor)) : QVariant();
        case Qt::TextAlignmentRole:
            return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
        }
        return QVariant();
    }

    const Candidate& candidate = group.candidates[row.candidate];
    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case ColumnTitle:
            return candidate.track.title;
        case ColumnArtist:
            return candidate.track.artist;
        case ColumnKey: {
            const auto chromaticKey = KeyUtils::keyFromNumericValue(candidate.track.keyId);
            return chromaticKey == track::io::key::INVALID
                    ? candidate.track.keyText
                    : KeyUtils::keyToString(chromaticKey);
        }
        case ColumnBpm:
            return candidate.track.bpm > 0.0
                    ? QString::number(candidate.track.bpm, 'f', 1)
                    : QString();
        case ColumnDeviation: {
            const std::optional<double> deviation =
                    tempoDeviationPercent(candidate.track.bpm, sourceBpm());
            if (!deviation) {
                return QString();
            }
            // No "-0.0".
            const double rounded = std::round(*deviation * 10.0) / 10.0;
            if (rounded == 0.0) {
                return QStringLiteral("0.0 %");
            }
            return QStringLiteral("%1%2 %")
                    .arg(rounded > 0.0 ? QStringLiteral("+") : QStringLiteral("−"),
                            QString::number(std::abs(rounded), 'f', 1));
        }
        case ColumnMert:
            return formatRank(candidate.match.mert);
        case ColumnClap:
            return formatRank(candidate.match.clap);
        }
        return QVariant();
    case Qt::DecorationRole:
        if (index.column() == ColumnTitle &&
                SessionPlayedTracks::instance().contains(
                        TrackId(QVariant(candidate.track.trackId)))) {
            return SessionPlayedTracks::icon();
        }
        return QVariant();
    case Qt::ToolTipRole:
        return toolTip(group, candidate);
    case Qt::ForegroundRole:
        if (row.thumb == Thumb::Down) {
            return QBrush(kThumbsDownColor);
        }
        if ((index.column() == ColumnMert || index.column() == ColumnClap) &&
                isStrong(candidate.match)) {
            return QBrush(kStrongColor);
        }
        return QVariant();
    case Qt::TextAlignmentRole:
        switch (index.column()) {
        case ColumnBpm:
        case ColumnDeviation:
        case ColumnMert:
        case ColumnClap:
            return QVariant(Qt::AlignRight | Qt::AlignVCenter);
        }
        return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
    case KeyColorRole:
        if (index.column() == ColumnKey && m_keyColorsEnabled) {
            const auto chromaticKey = KeyUtils::keyFromNumericValue(candidate.track.keyId);
            if (chromaticKey != track::io::key::INVALID) {
                return KeyUtils::keyToColor(chromaticKey, m_keyPalette);
            }
        }
        return QVariant();
    case ThumbRole:
        return static_cast<int>(row.thumb);
    }
    return QVariant();
}

} // namespace recommendations
} // namespace mixxx
