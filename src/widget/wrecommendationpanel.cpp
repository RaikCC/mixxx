#include "widget/wrecommendationpanel.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QTabBar>
#include <QVBoxLayout>

#include "library/coverartcache.h"
#include "library/library_prefs.h"
#include "library/recommendations/phrasepreview.h"
#include "library/recommendations/recommendationmodel.h"
#include "moc_wrecommendationpanel.cpp"
#include "preferences/dialog/dlgpreflibrary.h"
#include "util/dnd.h"
#include "waveform/phrasesettings.h"
#include "widget/wrecommendationtableview.h"

using namespace mixxx::recommendations;

namespace {

const ConfigKey kTempoModeKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsTempoMode"));
const ConfigKey kTempoLimitKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsTempoPercent"));
const ConfigKey kFileTempoKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsOriginalTempo"));
const ConfigKey kColumnsKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsColumnWidths"));

constexpr double kDefaultTempoLimit = 6.0;

constexpr int kDefaultWidths[RecommendationModel::NumColumns] = {
        32, 150, 110, 46, 48, 56, 48, 48, 200, 48};

constexpr int kCoverSize = 28;

} // anonymous namespace

/// The cover of the source track in the header.
class WRecommendationCover : public QWidget {
  public:
    explicit WRecommendationCover(QWidget* pParent)
            : QWidget(pParent) {
        setFixedSize(kCoverSize, kCoverSize);
        if (auto* pCache = CoverArtCache::instance()) {
            connect(pCache,
                    &CoverArtCache::coverFound,
                    this,
                    [this](const QObject* pRequester,
                            const CoverInfo& coverInfo,
                            const QPixmap& pixmap) {
                        if (pRequester == this &&
                                coverInfo.cacheKey() == m_cover.cacheKey()) {
                            m_pixmap = pixmap;
                            update();
                        }
                    });
        }
    }

    void setCover(const CoverInfo& cover) {
        if (cover == m_cover) {
            return;
        }
        m_cover = cover;
        m_pixmap = QPixmap();
        if (cover.hasImage() && CoverArtCache::instance()) {
            const int width = static_cast<int>(kCoverSize * devicePixelRatioF());
            m_pixmap = CoverArtCache::getCachedCover(cover, width);
            if (m_pixmap.isNull()) {
                CoverArtCache::requestUncachedCover(this, cover, width);
            }
        }
        update();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        if (!m_pixmap.isNull()) {
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            const QSize size = m_pixmap.size().scaled(this->size(), Qt::KeepAspectRatio);
            painter.drawPixmap(QRect(QPoint((width() - size.width()) / 2,
                                             (height() - size.height()) / 2),
                                       size),
                    m_pixmap);
        } else if (m_cover.color) {
            painter.fillRect(rect(), mixxx::RgbColor::toQColor(m_cover.color));
        }
    }

  private:
    CoverInfo m_cover;
    QPixmap m_pixmap;
};

WRecommendationPanel::WRecommendationPanel(QWidget* pParent,
        UserSettingsPointer pConfig,
        RecommendationService* pService)
        : QWidget(pParent),
          WBaseWidget(this),
          m_pConfig(pConfig),
          m_pService(pService),
          m_pModel(new RecommendationModel(pService, pConfig, this)) {
    // Backgrounds and borders of the skin's style sheet.
    setAttribute(Qt::WA_StyledBackground);

    auto* pTabs = new QTabBar(this);
    pTabs->setObjectName(QStringLiteral("RecommendationTabs"));
    pTabs->setDrawBase(false);
    pTabs->setExpanding(false);
    // The dial goes from the track table straight to the list.
    pTabs->setFocusPolicy(Qt::NoFocus);
    pTabs->addTab(tr("Outro → Intro"));

    auto* pHeader = new QFrame(this);
    pHeader->setObjectName(QStringLiteral("RecommendationHeader"));

    m_pDeckLabel = new QLabel(pHeader);
    m_pDeckLabel->setObjectName(QStringLiteral("RecommendationDeck"));
    m_pCover = new WRecommendationCover(pHeader);
    m_pTrackLabel = new QLabel(pHeader);
    m_pTrackLabel->setObjectName(QStringLiteral("RecommendationTrack"));
    // Elided, so it must not ask for the width of the whole text.
    m_pTrackLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_pTrackLabel->setTextFormat(Qt::PlainText);

    m_pTempoMode = new QComboBox(pHeader);
    m_pTempoMode->addItem(QStringLiteral("±"), static_cast<int>(TempoFilterMode::Both));
    m_pTempoMode->addItem(QStringLiteral("+"), static_cast<int>(TempoFilterMode::FasterOnly));
    m_pTempoMode->addItem(QStringLiteral("−"), static_cast<int>(TempoFilterMode::SlowerOnly));
    m_pTempoMode->setFocusPolicy(Qt::NoFocus);
    m_pTempoMode->setToolTip(
            tr("Tempo filter: slower and faster tracks, only faster ones, or "
               "only slower ones"));

    m_pTempoLimit = new QDoubleSpinBox(pHeader);
    m_pTempoLimit->setRange(0.0, 100.0);
    m_pTempoLimit->setDecimals(1);
    m_pTempoLimit->setSingleStep(0.5);
    m_pTempoLimit->setSuffix(QStringLiteral(" %"));
    m_pTempoLimit->setKeyboardTracking(false);
    // The wheel and the keyboard change it, too; the row is short of space.
    m_pTempoLimit->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_pTempoLimit->setAlignment(Qt::AlignRight);
    m_pTempoLimit->setFocusPolicy(Qt::ClickFocus);
    m_pTempoLimit->setToolTip(tr("Tempo filter: the largest deviation"));

    m_pTempoReference = new QComboBox(pHeader);
    m_pTempoReference->addItem(tr("Running"), false);
    m_pTempoReference->addItem(tr("Original"), true);
    m_pTempoReference->setFocusPolicy(Qt::NoFocus);
    m_pTempoReference->setToolTip(
            tr("What the deviation refers to: the tempo the deck runs at now, "
               "or the original tempo of its track"));

    auto* pHeaderLayout = new QHBoxLayout(pHeader);
    pHeaderLayout->setContentsMargins(6, 3, 6, 3);
    pHeaderLayout->setSpacing(6);
    pHeaderLayout->addWidget(m_pDeckLabel, 0, Qt::AlignVCenter);
    pHeaderLayout->addWidget(m_pCover);
    pHeaderLayout->addWidget(m_pTrackLabel, 1);
    pHeaderLayout->addWidget(m_pTempoMode);
    pHeaderLayout->addWidget(m_pTempoLimit);
    pHeaderLayout->addWidget(m_pTempoReference);

    m_pTable = new WRecommendationTableView(this, m_pModel, m_pService->preview());

    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);
    pLayout->addWidget(pTabs);
    pLayout->addWidget(pHeader);
    pLayout->addWidget(m_pTable, 1);

    m_pTempoMode->setCurrentIndex(std::max(0,
            m_pTempoMode->findData(m_pConfig->getValue(
                    kTempoModeKey, static_cast<int>(TempoFilterMode::Both)))));
    m_pTempoLimit->setValue(m_pConfig->getValue(kTempoLimitKey, kDefaultTempoLimit));
    m_pTempoReference->setCurrentIndex(m_pConfig->getValue(kFileTempoKey, false) ? 1 : 0);
    slotFilterChanged();
    connect(m_pTempoMode,
            &QComboBox::currentIndexChanged,
            this,
            &WRecommendationPanel::slotFilterChanged);
    connect(m_pTempoLimit,
            &QDoubleSpinBox::valueChanged,
            this,
            &WRecommendationPanel::slotFilterChanged);
    connect(m_pTempoReference,
            &QComboBox::currentIndexChanged,
            this,
            &WRecommendationPanel::slotFilterChanged);

    restoreColumns();
    connect(m_pTable->horizontalHeader(),
            &QHeaderView::sectionResized,
            this,
            [this](int column) {
                if (column != RecommendationModel::ColumnBlocks) {
                    m_pTable->fitBlocksColumn();
                }
                saveColumns();
            });

    connect(m_pTable,
            &WRecommendationTableView::candidateActivated,
            this,
            &WRecommendationPanel::activate);
    connect(m_pTable,
            &WRecommendationTableView::thumbClicked,
            this,
            [this](int row, Thumb thumb) {
                const Candidate* pCandidate = m_pModel->candidate(row);
                if (pCandidate) {
                    // Copies: setting the thumb rebuilds the rows.
                    const SourceGroup group = *m_pModel->sourceGroup(row);
                    const Candidate candidate = *pCandidate;
                    m_pService->setThumb(group, candidate, thumb);
                }
            });
    connect(m_pTable,
            &WRecommendationTableView::blockClicked,
            this,
            &WRecommendationPanel::togglePreview);
    // The stop button must not vanish while something plays.
    connect(m_pModel, &QAbstractItemModel::modelReset, this, [this]() {
        PhrasePreview* pPreview = m_pService->preview();
        if (!pPreview->isActive()) {
            return;
        }
        for (int row = 0; row < m_pModel->rowCount(); ++row) {
            const Candidate* pCandidate = m_pModel->candidate(row);
            if (pCandidate &&
                    TrackId(QVariant(pCandidate->track.trackId)) == pPreview->trackId()) {
                return;
            }
        }
        pPreview->stop();
    });
    connect(m_pTable,
            &WRecommendationTableView::candidateDragged,
            this,
            [this](int row) { m_pService->setDragged(m_pModel->candidate(row)); });

    connect(m_pService,
            &RecommendationService::sourceChanged,
            this,
            &WRecommendationPanel::updateSource);
    connect(m_pService,
            &RecommendationService::currentBpmChanged,
            this,
            &WRecommendationPanel::updateSource);
    connect(m_pService,
            &RecommendationService::recommendationsChanged,
            this,
            &WRecommendationPanel::updateMessage);
    updateSource();

    m_pShowControl = make_parented<ControlProxy>(QStringLiteral("[Skin]"),
            QStringLiteral("show_recommendations"),
            this,
            ControlFlag::AllowMissingOrInvalid);
    m_pShowControl->connectValueChanged(this, &WRecommendationPanel::slotShowChanged);
    setVisible(m_pShowControl->toBool());
}

WRecommendationPanel::~WRecommendationPanel() {
    emit closing();
    m_pService->setActive(false);
}

void WRecommendationPanel::slotShowChanged(double value) {
    const bool show = value > 0.0;
    if (!show && isAncestorOf(QApplication::focusWidget())) {
        // Before hiding: Qt would pass the focus on to some other widget.
        emit setLibraryFocus(FocusWidget::Sidebar);
    }
    setVisible(show);
}

void WRecommendationPanel::showEvent(QShowEvent* pEvent) {
    QWidget::showEvent(pEvent);
    m_pService->setActive(true);
    updateSource();
}

void WRecommendationPanel::hideEvent(QHideEvent* pEvent) {
    QWidget::hideEvent(pEvent);
    m_pService->setActive(false);
}

void WRecommendationPanel::resizeEvent(QResizeEvent* pEvent) {
    QWidget::resizeEvent(pEvent);
    updateSource();
}

bool WRecommendationPanel::event(QEvent* pEvent) {
    if (pEvent->type() == QEvent::ToolTip) {
        updateTooltip();
    }
    return QWidget::event(pEvent);
}

QWidget* WRecommendationPanel::listWidget() const {
    return m_pTable;
}

bool WRecommendationPanel::listHasFocus() const {
    return m_pTable->hasFocus();
}

void WRecommendationPanel::focusList() {
    m_pTable->setFocus();
}

void WRecommendationPanel::moveSelection(int delta) {
    m_pTable->moveSelection(delta);
}

#ifdef __STEM__
void WRecommendationPanel::loadSelectedTrackToGroup(const QString& group,
        mixxx::StemChannelSelection stemMask,
        bool play) {
#else
void WRecommendationPanel::loadSelectedTrackToGroup(const QString& group, bool play) {
#endif
    const Candidate* pCandidate = m_pModel->candidate(m_pTable->selectedRow());
    if (!pCandidate || !DragAndDropHelper::allowLoadToPlayer(group, m_pConfig)) {
        return;
    }
    const Candidate candidate = *pCandidate;
#ifdef __STEM__
    m_pService->load(candidate, group, stemMask, play);
#else
    m_pService->load(candidate, group, play);
#endif
}

void WRecommendationPanel::activateSelected() {
    activate(m_pTable->selectedRow());
}

void WRecommendationPanel::activate(int row) {
    const Candidate* pCandidate = m_pModel->candidate(row);
    // The action of a double click is a setting of the library. The Auto DJ
    // queue knows nothing of intros, so here it is loading or nothing.
    const auto action = static_cast<DlgPrefLibrary::TrackDoubleClickAction>(
            m_pConfig->getValue(mixxx::library::prefs::kTrackDoubleClickActionConfigKey,
                    static_cast<int>(DlgPrefLibrary::TrackDoubleClickAction::LoadToDeck)));
    if (!pCandidate || action != DlgPrefLibrary::TrackDoubleClickAction::LoadToDeck) {
        return;
    }
    const Candidate candidate = *pCandidate;
#ifdef __STEM__
    m_pService->load(candidate, QString(), mixxx::StemChannelSelection(), false);
#else
    m_pService->load(candidate, QString(), false);
#endif
}

void WRecommendationPanel::slotFilterChanged() {
    const int mode = m_pTempoMode->currentData().toInt();
    const bool useFileBpm = m_pTempoReference->currentData().toBool();
    m_pConfig->setValue(kTempoModeKey, mode);
    m_pConfig->setValue(kTempoLimitKey, m_pTempoLimit->value());
    m_pConfig->setValue(kFileTempoKey, useFileBpm);
    m_pModel->setTempoFilter(
            static_cast<TempoFilterMode>(mode), m_pTempoLimit->value(), useFileBpm);
    // It shows the tempo the list is compared with.
    updateSource();
}

void WRecommendationPanel::togglePreview(int row, int block) {
    const Candidate* pCandidate = m_pModel->candidate(row);
    if (!pCandidate || block < 0 || block >= pCandidate->track.blocks.size()) {
        return;
    }
    const TrackId trackId(QVariant(pCandidate->track.trackId));
    const PhraseSpan span = pCandidate->track.blocks[block];
    PhrasePreview* pPreview = m_pService->preview();
    if (pPreview->isActive(trackId, span.startFrame)) {
        pPreview->stop();
    } else {
        pPreview->start(trackId, span.startFrame, span.endFrame);
    }
}

void WRecommendationPanel::updateSource() {
    const auto& source = m_pService->source();
    m_pCover->setCover(source.cover);
    m_pCover->setVisible(source.deck > 0);
    m_pDeckLabel->setVisible(source.deck > 0);
    if (source.deck == 0) {
        m_pTrackLabel->setText(QString());
        m_pTrackLabel->setToolTip(QString());
    } else {
        m_pDeckLabel->setText(tr("DECK %1").arg(source.deck));
        const QString text = QStringLiteral("%1 – %2  ·  %3 BPM")
                                     .arg(source.artist,
                                             source.title,
                                             QString::number(m_pModel->sourceBpm(), 'f', 1));
        m_pTrackLabel->setText(m_pTrackLabel->fontMetrics().elidedText(
                text, Qt::ElideMiddle, m_pTrackLabel->width()));
        m_pTrackLabel->setToolTip(text);
    }
    updateMessage();
}

void WRecommendationPanel::updateMessage() {
    const auto& recommendations = m_pService->recommendations();
    QString message;
    switch (recommendations.atlasStatus) {
    case PhraseAtlas::Status::FileMissing:
        message = tr("The phrase atlas is missing:\n%1\n\n"
                     "Its location is set in Preferences > Phrases.")
                          .arg(recommendations.atlasPath);
        break;
    case PhraseAtlas::Status::Unreadable:
        message = tr("The phrase atlas cannot be read:\n%1")
                          .arg(recommendations.atlasPath);
        break;
    default:
        if (m_pService->source().deck == 0) {
            message = tr("Load a track to a deck to get recommendations.");
        } else if (m_pService->isUpToDate()) {
            message = tr("This track has neither an outro nor a groove phrase.");
        }
    }
    m_pTable->setMessage(message);
}

void WRecommendationPanel::setTrackTableFont(const QFont& font) {
    m_pTable->setFont(font);
}

void WRecommendationPanel::setTrackTableRowHeight(int rowHeight) {
    m_pTable->verticalHeader()->setMinimumSectionSize(
            std::min(rowHeight, m_pTable->verticalHeader()->minimumSectionSize()));
    m_pTable->verticalHeader()->setDefaultSectionSize(
            std::max(rowHeight, QFontMetrics(m_pTable->font()).height()));
}

void WRecommendationPanel::restoreColumns() {
    QStringList stored =
            m_pConfig->getValueString(kColumnsKey).split(QLatin1Char(','));
    if (stored.size() == RecommendationModel::NumColumns - 1) {
        // From before there was a blocks column.
        stored.insert(RecommendationModel::ColumnBlocks, QStringLiteral("0"));
    }
    for (int column = 0; column < RecommendationModel::NumColumns; ++column) {
        int width = kDefaultWidths[column];
        if (stored.size() == RecommendationModel::NumColumns) {
            const int storedWidth = stored[column].toInt();
            if (storedWidth > 0) {
                width = storedWidth;
            }
        }
        m_pTable->setColumnWidth(column, width);
    }
    m_pTable->fitBlocksColumn();
}

void WRecommendationPanel::saveColumns() {
    QStringList widths;
    for (int column = 0; column < RecommendationModel::NumColumns; ++column) {
        widths.append(QString::number(m_pTable->columnWidth(column)));
    }
    m_pConfig->setValue(kColumnsKey, widths.join(QLatin1Char(',')));
}
