#pragma once

#include <QTimer>
#include <QWidget>

#include "control/controlproxy.h"
#include "library/library_decl.h"
#include "library/recommendations/recommendationservice.h"
#include "preferences/usersettings.h"
#include "util/parented_ptr.h"
#include "widget/wbasewidget.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QToolButton;
class QTabBar;
class WRecommendationCover;
class WRecommendationTableView;

namespace mixxx {
namespace recommendations {
class RecommendationModel;
} // namespace recommendations
} // namespace mixxx

/// The recommendations beside the track table of the library: what to mix
/// into the track that is playing. The tabs are described at RecommendationTab.
///
/// The panel shows and hides itself with [Skin],show_recommendations; the
/// skin only gives it its place.
class WRecommendationPanel : public QWidget, public WBaseWidget {
    Q_OBJECT
  public:
    WRecommendationPanel(QWidget* pParent,
            UserSettingsPointer pConfig,
            mixxx::recommendations::RecommendationService* pService);
    ~WRecommendationPanel() override;

    /// The list itself, for the event filters of the skin parser.
    QWidget* listWidget() const;
    bool listHasFocus() const;
    void focusList();
    void moveSelection(int delta);

    /// The load buttons of the decks while the list has the focus.
#ifdef __STEM__
    void loadSelectedTrackToGroup(const QString& group,
            mixxx::StemChannelSelection stemMask,
            bool play);
#else
    void loadSelectedTrackToGroup(const QString& group, bool play);
#endif
    /// Like a double click: to the first stopped deck.
    void activateSelected();

  signals:
    FocusWidget setLibraryFocus(FocusWidget newFocus);
    /// The panel is about to be destroyed (skin change).
    void closing();

  public slots:
    void setTrackTableFont(const QFont& font);
    void setTrackTableRowHeight(int rowHeight);

  protected:
    bool event(QEvent* pEvent) override;
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;
    void resizeEvent(QResizeEvent* pEvent) override;

  private:
    void slotShowChanged(double value);
    void slotFilterChanged();
    void slotTabChanged(int index);
    void updateSource();
    void updateMessage();
    /// The number of references in the title of their tab.
    void updateReferencesTitle();
    void updateSelected();
    void restoreColumns();
    void saveColumns();
    void activate(int row);
    /// Plays a block of the track in the headphones, or stops it.
    void togglePreview(int row, int block);

    const UserSettingsPointer m_pConfig;
    mixxx::recommendations::RecommendationService* const m_pService;
    mixxx::recommendations::RecommendationModel* m_pModel;

    QTabBar* m_pTabs;
    QLabel* m_pDeckLabel;
    WRecommendationCover* m_pCover;
    QLabel* m_pTrackLabel;
    QComboBox* m_pTempoMode;
    QDoubleSpinBox* m_pTempoLimit;
    QComboBox* m_pTempoReference;
    QCheckBox* m_pLive;
    QCheckBox* m_pOnlyLong;
    QToolButton* m_pTargetRangeDown;
    QSpinBox* m_pTargetRange;
    QToolButton* m_pTargetRangeUp;
    WRecommendationTableView* m_pTable;
    /// Hidden columns keep their width here.
    QList<int> m_columnWidths;

    parented_ptr<ControlProxy> m_pShowControl;
};
