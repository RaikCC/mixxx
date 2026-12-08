#pragma once

#include <QImage>
#include <QString>
#include <memory>
#include <vector>

#include "rendergraph/node.h"
#include "track/track_decl.h"
#include "util/class.h"
#include "waveform/renderers/waveformrendererabstract.h"

class QDomNode;
class SkinContext;
class PollingControlProxy;

namespace rendergraph {
class GeometryNode;
} // namespace rendergraph

namespace allshader {
class WaveformRenderPhrases;
class PhraseLabelNode;
} // namespace allshader

/// Draws the phrases of the track (src/track/phrase.h) on the scrolling
/// waveform: a light tint in the colour of the phrase type, a frame around the
/// range and a small label with the type and the number of beats.
///
/// The widget adds this renderer twice, because the two halves belong at
/// different depths of the render tree:
///
///  - Layer::Tint goes below the loop range and the waveform. A loop is
///    drawn on top of the tint, so it stays the stronger signal.
///  - Layer::Frame goes above the waveform and the beatgrid, so neither can
///    cover the frame or the label.
///
/// Everything is done in update(), which the WaveformWidget calls from
/// paintGL(): the label textures need a current OpenGL context (see
/// fork-docs/FORK.md, decision 6).
class allshader::WaveformRenderPhrases final
        : public ::WaveformRendererAbstract,
          public rendergraph::Node {
  public:
    enum class Layer {
        Tint,
        Frame,
    };

    explicit WaveformRenderPhrases(WaveformWidgetRenderer* waveformWidget,
            Layer layer);
    ~WaveformRenderPhrases() override;

    // Pure virtual from WaveformRendererAbstract, not used (we render via the
    // scene graph, driven by update()).
    void draw(QPainter* painter, QPaintEvent* event) override final;

    void setup(const QDomNode& node, const SkinContext& skinContext) override;

    bool init() override;

    // Called from WaveformWidget::paintGL with a current OpenGL context.
    void update() override;

    /// Whether the last update() had at least one phrase to show. The widget
    /// uses this to keep loops and ETA notes clear of the title bars.
    bool hasVisiblePhrases() const {
        return m_hasVisiblePhrases;
    }

  private:
    void updateTint(const TrackPointer& pTrack);
    void updateFrame(const TrackPointer& pTrack, bool editMode);

    QImage bakeLabel(const QString& text, const QColor& color, float devicePixelRatio) const;

    /// One label per phrase, in the full ("Drop · 32") and in the short form
    /// ("DR 32"). The pool grows on demand and unused slots are hidden, never
    /// destroyed; a texture is only baked again when its text, colour or the
    /// device pixel ratio changes.
    struct LabelSlot {
        PhraseLabelNode* pFull{};
        PhraseLabelNode* pShort{};
        QString fullText;
        QString shortText;
        unsigned int rgb{};
        float devicePixelRatio{};
    };
    LabelSlot& ensureLabelSlot(int index,
            const QString& fullText,
            const QString& shortText,
            unsigned int rgb,
            float devicePixelRatio);

    const Layer m_layer;
    rendergraph::GeometryNode* m_pRectsNode{};
    rendergraph::Node* m_pLabelNodesParent{};
    std::vector<LabelSlot> m_labelSlots;

    std::unique_ptr<PollingControlProxy> m_pShowControl;
    std::unique_ptr<PollingControlProxy> m_pEditControl;

    bool m_hasVisiblePhrases{false};

    DISALLOW_COPY_AND_ASSIGN(WaveformRenderPhrases);
};
