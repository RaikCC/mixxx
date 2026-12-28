#include "waveform/renderers/allshader/waveformrenderphrases.h"

#include <QDomNode>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QVector4D>
#include <algorithm>
#include <cmath>

#include "control/pollingcontrolproxy.h"
#include "library/recommendations/phraseatlasindex.h"
#include "rendergraph/context.h"
#include "rendergraph/geometry.h"
#include "rendergraph/geometrynode.h"
#include "rendergraph/material/rgbamaterial.h"
#include "rendergraph/material/texturematerial.h"
#include "rendergraph/texture.h"
#include "rendergraph/vertexupdaters/rgbavertexupdater.h"
#include "rendergraph/vertexupdaters/texturedvertexupdater.h"
#include "skin/legacy/skincontext.h"
#include "track/phrase.h"
#include "track/track.h"
#include "util/roundtopixel.h"
#include "waveform/phrasealignmentsnapshot.h"
#include "waveform/phrasestyle.h"
#include "waveform/renderers/waveformwidgetrenderer.h"

using namespace rendergraph;

// On the use of QPainter: like the other allshader renderers, we only use
// QPainter to draw a label onto a QImage, which is then uploaded as a texture
// and drawn with a GLSL shader. This happens only when a label changes, not
// every frame. See the comment in waveformrendermark.cpp.

namespace allshader {

// A textured rectangle showing one baked label. Modeled on NoteLabelNode in
// waveformrendernotes.cpp.
class PhraseLabelNode : public rendergraph::GeometryNode {
  public:
    PhraseLabelNode(rendergraph::Context* pContext, const QImage& image) {
        initForRectangles<TextureMaterial>(1);
        updateTexture(pContext, image);
        hideQuad();
    }
    void updateTexture(rendergraph::Context* pContext, const QImage& image) {
        dynamic_cast<TextureMaterial&>(material())
                .setTexture(std::make_unique<Texture>(pContext, image));
        m_textureWidth = static_cast<float>(image.width());
        m_textureHeight = static_cast<float>(image.height());
        markDirtyMaterial();
    }
    void setQuad(float x, float y, float devicePixelRatio) {
        TexturedVertexUpdater vertexUpdater{
                geometry().vertexDataAs<Geometry::TexturedPoint2D>()};
        vertexUpdater.addRectangle({x, y},
                {x + m_textureWidth / devicePixelRatio,
                        y + m_textureHeight / devicePixelRatio},
                {0.f, 0.f},
                {1.f, 1.f});
        markDirtyGeometry();
    }
    void hideQuad() {
        TexturedVertexUpdater vertexUpdater{
                geometry().vertexDataAs<Geometry::TexturedPoint2D>()};
        vertexUpdater.addRectangle({0.f, 0.f}, {0.f, 0.f}, {0.f, 0.f}, {0.f, 0.f});
        markDirtyGeometry();
    }
    float textureWidth() const {
        return m_textureWidth;
    }
    float textureHeight() const {
        return m_textureHeight;
    }

  private:
    float m_textureWidth{};
    float m_textureHeight{};
};

namespace {

constexpr int kVerticesPerRect = 6; // 2 triangles

// Frame layer: the title bar, the four sides of the frame and the four sides
// of the glow of a highlighted phrase.
constexpr int kFrameRectsPerPhrase = 9;

// Horizontal padding of the text inside its dark backdrop, and the distance
// the backdrop keeps from the frame.
constexpr float kLabelPaddingX = 3.f;
constexpr float kLabelMargin = 2.f;

QFont labelFont() {
    QFont font;
    font.setPixelSize(PhraseStyle::kLabelFontPixelSize);
    font.setBold(true);
    return font;
}

QVector4D rgba(const QColor& color, float alpha) {
    return {static_cast<float>(color.redF()),
            static_cast<float>(color.greenF()),
            static_cast<float>(color.blueF()),
            alpha};
}

const QVector4D kNothing{0.f, 0.f, 0.f, 0.f};

} // namespace

WaveformRenderPhrases::WaveformRenderPhrases(
        WaveformWidgetRenderer* waveformWidget, Layer layer)
        : ::WaveformRendererAbstract(waveformWidget),
          m_layer(layer) {
    {
        auto pNode = std::make_unique<GeometryNode>();
        m_pRectsNode = pNode.get();
        // Per-vertex colours, so one node draws the phrases of all types.
        m_pRectsNode->initForRectangles<RGBAMaterial>(0);
        appendChildNode(std::move(pNode));
    }
    {
        // Drawn after the rectangles, i.e. on top of the title bar.
        auto pNode = std::make_unique<Node>();
        m_pLabelNodesParent = pNode.get();
        appendChildNode(std::move(pNode));
    }
}

WaveformRenderPhrases::~WaveformRenderPhrases() = default;

void WaveformRenderPhrases::draw(QPainter* painter, QPaintEvent* event) {
    Q_UNUSED(painter);
    Q_UNUSED(event);
    DEBUG_ASSERT(false);
}

void WaveformRenderPhrases::setup(const QDomNode& node, const SkinContext& skinContext) {
    // The colours belong to the phrase types, not to the skin.
    Q_UNUSED(node);
    Q_UNUSED(skinContext);
}

bool WaveformRenderPhrases::init() {
    // Missing in unit tests, where no SkinControls exist: then both read as
    // off and nothing is drawn.
    m_pShowControl = std::make_unique<PollingControlProxy>(
            PhraseStyle::kControlGroup,
            PhraseStyle::kShowControl,
            ControlFlag::AllowMissingOrInvalid);
    m_pEditControl = std::make_unique<PollingControlProxy>(
            PhraseStyle::kControlGroup,
            PhraseStyle::kEditControl,
            ControlFlag::AllowMissingOrInvalid);
    return true;
}

void WaveformRenderPhrases::update() {
    const TrackPointer pTrack = m_waveformRenderer->getTrackInfo();
    const bool show = m_pShowControl && m_pShowControl->toBool() &&
            pTrack && m_waveformRenderer->getTrackSamples() > 0.0 &&
            m_waveformRenderer->getOrientation() == Qt::Horizontal;

    if (!show) {
        m_hasVisiblePhrases = false;
        m_pRectsNode->geometry().allocate(0);
        m_pRectsNode->markDirtyGeometry();
        for (auto& slot : m_labelSlots) {
            slot.pFull->hideQuad();
            slot.pShort->hideQuad();
        }
        return;
    }

    if (m_layer == Layer::Tint) {
        updateTint(pTrack);
    } else {
        updateFrame(pTrack, m_pEditControl && m_pEditControl->toBool());
    }
}

void WaveformRenderPhrases::updateTint(const TrackPointer& pTrack) {
    const QList<PhrasePointer> phrases = pTrack->getPhrases();
    m_hasVisiblePhrases = !phrases.isEmpty();

    const float length = static_cast<float>(m_waveformRenderer->getLength());
    const float breadth = static_cast<float>(m_waveformRenderer->getBreadth());
    const auto roundToPixel =
            createFunctionRoundToPixel(m_waveformRenderer->getDevicePixelRatio());

    m_pRectsNode->geometry().allocate(
            static_cast<int>(phrases.size()) * kVerticesPerRect);
    RGBAVertexUpdater vertexUpdater{
            m_pRectsNode->geometry().vertexDataAs<Geometry::RGBAColoredPoint2D>()};
    for (const auto& pPhrase : phrases) {
        const float x0 = roundToPixel(static_cast<float>(
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        pPhrase->getStartPosition().toEngineSamplePos(),
                        ::WaveformRendererAbstract::Play)));
        const float x1 = roundToPixel(static_cast<float>(
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        pPhrase->getEndPosition().toEngineSamplePos(),
                        ::WaveformRendererAbstract::Play)));
        if (x1 <= 0.f || x0 >= length) {
            // Not on screen: a degenerate rectangle keeps the vertex count.
            vertexUpdater.addRectangle({0.f, 0.f}, {0.f, 0.f}, kNothing);
            continue;
        }
        vertexUpdater.addRectangle(
                {std::max(x0, 0.f), 0.f},
                {std::min(x1, length), breadth},
                rgba(PhraseStyle::color(pPhrase->getType()), PhraseStyle::kTintAlpha));
    }
    m_pRectsNode->markDirtyGeometry();
    m_pRectsNode->markDirtyMaterial();
}

void WaveformRenderPhrases::updateFrame(const TrackPointer& pTrack, bool editMode) {
    const QList<PhrasePointer> phrases = pTrack->getPhrases();
    m_hasVisiblePhrases = !phrases.isEmpty();
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();

    const float devicePixelRatio = m_waveformRenderer->getDevicePixelRatio();
    const float length = static_cast<float>(m_waveformRenderer->getLength());
    const float breadth = static_cast<float>(m_waveformRenderer->getBreadth());
    const auto roundToPixel = createFunctionRoundToPixel(devicePixelRatio);
    const float frame = PhraseStyle::kFrameWidth;

    m_pRectsNode->geometry().allocate(static_cast<int>(phrases.size()) *
            kFrameRectsPerPhrase * kVerticesPerRect);
    RGBAVertexUpdater vertexUpdater{
            m_pRectsNode->geometry().vertexDataAs<Geometry::RGBAColoredPoint2D>()};

    // Phrases that end where a phrase of another deck starts, or start where
    // one ends, get a pulsing glow. The same set and the same pulse as on the
    // phrase timeline.
    const PhraseAlignmentSnapshot::Snapshot& alignment = PhraseAlignmentSnapshot::get();
    const float pulse = PhraseAlignmentSnapshot::pulse();

    const TrackId trackId = pTrack->getId();
    int slotIndex = 0;
    for (const auto& pPhrase : phrases) {
        const mixxx::PhraseType type = pPhrase->getType();
        const int beats = PhraseStyle::beatCount(pBeats, *pPhrase);
        // Not in the atlas (anymore): the recommendations cannot use it.
        const QString mark = PhraseAtlasIndex::isMissing(trackId, *pPhrase)
                ? QStringLiteral("! ")
                : QString();
        LabelSlot& slot = ensureLabelSlot(slotIndex++,
                mark + PhraseStyle::label(type, beats),
                mark + PhraseStyle::shortLabel(type, beats),
                mixxx::phraseTypeRgb(type),
                devicePixelRatio);

        const float x0 = roundToPixel(static_cast<float>(
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        pPhrase->getStartPosition().toEngineSamplePos(),
                        ::WaveformRendererAbstract::Play)));
        const float x1 = roundToPixel(static_cast<float>(
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        pPhrase->getEndPosition().toEngineSamplePos(),
                        ::WaveformRendererAbstract::Play)));
        if (x1 <= 0.f || x0 >= length) {
            for (int i = 0; i < kFrameRectsPerPhrase; ++i) {
                vertexUpdater.addRectangle({0.f, 0.f}, {0.f, 0.f}, kNothing);
            }
            slot.pFull->hideQuad();
            slot.pShort->hideQuad();
            continue;
        }

        const bool coinciding = alignment.isCoinciding(pPhrase.get());
        // A highlighted frame swings between its colour and a much lighter
        // shade of it.
        const QVector4D frameColor = coinciding
                ? rgba(PhraseStyle::color(type).lighter(
                                  100 + static_cast<int>(40.f + 80.f * pulse)),
                          1.f)
                : rgba(PhraseStyle::color(type), 1.f);
        // The part of the phrase that is on screen. The top and bottom sides
        // are clipped to it; the left and right sides are only drawn while
        // they are on screen themselves.
        const float left = std::max(x0, 0.f);
        const float right = std::min(x1, length);
        // A phrase narrower than two frame widths collapses into one bar.
        const float side = std::min(frame, (x1 - x0) / 2.f);

        // title bar: the top edge in the colour of the phrase, stronger in
        // edit mode
        vertexUpdater.addRectangle({left, 0.f},
                {right, std::min(PhraseStyle::kTitleBarHeight, breadth)},
                rgba(PhraseStyle::color(type),
                        editMode ? PhraseStyle::kTitleBarEditAlpha
                                 : PhraseStyle::kTitleBarAlpha));
        // top, bottom
        vertexUpdater.addRectangle({left, 0.f}, {right, frame}, frameColor);
        vertexUpdater.addRectangle({left, breadth - frame}, {right, breadth}, frameColor);
        // left, right
        vertexUpdater.addRectangle({x0, 0.f}, {x0 + side, breadth}, frameColor);
        vertexUpdater.addRectangle({x1 - side, 0.f}, {x1, breadth}, frameColor);

        // The glow: from each side of the frame the colour fades inwards.
        if (coinciding) {
            const QColor glowColor = PhraseStyle::color(type).lighter(140);
            const QVector4D glow = rgba(glowColor, 0.18f + 0.50f * pulse);
            const QVector4D clear = rgba(glowColor, 0.f);
            const float depth = std::min(PhraseStyle::kGlowDepth, (x1 - x0) / 2.f);
            const float depthV = std::min(PhraseStyle::kGlowDepth, breadth / 2.f);
            vertexUpdater.addRectangleVGradient(
                    {left, frame}, {right, frame + depthV}, glow, clear);
            vertexUpdater.addRectangleVGradient(
                    {left, breadth - frame - depthV}, {right, breadth - frame}, clear, glow);
            vertexUpdater.addRectangleHGradient(
                    {x0 + side, 0.f}, {x0 + side + depth, breadth}, glow, clear);
            vertexUpdater.addRectangleHGradient(
                    {x1 - side - depth, 0.f}, {x1 - side, breadth}, clear, glow);
        } else {
            for (int i = 0; i < 4; ++i) {
                vertexUpdater.addRectangle({0.f, 0.f}, {0.f, 0.f}, kNothing);
            }
        }

        // The label sits at the start of the phrase. Once the start has
        // scrolled out it sticks to the left edge of the waveform, so it stays
        // readable for as long as the phrase is on screen, until the end of
        // the phrase pushes it out.
        const float innerLeft = x0 + frame + kLabelMargin;
        const float innerRight = x1 - frame - kLabelMargin;
        const float available = innerRight - innerLeft;
        const float y = frame + 1.f;
        PhraseLabelNode* pLabel = nullptr;
        if (slot.pFull->textureWidth() / devicePixelRatio <= available) {
            pLabel = slot.pFull;
        } else if (slot.pShort->textureWidth() / devicePixelRatio <= available) {
            pLabel = slot.pShort;
        }
        slot.pFull->hideQuad();
        slot.pShort->hideQuad();
        if (pLabel) {
            const float width = pLabel->textureWidth() / devicePixelRatio;
            const float x = std::min(std::max(innerLeft, kLabelMargin), innerRight - width);
            pLabel->setQuad(roundToPixel(x), y, devicePixelRatio);
        }
    }
    for (; slotIndex < static_cast<int>(m_labelSlots.size()); ++slotIndex) {
        m_labelSlots[slotIndex].pFull->hideQuad();
        m_labelSlots[slotIndex].pShort->hideQuad();
    }
    m_pRectsNode->markDirtyGeometry();
    m_pRectsNode->markDirtyMaterial();
}

QImage WaveformRenderPhrases::bakeLabel(const QString& text,
        const QColor& color,
        float devicePixelRatio) const {
    const QFont font = labelFont();
    const QFontMetricsF metrics{font};

    const float w = std::ceil(static_cast<float>(metrics.horizontalAdvance(text))) +
            2.f * kLabelPaddingX;
    // The label fills the title bar below the top frame line.
    const float h = PhraseStyle::kTitleBarHeight - PhraseStyle::kFrameWidth - 2.f;

    QImage image(static_cast<int>(std::lround(w * devicePixelRatio)),
            static_cast<int>(std::lround(h * devicePixelRatio)),
            QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(devicePixelRatio);
    image.fill(Qt::transparent);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    // A dark backdrop keeps the text readable on a waveform of any colour,
    // including one that happens to have the colour of the phrase.
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 170));
    painter.drawRoundedRect(QRectF(0.0, 0.0, w, h), 2.0, 2.0);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QRectF(kLabelPaddingX, 0.0, w - 2.f * kLabelPaddingX, h),
            Qt::AlignLeft | Qt::AlignVCenter,
            text);
    painter.end();

    return image;
}

WaveformRenderPhrases::LabelSlot& WaveformRenderPhrases::ensureLabelSlot(
        int index,
        const QString& fullText,
        const QString& shortText,
        unsigned int rgb,
        float devicePixelRatio) {
    auto* pContext = m_waveformRenderer->getContext();
    const QColor color = QColor::fromRgb(rgb);

    // update() asks for the slots in order, so this only ever appends the one
    // slot that is missing at the end.
    while (static_cast<int>(m_labelSlots.size()) <= index) {
        auto pFull = std::make_unique<PhraseLabelNode>(
                pContext, bakeLabel(fullText, color, devicePixelRatio));
        auto pShort = std::make_unique<PhraseLabelNode>(
                pContext, bakeLabel(shortText, color, devicePixelRatio));
        LabelSlot slot;
        slot.pFull = pFull.get();
        slot.pShort = pShort.get();
        slot.fullText = fullText;
        slot.shortText = shortText;
        slot.rgb = rgb;
        slot.devicePixelRatio = devicePixelRatio;
        m_labelSlots.push_back(slot);
        m_pLabelNodesParent->appendChildNode(std::move(pFull));
        m_pLabelNodesParent->appendChildNode(std::move(pShort));
    }

    LabelSlot& slot = m_labelSlots[index];
    if (slot.fullText != fullText || slot.shortText != shortText ||
            slot.rgb != rgb || slot.devicePixelRatio != devicePixelRatio) {
        slot.pFull->updateTexture(pContext, bakeLabel(fullText, color, devicePixelRatio));
        slot.pShort->updateTexture(pContext, bakeLabel(shortText, color, devicePixelRatio));
        slot.fullText = fullText;
        slot.shortText = shortText;
        slot.rgb = rgb;
        slot.devicePixelRatio = devicePixelRatio;
    }
    return slot;
}

} // namespace allshader
