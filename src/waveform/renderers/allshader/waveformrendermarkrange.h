#pragma once

#include <QColor>
#include <QVector2D>

#include "rendergraph/node.h"
#include "util/class.h"
#include "waveform/renderers/waveformmarkrange.h"
#include "waveform/renderers/waveformrendererabstract.h"

class QDomNode;
class SkinContext;

namespace rendergraph {
class GeometryNode;
} // namespace rendergraph

namespace allshader {
class WaveformRenderMarkRange;
} // namespace allshader

class allshader::WaveformRenderMarkRange final : public ::WaveformRendererAbstract,
                                                 public rendergraph::Node {
  public:
    explicit WaveformRenderMarkRange(WaveformWidgetRenderer* waveformWidget);

    void addRange(WaveformMarkRange&& range) {
        m_markRanges.push_back(std::move(range));
    }

    // Pure virtual from WaveformRendererAbstract, not used
    void draw(QPainter* painter, QPaintEvent* event) override final;

    void setup(const QDomNode& node, const SkinContext& skinContext) override;

    void update() override;

    /// Keeps the ranges away from the top and the bottom of the waveform by
    /// the given number of pixels. Used while phrases are shown, whose frames
    /// and title bars a loop would otherwise cover (see waveformwidget.cpp).
    void setVerticalInsets(float top, float bottom) {
        m_topInset = top;
        m_bottomInset = bottom;
    }

  private:
    void updateNode(rendergraph::GeometryNode* pChild,
            QColor color,
            QVector2D lt,
            QVector2D rb);

    std::vector<WaveformMarkRange> m_markRanges;
    float m_topInset{0.f};
    float m_bottomInset{0.f};

    DISALLOW_COPY_AND_ASSIGN(WaveformRenderMarkRange);
};
