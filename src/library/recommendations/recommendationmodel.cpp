#include "library/recommendations/recommendationmodel.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <algorithm>
#include <cmath>
#include <functional>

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

QString phraseText(const PhraseBlock& block, double sampleRate) {
    QString text = QStringLiteral("%1 %2").arg(phraseTypeName(block.type)).arg(block.firstNumber);
    const QString position = formatPosition(block.startFrame(), sampleRate);
    return position.isEmpty() ? text : text + QStringLiteral(" · ") + position;
}

/// The less certain one of the two.
KeyOrigin keyOrigin(const Candidate& candidate) {
    return std::max(candidate.sourceTraits.keyOrigin, candidate.introTraits.keyOrigin);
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
            [this]() {
                if (m_tab == RecommendationTab::OutroIntro) {
                    rebuild();
                }
            });
    connect(m_pService,
            &RecommendationService::sourceChanged,
            this,
            &RecommendationModel::rebuild);
    connect(m_pService,
            &RecommendationService::pairsChanged,
            this,
            [this]() {
                if (isPairsTab()) {
                    rebuild();
                }
            });
    connect(m_pService,
            &RecommendationService::referencesChanged,
            this,
            [this]() {
                if (m_tab == RecommendationTab::References) {
                    rebuild();
                }
            });
    connect(m_pService,
            &RecommendationService::sourcePhraseChanged,
            this,
            [this]() {
                if (isPairsTab() && m_isLive) {
                    rebuild();
                }
            });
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
        emit dataChanged(index(0, ColumnSession), index(rowCount() - 1, ColumnSession));
    }
}

int RecommendationModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int RecommendationModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : NumColumns;
}

void RecommendationModel::setTab(RecommendationTab tab) {
    if (tab != m_tab) {
        // The view asks for the keys of the old rows first.
        beginResetModel();
        m_tab = tab;
        m_rows.clear();
        m_groups.clear();
        m_pairGroups.clear();
        endResetModel();
        rebuild();
    }
}

void RecommendationModel::setLive(bool live) {
    if (live != m_isLive) {
        m_isLive = live;
        if (isPairsTab()) {
            rebuild();
        }
    }
}

void RecommendationModel::setTargetRange(int percent) {
    if (percent != m_targetRange) {
        m_targetRange = percent;
        if (isPairsTab()) {
            rebuild();
        }
    }
}

void RecommendationModel::setWithShort(bool withShort) {
    if (withShort != m_isWithShort) {
        m_isWithShort = withShort;
        if (isPairsTab()) {
            rebuild();
        }
    }
}

bool RecommendationModel::isPairsTab() const {
    switch (m_tab) {
    case RecommendationTab::Blend:
    case RecommendationTab::Layer:
    case RecommendationTab::Groove:
        return true;
    case RecommendationTab::OutroIntro:
    case RecommendationTab::References:
        break;
    }
    return false;
}

int RecommendationModel::stretchedColumn() const {
    return m_tab == RecommendationTab::References ? ColumnReferenceNote : ColumnBlocks;
}

void RecommendationModel::setEditing(bool editing) {
    m_isEditing = editing;
    if (!editing && m_isRebuildPending) {
        rebuild();
    }
}

bool RecommendationModel::isColumnUsed(int column) const {
    if (m_tab == RecommendationTab::References) {
        switch (column) {
        case ColumnCover:
        case ColumnSession:
        case ColumnTitle:
        case ColumnArtist:
        case ColumnDeviation:
        case ColumnReferenceNote:
            return true;
        }
        return false;
    }
    switch (column) {
    case ColumnBpm:
        // Room for the other columns; the deviation tells what matters.
    case ColumnKey:
        // The key of the whole track says little about a single phrase.
        return m_tab == RecommendationTab::OutroIntro;
    case ColumnReferenceNote:
        return false;
    case ColumnSource:
    case ColumnKeyFit:
        return m_tab != RecommendationTab::OutroIntro;
    case ColumnVocals:
        return m_tab == RecommendationTab::Layer;
    case ColumnMert:
    case ColumnClap:
        return m_tab != RecommendationTab::Layer;
    }
    return true;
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
    if (group.isChosen) {
        text = tr("Your choice: %1").arg(text);
    } else if (group.isGrooveFallback) {
        text = tr("No outro in this track, matching the last groove: %1").arg(text);
    }
    return text;
}

void RecommendationModel::buildPairGroups() {
    const PhrasePairs& pairs = m_pService->pairs();
    QList<PairKind> kinds;
    switch (m_tab) {
    case RecommendationTab::Blend:
        kinds = {PairKind::Blend};
        break;
    case RecommendationTab::Layer:
        kinds = {PairKind::LayerOverSource, PairKind::LayerOverTarget};
        break;
    case RecommendationTab::Groove:
        kinds = {PairKind::Groove};
        break;
    case RecommendationTab::OutroIntro:
    case RecommendationTab::References:
        return;
    }
    const std::optional<double> chosenStart = m_pService->chosenStart();
    std::optional<int> chosen;
    for (int i = 0; chosenStart && i < pairs.sourcePhrases.size(); ++i) {
        if (pairs.sourcePhrases[i].block.startFrame() == *chosenStart) {
            chosen = i;
        }
    }
    // A chosen phrase counts even if it is over.
    const std::optional<double> fromFrame = m_isLive && !chosen
            ? std::optional<double>(m_pService->sourceFrame())
            : std::nullopt;
    const bool isInAtlas = chosen
            ? pairs.sourcePhrases[*chosen].atlasId >= 0
            : std::any_of(pairs.sourcePhrases.cbegin(),
                      pairs.sourcePhrases.cend(),
                      [](const AnalyzedPhrase& phrase) { return phrase.atlasId >= 0; });
    if (chosen && m_tab == RecommendationTab::Layer) {
        // Only the direction the phrase is good for.
        const PhraseRole role = pairs.sourcePhrases[*chosen].traits.role;
        if (role == PhraseRole::Quiet) {
            kinds = {PairKind::LayerOverTarget};
        } else if (role != PhraseRole::None) {
            kinds = {PairKind::LayerOverSource};
        }
    }

    for (const PairKind kind : std::as_const(kinds)) {
        PairGroup pairGroup;
        PhraseRole role = PhraseRole::Quiet;
        switch (kind) {
        case PairKind::Blend:
            pairGroup.heading = tr("Quiet phrases of both tracks, by timbre");
            break;
        case PairKind::LayerOverSource:
            pairGroup.heading = tr("Quiet phrases of the new track over yours with drums, by key");
            role = PhraseRole::Groove;
            break;
        case PairKind::LayerOverTarget:
            pairGroup.heading = tr("Your quiet phrases over those with drums of the new track, by key");
            break;
        case PairKind::Groove:
            pairGroup.heading = tr("Grooves and drops of both tracks, by timbre");
            role = PhraseRole::Groove;
            break;
        }
        const auto suits = [&](const PhraseTraits& traits) {
            return traits.role == role ||
                    (kind == PairKind::LayerOverSource && traits.role == PhraseRole::Beat);
        };
        const auto hasRole = [&](std::optional<double> from) {
            return std::any_of(pairs.sourcePhrases.cbegin(),
                    pairs.sourcePhrases.cend(),
                    [&](const AnalyzedPhrase& phrase) {
                        return suits(phrase.traits) &&
                                (m_isWithShort || !phrase.traits.isShort) &&
                                (!from || phrase.block.endFrame() > *from);
                    });
        };
        if (chosen && !suits(pairs.sourcePhrases[*chosen].traits)) {
            const AnalyzedPhrase& phrase = pairs.sourcePhrases[*chosen];
            const QString name = phraseText(phrase.block, m_sampleRate);
            pairGroup.note = phrase.block.type == PhraseType::Trim
                    ? tr("Your choice, %1, is a trim phrase. Those are not compared.")
                              .arg(name)
                    : role == PhraseRole::Quiet
                    ? tr("Your choice, %1, has kick or bass. This list is for phrases without.")
                              .arg(name)
                    : kind == PairKind::LayerOverSource
                    ? tr("Your choice, %1, is not a groove, drop, intro or outro with drums.")
                              .arg(name)
                    : tr("Your choice, %1, is not a groove or drop with drums.").arg(name);
        } else if (!chosen && !hasRole(std::nullopt)) {
            pairGroup.note = role == PhraseRole::Quiet
                    ? tr("This track has no phrase without kick and bass.")
                    : kind == PairKind::LayerOverSource
                    ? tr("This track has no groove, drop, intro or outro with drums.")
                    : tr("This track has no groove or drop.");
        } else if (!chosen && !hasRole(fromFrame)) {
            pairGroup.note = role == PhraseRole::Quiet
                    ? tr("No phrase without kick and bass is left in this track.")
                    : kind == PairKind::LayerOverSource
                    ? tr("No groove, drop, intro or outro with drums is left in this track.")
                    : tr("No groove or drop is left in this track.");
        } else {
            pairGroup.note = m_targetRange < 100
                    ? tr("No other track has a phrase that qualifies in its first %1 %.")
                              .arg(m_targetRange)
                    : tr("No other track has a phrase that qualifies.");
        }

        SourceGroup group;
        group.hasVectors = isInAtlas;
        QList<float> scores;
        for (const TrackPairs& track : pairs.tracks) {
            PairLimits limits;
            limits.sourceFromFrame = fromFrame;
            limits.withShort = m_isWithShort;
            limits.source = chosen;
            if (m_targetRange < 100 && track.info.endFrame > 0.0) {
                limits.targetUntilFrame = track.info.endFrame * m_targetRange / 100.0;
            }
            const std::optional<BestPair> best = bestPair(
                    track.pairs, kind, pairs.sourcePhrases, track.phrases, limits);
            if (!best) {
                continue;
            }
            const AnalyzedPhrase& source = pairs.sourcePhrases[best->pair.source];
            const AnalyzedPhrase& target = track.phrases[best->pair.target];
            Candidate candidate;
            candidate.track = track.info;
            candidate.source = source.block;
            candidate.intro = target.block;
            candidate.match = BlockMatch{0, 0, best->pair.mert, best->pair.clap};
            candidate.keyRank = best->pair.key;
            candidate.sourceTraits = source.traits;
            candidate.introTraits = target.traits;
            for (const int other : best->alsoFitting) {
                candidate.alsoFitting.append(track.phrases[other].block.startFrame());
            }
            // Not by the ranks: at the top they are all the same.
            const auto position = static_cast<qsizetype>(
                    std::upper_bound(scores.cbegin(),
                            scores.cend(),
                            best->pair.score,
                            std::greater<float>()) -
                    scores.cbegin());
            scores.insert(position, best->pair.score);
            group.candidates.insert(position, candidate);
        }
        m_groups.append(group);
        m_pairGroups.append(pairGroup);
    }
}

void RecommendationModel::buildReferenceGroups() {
    m_referenceSourceId = m_pService->source().trackId.toVariant().toInt();
    std::optional<Relation> relation;
    // In the order of the relations.
    const QList<Candidate>& references = m_pService->references();
    for (const Candidate& candidate : references) {
        if (relation != candidate.reference->relation) {
            relation = candidate.reference->relation;
            SourceGroup group;
            group.hasVectors = true;
            m_groups.append(group);
        }
        m_groups.last().candidates.append(candidate);
    }
}

QList<RecommendationModel::Row> RecommendationModel::buildRows() const {
    QList<Row> rows;
    if (m_tab == RecommendationTab::References) {
        // All of them, the user has chosen them. Only relations with an entry
        // have a heading.
        for (int g = 0; g < m_groups.size(); ++g) {
            QString heading;
            switch (m_groups[g].candidates.first().reference->relation) {
            case Relation::In:
                heading = tr("IN – can follow this track");
                break;
            case Relation::Misc:
                heading = tr("MISC");
                break;
            case Relation::Out:
                heading = tr("OUT – can come before this track");
                break;
            }
            rows.append(Row{RowType::Heading, g, -1, heading, Thumb::None});
            for (int c = 0; c < m_groups[g].candidates.size(); ++c) {
                rows.append(Row{RowType::Candidate, g, c, QString(), Thumb::None});
            }
        }
        return rows;
    }
    const double bpm = sourceBpm();
    const bool isPairs = isPairsTab();
    for (int g = 0; g < m_groups.size(); ++g) {
        const SourceGroup& group = m_groups[g];
        rows.append(Row{RowType::Heading,
                g,
                -1,
                isPairs ? m_pairGroups[g].heading : headingText(group),
                Thumb::None});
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
            const Thumb thumb = m_pService->thumb(candidate);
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
                            ? isPairs ? m_pairGroups[g].note
                                      : tr("No track with an intro or groove to compare.")
                            : tr("No track within the tempo filter."),
                    Thumb::None});
        }
    }
    return rows;
}

void RecommendationModel::rebuild() {
    if (m_isEditing) {
        m_isRebuildPending = true;
        return;
    }
    m_isRebuildPending = false;
    beginResetModel();
    m_keyColorsEnabled = m_pConfig->getValue(
                                 ConfigKey("[Config]", "key_colors_enabled"), 1) != 0;
    m_groups.clear();
    m_pairGroups.clear();
    if (m_tab == RecommendationTab::References) {
        buildReferenceGroups();
    } else if (isPairsTab()) {
        if (m_pService->arePairsUpToDate()) {
            m_sampleRate = m_pService->pairs().sampleRate;
            buildPairGroups();
        }
    } else if (m_pService->isUpToDate()) {
        m_groups = m_pService->recommendations().groups;
        m_sampleRate = m_pService->recommendations().sampleRate;
    }
    m_rows = buildRows();
    endResetModel();
}

void RecommendationModel::updateTempo() {
    if (m_isEditing) {
        m_isRebuildPending = true;
        return;
    }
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

QJsonObject RecommendationModel::thumbContext(int row) const {
    const Candidate* pCandidate = candidate(row);
    if (!pCandidate) {
        return {};
    }
    const Candidate& candidate = *pCandidate;
    const auto phrase = [](const PhraseBlock& block, int index, const PhraseTraits* pTraits) {
        QJsonObject object{
                {QStringLiteral("type"), phraseTypeName(block.type)},
                {QStringLiteral("number"), block.firstNumber + index},
        };
        if (pTraits) {
            object.insert(QStringLiteral("vocals"), pTraits->hasVocals);
            object.insert(QStringLiteral("key"),
                    KeyUtils::keyToString(KeyUtils::keyFromNumericValue(pTraits->keyId()),
                            KeyUtils::KeyNotation::Lancelot));
            object.insert(QStringLiteral("keyFrom"),
                    pTraits->keyOrigin == KeyOrigin::Phrase
                            ? QStringLiteral("phrase")
                            : pTraits->keyOrigin == KeyOrigin::Neighbours
                            ? QStringLiteral("neighbours")
                            : QStringLiteral("uncertain"));
        }
        return object;
    };
    const bool isPairs = isPairsTab();
    QJsonObject context;
    switch (m_tab) {
    case RecommendationTab::OutroIntro:
        context.insert(QStringLiteral("tab"), QStringLiteral("outro-intro"));
        break;
    case RecommendationTab::Blend:
        context.insert(QStringLiteral("tab"), QStringLiteral("blend"));
        break;
    case RecommendationTab::Layer:
        context.insert(QStringLiteral("tab"), QStringLiteral("layer"));
        context.insert(QStringLiteral("onTop"),
                candidate.sourceTraits.role == PhraseRole::Quiet
                        ? QStringLiteral("source")
                        : QStringLiteral("new"));
        break;
    case RecommendationTab::Groove:
        context.insert(QStringLiteral("tab"), QStringLiteral("groove"));
        break;
    case RecommendationTab::References:
        // There are no thumbs.
        return {};
    }
    context.insert(QStringLiteral("chosen"), m_pService->chosenStart().has_value());
    context.insert(QStringLiteral("sourcePhrase"),
            phrase(candidate.source,
                    candidate.match.sourceIndex,
                    isPairs ? &candidate.sourceTraits : nullptr));
    context.insert(QStringLiteral("newPhrase"),
            phrase(candidate.intro,
                    candidate.match.introIndex,
                    isPairs ? &candidate.introTraits : nullptr));
    if (m_tab != RecommendationTab::Layer) {
        context.insert(QStringLiteral("mert"), candidate.match.mert);
        context.insert(QStringLiteral("clap"), candidate.match.clap);
    }
    if (candidate.keyRank) {
        context.insert(QStringLiteral("keyFit"), *candidate.keyRank);
    }
    // Below its heading, as it was shown.
    int position = 0;
    int count = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].type == RowType::Candidate && m_rows[i].group == m_rows[row].group) {
            ++count;
            position += i <= row ? 1 : 0;
        }
    }
    context.insert(QStringLiteral("position"), position);
    context.insert(QStringLiteral("listLength"), count);

    const auto& source = m_pService->source();
    QJsonObject tempo{
            {QStringLiteral("source"), source.fileBpm},
            {QStringLiteral("sourceRunning"), source.currentBpm},
            {QStringLiteral("new"), candidate.track.bpm},
    };
    if (const auto deviation = tempoDeviationPercent(candidate.track.bpm, sourceBpm())) {
        tempo.insert(QStringLiteral("deviationPercent"), *deviation);
    }
    context.insert(QStringLiteral("bpm"), tempo);

    QJsonObject filters{
            {QStringLiteral("tempo"),
                    m_tempoMode == TempoFilterMode::Both ? QStringLiteral("both")
                            : m_tempoMode == TempoFilterMode::FasterOnly
                            ? QStringLiteral("faster")
                            : QStringLiteral("slower")},
            {QStringLiteral("tempoPercent"), m_tempoLimit},
            {QStringLiteral("originalTempo"), m_useFileBpm},
    };
    if (isPairs) {
        filters.insert(QStringLiteral("untilPercent"), m_targetRange);
        filters.insert(QStringLiteral("only16Beats"), !m_isWithShort);
        filters.insert(QStringLiteral("live"), m_isLive);
    }
    context.insert(QStringLiteral("filters"), filters);
    return context;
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
    return CandidateKey{m_tab,
            m_rows[row].group,
            pCandidate->source.startFrame(),
            pCandidate->track.trackId,
            pCandidate->intro.startFrame(),
            pCandidate->reference ? std::optional<Relation>(pCandidate->reference->relation)
                                  : std::nullopt};
}

int RecommendationModel::findRow(const CandidateKey& wanted) const {
    if (wanted.tab != m_tab) {
        return -1;
    }
    if (m_tab == RecommendationTab::References) {
        // The same track may have moved to another heading.
        int found = -1;
        for (int row = 0; row < m_rows.size(); ++row) {
            const Candidate* pCandidate = candidate(row);
            if (pCandidate && pCandidate->track.trackId == wanted.trackId) {
                if (pCandidate->reference->relation == wanted.relation) {
                    return row;
                }
                found = row;
            }
        }
        return found;
    }
    if (isPairsTab()) {
        // One row per track, whichever pair is the best by now.
        for (int row = 0; row < m_rows.size(); ++row) {
            const Candidate* pCandidate = candidate(row);
            if (pCandidate && m_rows[row].group == wanted.group &&
                    pCandidate->track.trackId == wanted.trackId) {
                return row;
            }
        }
        return -1;
    }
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
    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    if (index.column() == ColumnReferenceNote && m_tab == RecommendationTab::References) {
        flags |= Qt::ItemIsEditable;
    }
    return flags;
}

bool RecommendationModel::setData(
        const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::EditRole || !flags(index).testFlag(Qt::ItemIsEditable)) {
        return false;
    }
    // A copy: storing it changes the rows.
    const Reference reference = *candidate(index.row())->reference;
    const QString text = value.toString().trimmed();
    if (text == reference.text) {
        return true;
    }
    QSet<Relation> shown;
    for (const SourceGroup& group : std::as_const(m_groups)) {
        for (const Candidate& candidate : group.candidates) {
            if (candidate.track.trackId == reference.trackId) {
                shown.insert(candidate.reference->relation);
            }
        }
    }
    return m_pService->setReferenceText(m_referenceSourceId, reference, shown, text);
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
        case ColumnSession:
            return QStringLiteral("✓");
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
        case ColumnSource:
            return tr("From");
        case ColumnKeyFit:
            return tr("Key fit");
        case ColumnVocals:
            return tr("Voc");
        case ColumnMert:
            return QStringLiteral("MERT");
        case ColumnClap:
            return QStringLiteral("CLAP");
        case ColumnBlocks:
            return tr("Preview");
        case ColumnThumb:
            return QString();
        case ColumnReferenceNote:
            return tr("Reference Note");
        }
    } else if (role == Qt::ToolTipRole) {
        switch (section) {
        case ColumnSession:
            return tr("Played since Mixxx was started");
        case ColumnDeviation:
            return tr("Tempo of the track relative to the source track");
        case ColumnSource:
            return tr("The phrase of the source track that suits best");
        case ColumnKeyFit:
            return tr("How well the keys of the two phrases go together: 98 % is "
                      "better than 98 % of all pairs.\n"
                      "P: both phrases have a clear key\n"
                      "N: taken from the neighbouring phrases for at least one\n"
                      "?: uncertain, there is no clear key nearby either");
        case ColumnVocals:
            return tr("V+V: there are vocals in both phrases");
        case ColumnMert:
        case ColumnClap:
            if (m_tab != RecommendationTab::OutroIntro) {
                return tr("How alike the timbre of the two phrases is: 98 % is "
                          "more alike than 98 % of all pairs. Sorted by MERT.");
            }
            return tr("How well the sound matches: 98 % is better than 98 % of "
                      "all outro/intro pairs in the library.");
        case ColumnBlocks:
            return tr("The sections of the track. Click one to hear it in the "
                      "headphones, click it again to stop.");
        case ColumnThumb:
            return tr("Thumbs up or down for exactly this transition");
        case ColumnReferenceNote:
            return tr("Your own note about the two tracks. Double-click it to "
                      "edit it.");
        }
    }
    return QVariant();
}

QString RecommendationModel::pairToolTip(const Candidate& candidate) const {
    const auto keyText = [this](const PhraseTraits& traits) {
        if (!traits.hasKey()) {
            return tr("unknown");
        }
        const QString key = KeyUtils::keyToString(
                KeyUtils::keyFromNumericValue(traits.keyId()));
        switch (traits.keyOrigin) {
        case KeyOrigin::Phrase:
            return tr("%1 (from the phrase)").arg(key);
        case KeyOrigin::Neighbours:
            return tr("%1 (from the neighbouring phrases)").arg(key);
        case KeyOrigin::Uncertain:
            break;
        }
        return tr("%1 (uncertain)").arg(key);
    };
    QString text = tr("Your track: %1, key %2\nNew track: %3, key %4")
                           .arg(phraseText(candidate.source, m_sampleRate),
                                   keyText(candidate.sourceTraits),
                                   phraseText(candidate.intro, candidate.track.sampleRate),
                                   keyText(candidate.introTraits));
    if (candidate.track.bpm > 0.0) {
        text += QChar('\n') + tr("%1 BPM").arg(candidate.track.bpm, 0, 'f', 1);
    }
    if (candidate.sourceTraits.hasVocals && candidate.introTraits.hasVocals) {
        text += QChar('\n') + tr("Vocals in both phrases");
    }
    if (!candidate.alsoFitting.isEmpty()) {
        text += QChar('\n') +
                tr("%n other phrase(s) of the new track fit, too",
                        nullptr,
                        static_cast<int>(candidate.alsoFitting.size()));
    }
    return text;
}

QString RecommendationModel::toolTip(
        const SourceGroup& group, const Candidate& candidate) const {
    if (candidate.reference) {
        return candidate.reference->text;
    }
    if (isPairsTab()) {
        return pairToolTip(candidate);
    }
    const QString pair = QStringLiteral("%1 %2 → %3 %4")
                                 .arg(phraseTypeName(group.block.type))
                                 .arg(group.block.firstNumber + candidate.match.sourceIndex)
                                 .arg(phraseTypeName(candidate.intro.type))
                                 .arg(candidate.intro.firstNumber + candidate.match.introIndex);
    const QString text = tr("Best match: %1\nLoads at %2")
                                 .arg(pair,
                                         formatPosition(candidate.intro.startFrame(),
                                                 candidate.track.sampleRate));
    return candidate.intro.type == PhraseType::Intro
            ? text
            : tr("No intro in this track, matching its first groove.") +
                    QChar('\n') + text;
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
        case ColumnSource:
            return phraseText(candidate.source, m_sampleRate);
        case ColumnKeyFit: {
            if (!candidate.keyRank) {
                return QStringLiteral("?");
            }
            QString text = formatRank(*candidate.keyRank);
            switch (keyOrigin(candidate)) {
            case KeyOrigin::Phrase:
                text += QStringLiteral(" P");
                break;
            case KeyOrigin::Neighbours:
                text += QStringLiteral(" N");
                break;
            case KeyOrigin::Uncertain:
                text += QStringLiteral(" ?");
                break;
            }
            return text;
        }
        case ColumnVocals:
            return candidate.sourceTraits.hasVocals && candidate.introTraits.hasVocals
                    ? QStringLiteral("V+V")
                    : QString();
        case ColumnMert:
            return formatRank(candidate.match.mert);
        case ColumnClap:
            return formatRank(candidate.match.clap);
        case ColumnReferenceNote:
            return candidate.reference ? candidate.reference->text : QString();
        }
        return QVariant();
    case Qt::EditRole:
        return index.column() == ColumnReferenceNote && candidate.reference
                ? QVariant(candidate.reference->text)
                : QVariant();
    case Qt::DecorationRole:
        if (index.column() == ColumnSession &&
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
        if (index.column() == ColumnVocals) {
            return QBrush(kFallbackColor);
        }
        if (index.column() == ColumnKeyFit) {
            const KeyOrigin origin = keyOrigin(candidate);
            if (!candidate.keyRank || origin == KeyOrigin::Uncertain) {
                return QBrush(kFallbackColor);
            }
            if (origin == KeyOrigin::Phrase && *candidate.keyRank >= kStrongRank) {
                return QBrush(kStrongColor);
            }
        }
        return QVariant();
    case Qt::TextAlignmentRole:
        switch (index.column()) {
        case ColumnBpm:
        case ColumnDeviation:
        case ColumnKeyFit:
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
