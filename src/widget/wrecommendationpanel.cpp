#include "widget/wrecommendationpanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QSpinBox>
#include <QTabBar>
#include <QToolButton>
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

const ConfigKey kTabKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsTab"));
const ConfigKey kLiveKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsLive"));

const ConfigKey kTargetRangeKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsTargetPercent"));

const ConfigKey kOnlyLongKey(
        PhraseSettings::kGroup, QStringLiteral("RecommendationsOnlyLong"));

constexpr int kDefaultTargetRange = 30;
constexpr double kDefaultTempoLimit = 6.0;

constexpr int kDefaultWidths[RecommendationModel::NumColumns] = {
        32, 24, 150, 110, 46, 48, 56, 124, 60, 36, 48, 48, 200, 48, 200};

constexpr int kCoverSize = 28;

/// Any percentage can be typed in, but the steps go from one ten to the next.
class PercentBox : public QSpinBox {
  public:
    using QSpinBox::QSpinBox;

    void stepBy(int steps) override {
        const int tens = steps > 0 ? value() / 10 : (value() + 9) / 10;
        const int next = (tens + steps) * 10;
        // Typed in below 10: there is no lower step.
        setValue(steps > 0 ? next : std::max(next, std::min(value(), 10)));
    }
};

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

    m_pTabs = new QTabBar(this);
    m_pTabs->setObjectName(QStringLiteral("RecommendationTabs"));
    m_pTabs->setDrawBase(false);
    m_pTabs->setExpanding(false);
    // The dial goes from the track table straight to the list.
    m_pTabs->setFocusPolicy(Qt::NoFocus);
    // In the order of RecommendationTab.
    m_pTabs->addTab(tr("Outro → Intro"));
    m_pTabs->addTab(tr("Blend"));
    m_pTabs->setTabToolTip(1,
            tr("Two phrases without kick and bass at the same time, sorted by "
               "how alike their timbre is"));
    m_pTabs->addTab(tr("Layer"));
    m_pTabs->setTabToolTip(2,
            tr("A phrase without kick and bass over a groove, drop, intro or "
               "outro with drums, sorted by how well the keys go together"));
    m_pTabs->addTab(tr("Groove"));
    m_pTabs->setTabToolTip(3,
            tr("Two grooves or drops at the same time, sorted by how alike "
               "their timbre is"));
    m_pTabs->addTab(tr("References"));
    m_pTabs->setTabToolTip(4,
            tr("The tracks you have connected with this one, by an ETA note "
               "that refers to the other track or by reference hotcues"));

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

    m_pLive = new QCheckBox(tr("Live"), pHeader);
    m_pLive->setFocusPolicy(Qt::NoFocus);
    m_pLive->setToolTip(
            tr("Only the phrase that is playing and those to come. Otherwise "
               "all phrases of the track count."));

    m_pOnlyLong = new QCheckBox(QStringLiteral("≥ 16"), pHeader);
    m_pOnlyLong->setFocusPolicy(Qt::NoFocus);
    m_pOnlyLong->setToolTip(
            tr("Only phrases of at least 16 beats, in both tracks. A phrase you "
               "have chosen yourself always counts."));

    m_pTargetRange = new PercentBox(pHeader);
    m_pTargetRange->setRange(1, 100);
    m_pTargetRange->setSuffix(QStringLiteral(" %"));
    m_pTargetRange->setKeyboardTracking(false);
    m_pTargetRange->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_pTargetRange->setAlignment(Qt::AlignRight);
    m_pTargetRange->setFocusPolicy(Qt::ClickFocus);
    m_pTargetRange->setToolTip(
            tr("How far into the new track to look for matches: only phrases "
               "that start within this part of the track, counted from its "
               "beginning. 100 % is the whole track."));
    const auto addStepButton = [&](const QString& text, int steps) {
        auto* pButton = new QToolButton(pHeader);
        pButton->setText(text);
        pButton->setFocusPolicy(Qt::NoFocus);
        pButton->setAutoRepeat(true);
        pButton->setToolTip(m_pTargetRange->toolTip());
        connect(pButton, &QToolButton::clicked, this, [this, steps]() {
            // What has been typed in, but not confirmed yet, counts.
            m_pTargetRange->interpretText();
            m_pTargetRange->stepBy(steps);
        });
        return pButton;
    };
    m_pTargetRangeDown = addStepButton(QStringLiteral("−"), -1);
    m_pTargetRangeUp = addStepButton(QStringLiteral("+"), 1);

    auto* pHeaderLayout = new QHBoxLayout(pHeader);
    pHeaderLayout->setContentsMargins(6, 3, 6, 3);
    pHeaderLayout->setSpacing(6);
    pHeaderLayout->addWidget(m_pDeckLabel, 0, Qt::AlignVCenter);
    pHeaderLayout->addWidget(m_pCover);
    pHeaderLayout->addWidget(m_pTrackLabel, 1);
    pHeaderLayout->addWidget(m_pLive);
    pHeaderLayout->addWidget(m_pOnlyLong);
    // They belong together.
    auto* pRangeLayout = new QHBoxLayout();
    pRangeLayout->setSpacing(1);
    pRangeLayout->addWidget(m_pTargetRangeDown);
    pRangeLayout->addWidget(m_pTargetRange);
    pRangeLayout->addWidget(m_pTargetRangeUp);
    pHeaderLayout->addLayout(pRangeLayout);
    pHeaderLayout->addWidget(m_pTempoMode);
    pHeaderLayout->addWidget(m_pTempoLimit);
    pHeaderLayout->addWidget(m_pTempoReference);

    m_pTable = new WRecommendationTableView(this, m_pModel, m_pService->preview());

    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);
    pLayout->addWidget(m_pTabs);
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
            [this](int column, int, int newSize) {
                // 0: it is being hidden.
                if (newSize > 0) {
                    m_columnWidths[column] = newSize;
                }
                if (column != m_pModel->stretchedColumn()) {
                    m_pTable->fitStretchedColumn();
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
                    // A copy: setting the thumb rebuilds the rows.
                    const Candidate candidate = *pCandidate;
                    m_pService->setThumb(candidate, thumb, m_pModel->thumbContext(row));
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
    connect(m_pService,
            &RecommendationService::pairsChanged,
            this,
            &WRecommendationPanel::updateMessage);
    connect(m_pService,
            &RecommendationService::referencesChanged,
            this,
            &WRecommendationPanel::updateReferencesTitle);

    m_pLive->setChecked(m_pConfig->getValue(kLiveKey, false));
    m_pModel->setLive(m_pLive->isChecked());
    connect(m_pLive, &QCheckBox::toggled, this, [this](bool checked) {
        m_pConfig->setValue(kLiveKey, checked);
        m_pModel->setLive(checked);
    });
    m_pOnlyLong->setChecked(m_pConfig->getValue(kOnlyLongKey, true));
    m_pModel->setWithShort(!m_pOnlyLong->isChecked());
    connect(m_pOnlyLong, &QCheckBox::toggled, this, [this](bool checked) {
        m_pConfig->setValue(kOnlyLongKey, checked);
        m_pModel->setWithShort(!checked);
    });
    m_pTargetRange->setValue(m_pConfig->getValue(kTargetRangeKey, kDefaultTargetRange));
    m_pModel->setTargetRange(m_pTargetRange->value());
    connect(m_pTargetRange, &QSpinBox::valueChanged, this, [this](int percent) {
        m_pConfig->setValue(kTargetRangeKey, percent);
        m_pModel->setTargetRange(percent);
    });
    // After the table, which selects the same candidate again after a reset.
    connect(m_pModel,
            &QAbstractItemModel::modelReset,
            this,
            &WRecommendationPanel::updateSelected);
    connect(m_pTable->selectionModel(),
            &QItemSelectionModel::selectionChanged,
            this,
            &WRecommendationPanel::updateSelected);
    const int tab = m_pConfig->getValue(kTabKey, 0);
    m_pTabs->setCurrentIndex(tab >= 0 && tab < kNumRecommendationTabs ? tab : 0);
    slotTabChanged(m_pTabs->currentIndex());
    connect(m_pTabs,
            &QTabBar::currentChanged,
            this,
            &WRecommendationPanel::slotTabChanged);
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
    m_pService->setSelected(nullptr);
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
    updateSelected();
}

void WRecommendationPanel::hideEvent(QHideEvent* pEvent) {
    QWidget::hideEvent(pEvent);
    m_pService->setActive(false);
    m_pService->setSelected(nullptr);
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

void WRecommendationPanel::slotTabChanged(int index) {
    const auto tab = static_cast<RecommendationTab>(index);
    m_pTable->finishEditing();
    m_pConfig->setValue(kTabKey, index);
    const bool isPairs = tab == RecommendationTab::Blend ||
            tab == RecommendationTab::Layer || tab == RecommendationTab::Groove;
    for (QWidget* pWidget : std::initializer_list<QWidget*>{m_pLive,
                 m_pOnlyLong,
                 m_pTargetRangeDown,
                 m_pTargetRange,
                 m_pTargetRangeUp}) {
        pWidget->setVisible(isPairs);
    }
    // The user has chosen these tracks, whatever their tempo.
    m_pTempoMode->setVisible(tab != RecommendationTab::References);
    m_pTempoLimit->setVisible(tab != RecommendationTab::References);
    // The stop button goes with the rows.
    m_pService->preview()->stop();
    m_pService->setReferencesShown(tab == RecommendationTab::References);
    m_pModel->setTab(tab);
    for (int column = 0; column < RecommendationModel::NumColumns; ++column) {
        m_pTable->setColumnHidden(column, !m_pModel->isColumnUsed(column));
    }
    m_pTable->fitStretchedColumn();
    m_pService->setPairsWanted(isPairs);
    updateMessage();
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
    // A chosen phrase counts even if it is over.
    m_pLive->setEnabled(!m_pService->chosenStart());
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

void WRecommendationPanel::updateSelected() {
    m_pService->setSelected(
            isVisible() ? m_pModel->candidate(m_pTable->selectedRow()) : nullptr);
}

void WRecommendationPanel::updateReferencesTitle() {
    const std::optional<int> count = m_pService->numReferences();
    m_pTabs->setTabText(static_cast<int>(RecommendationTab::References),
            count ? tr("References (%1)").arg(*count) : tr("References"));
}

void WRecommendationPanel::updateMessage() {
    if (m_pModel->tab() == RecommendationTab::References) {
        // The atlas has no part in it.
        m_pTable->setMessage(m_pService->source().deck == 0
                        ? tr("Load a track to a deck to see its references.")
                        : tr("No references yet. An ETA note that refers to "
                             "another track makes one, and so do reference "
                             "hotcues."));
        return;
    }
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
        } else if (m_pModel->tab() != RecommendationTab::OutroIntro) {
            message = tr("Comparing the phrases …");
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
    // From before there were columns for pairs of phrases, one for the check
    // mark and, first of all, one for the blocks.
    constexpr int kWithPairs = RecommendationModel::ColumnReferenceNote;
    if (stored.size() >= kWithPairs - 5 && stored.size() < kWithPairs) {
        const auto missing = kWithPairs - stored.size();
        if (missing >= 4) {
            stored.insert(RecommendationModel::ColumnSession, QStringLiteral("0"));
        }
        for (const int column : {RecommendationModel::ColumnSource,
                     RecommendationModel::ColumnKeyFit,
                     RecommendationModel::ColumnVocals}) {
            stored.insert(column, QStringLiteral("0"));
        }
        if (missing == 5) {
            stored.insert(RecommendationModel::ColumnBlocks, QStringLiteral("0"));
        }
    }
    if (stored.size() == kWithPairs) {
        // From before there was the tab "References".
        stored.append(QStringLiteral("0"));
    }
    m_columnWidths.resize(RecommendationModel::NumColumns);
    for (int column = 0; column < RecommendationModel::NumColumns; ++column) {
        int width = kDefaultWidths[column];
        if (stored.size() == RecommendationModel::NumColumns) {
            const int storedWidth = stored[column].toInt();
            if (storedWidth > 0) {
                width = storedWidth;
            }
        }
        m_columnWidths[column] = width;
        m_pTable->setColumnWidth(column, width);
    }
    m_pTable->fitStretchedColumn();
}

void WRecommendationPanel::saveColumns() {
    QStringList widths;
    for (const int width : std::as_const(m_columnWidths)) {
        widths.append(QString::number(width));
    }
    m_pConfig->setValue(kColumnsKey, widths.join(QLatin1Char(',')));
}
