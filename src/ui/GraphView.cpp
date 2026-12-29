#include "ui/GraphView.h"

#include <QFont>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QResizeEvent>
#include <QToolButton>
#include <QWheelEvent>

namespace miniobsidian {

namespace {

constexpr qreal kDanglingRadius = 6.0;
constexpr int kClickTolerance = 5;

QColor tagColor(const QString& tag, const ThemeColors& colors)
{
    if (tag.isEmpty()) {
        return colors.accentSoft;
    }
    static const QColor palette[] = {
        QColor(0x7f, 0x8f, 0xb1), QColor(0x8f, 0xa9, 0x8f), QColor(0xb3, 0x9b, 0x7f),
        QColor(0xb1, 0x8f, 0x9f), QColor(0x8f, 0x9f, 0xb3), QColor(0xa9, 0x92, 0xb8),
        QColor(0x89, 0xa8, 0xa0), QColor(0xb0, 0xa9, 0x8f)};
    return palette[int(qHash(tag) % 8u)];
}

qreal nodeRadius(const GraphNode& node)
{
    if (node.isDangling) {
        return kDanglingRadius;
    }
    return qBound(7.0, 7.0 + node.degree * 1.8, 20.0);
}

} // namespace

// --------------------------------------------------------------- GraphNodeItem

GraphNodeItem::GraphNodeItem(const GraphNode& node, const ThemeColors& colors)
    : QGraphicsEllipseItem(nullptr)
    , m_node(node)
    , m_colors(colors)
{
    const qreal radius = nodeRadius(node);
    setRect(-radius, -radius, radius * 2, radius * 2);
    setPos(node.x, node.y);
    setFlag(QGraphicsItem::ItemIsMovable, true);
    setFlag(QGraphicsItem::ItemSendsGeometryChanges, true);
    setAcceptHoverEvents(true);
    setZValue(node.isDangling ? 0.5 : 1.0);
    setCursor(Qt::PointingHandCursor);
    setToolTip(node.isDangling ? QStringLiteral("%1 · 待创建").arg(node.title) : node.title);

    auto* label = new QGraphicsSimpleTextItem(node.title, this);
    QFont font = label->font();
    font.setPointSizeF(8.5);
    label->setFont(font);
    QColor labelColor = colors.dark ? QColor(0x9a, 0x9a, 0xa0) : QColor(0x5b, 0x5b, 0x63);
    labelColor.setAlphaF(node.isDangling ? 0.55 : 0.9);
    label->setBrush(labelColor);
    label->setPos(-label->boundingRect().width() / 2.0, radius + 4);
    label->setAcceptedMouseButtons(Qt::NoButton);

    refreshStyle();
}

void GraphNodeItem::addEdge(GraphEdgeItem* edge)
{
    if (edge && !m_edges.contains(edge)) {
        m_edges.append(edge);
    }
}

void GraphNodeItem::setActivatedHandler(std::function<void()> handler)
{
    m_activatedHandler = std::move(handler);
}

void GraphNodeItem::setHoverHandler(std::function<void(bool)> handler)
{
    m_hoverHandler = std::move(handler);
}

void GraphNodeItem::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    update();
}

void GraphNodeItem::refreshStyle()
{
    if (m_node.isDangling) {
        QColor fill = m_colors.danglingNode;
        fill.setAlphaF(m_hovered ? 0.85 : 0.55);
        setBrush(fill);
        QPen pen(m_colors.danglingNode.lighter(115));
        pen.setStyle(Qt::DashLine);
        pen.setWidthF(1.0);
        if (m_hovered) {
            pen.setColor(m_colors.danglingNode.lighter(150));
        }
        setPen(pen);
        return;
    }

    const QColor base = tagColor(m_node.primaryTag, m_colors);
    setBrush(m_hovered ? base.lighter(125) : base);
    QPen pen(base.lighter(118));
    pen.setWidthF(m_hovered ? 1.8 : 1.0);
    setPen(pen);
}

QVariant GraphNodeItem::itemChange(GraphicsItemChange change, const QVariant& value)
{
    if (change == ItemPositionHasChanged) {
        for (GraphEdgeItem* edge : m_edges) {
            edge->updateGeometry();
        }
    }
    return QGraphicsEllipseItem::itemChange(change, value);
}

void GraphNodeItem::hoverEnterEvent(QGraphicsSceneHoverEvent* event)
{
    m_hovered = true;
    refreshStyle();
    if (m_hoverHandler) {
        m_hoverHandler(true);
    }
    QGraphicsEllipseItem::hoverEnterEvent(event);
}

void GraphNodeItem::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
    m_hovered = false;
    refreshStyle();
    if (m_hoverHandler) {
        m_hoverHandler(false);
    }
    QGraphicsEllipseItem::hoverLeaveEvent(event);
}

void GraphNodeItem::mousePressEvent(QGraphicsSceneMouseEvent* event)
{
    m_pressScenePos = event->scenePos();
    QGraphicsEllipseItem::mousePressEvent(event);
}

void GraphNodeItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* event)
{
    QGraphicsEllipseItem::mouseReleaseEvent(event);
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QPointF delta = event->scenePos() - m_pressScenePos;
    if (qAbs(delta.x()) + qAbs(delta.y()) <= kClickTolerance && m_activatedHandler) {
        m_activatedHandler();
    }
}

void GraphNodeItem::paint(QPainter* painter,
                          const QStyleOptionGraphicsItem* option,
                          QWidget* widget)
{
    QGraphicsEllipseItem::paint(painter, option, widget);
    if (!m_active) {
        return;
    }
    QPen ring(m_colors.dark ? QColor(0xc4, 0xb5, 0xfd) : QColor(0x7c, 0x3a, 0xed));
    ring.setWidthF(2.0);
    painter->setPen(ring);
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(rect().adjusted(-3.5, -3.5, 3.5, 3.5));
}

// --------------------------------------------------------------- GraphEdgeItem

GraphEdgeItem::GraphEdgeItem(GraphNodeItem* source,
                             GraphNodeItem* target,
                             bool dangling,
                             const ThemeColors& colors)
    : m_source(source)
    , m_target(target)
    , m_dangling(dangling)
    , m_colors(colors)
{
    setZValue(-1.0);
    setAcceptedMouseButtons(Qt::NoButton);
}

void GraphEdgeItem::updateGeometry()
{
    if (!m_source || !m_target) {
        return;
    }
    prepareGeometryChange();
    m_line = QLineF(m_source->pos(), m_target->pos());
    update();
}

QString GraphEdgeItem::sourceId() const
{
    return m_source ? m_source->node().id : QString();
}

QString GraphEdgeItem::targetId() const
{
    return m_target ? m_target->node().id : QString();
}

void GraphEdgeItem::applyOpacity(qreal opacity)
{
    setOpacity(opacity);
}

QRectF GraphEdgeItem::boundingRect() const
{
    return QRectF(m_line.p1(), m_line.p2()).normalized().adjusted(-2, -2, 2, 2);
}

void GraphEdgeItem::paint(QPainter* painter,
                          const QStyleOptionGraphicsItem* option,
                          QWidget* widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);

    QPen pen(m_dangling ? m_colors.danglingLink : m_colors.edge);
    if (m_dangling) {
        pen.setColor(m_colors.danglingLink.lighter(m_colors.dark ? 100 : 92));
    }
    pen.setWidthF(1.0);
    if (m_dangling) {
        pen.setStyle(Qt::DashLine);
        pen.setDashPattern({3.0, 4.0});
    }
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawLine(m_line);
}

// -------------------------------------------------------------------- GraphView

GraphView::GraphView(QWidget* parent)
    : QGraphicsView(parent)
{
    m_scene = new QGraphicsScene(this);
    setScene(m_scene);
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setBackgroundBrush(m_colors.canvasBg);
    setSceneRect(QRectF(-800, -600, 1600, 1200));
    buildOverlay();
}

void GraphView::buildOverlay()
{
    m_overlay = new QWidget(this);
    m_overlay->setObjectName(QStringLiteral("GraphOverlay"));
    m_overlay->setAttribute(Qt::WA_TransparentForMouseEvents, false);

    auto* layout = new QHBoxLayout(m_overlay);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto makePill = [this](const QString& text, const QString& tooltip, bool checkable) {
        auto* button = new QToolButton(m_overlay);
        button->setObjectName(QStringLiteral("GraphPill"));
        button->setText(text);
        button->setToolTip(tooltip);
        button->setCheckable(checkable);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };

    m_scopeButton = makePill(QStringLiteral("全局"), QStringLiteral("局部图谱"), true);
    auto* resetButton = makePill(QStringLiteral("重置"), QStringLiteral("重置视图"), false);
    m_danglingButton = makePill(QStringLiteral("悬空"), QStringLiteral("显示悬空节点"), true);
    m_danglingButton->setChecked(true);

    layout->addWidget(m_scopeButton);
    layout->addWidget(resetButton);
    layout->addWidget(m_danglingButton);

    connect(m_scopeButton, &QToolButton::toggled, this, [this](bool checked) {
        setLocalMode(checked);
    });
    connect(resetButton, &QToolButton::clicked, this, [this]() {
        resetTransform();
        m_zoom = 1.0;
        m_fitPending = true;
        fitContent();
    });
    connect(m_danglingButton, &QToolButton::toggled, this, [this](bool checked) {
        m_showDangling = checked;
        rebuild();
    });

    m_overlay->adjustSize();
    m_overlay->move(14, 12);
    m_overlay->raise();
}

void GraphView::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    setBackgroundBrush(colors.canvasBg);
    rebuild();
}

void GraphView::setGraphData(const GraphData& graphData)
{
    m_data = graphData;
    rebuild();
}

void GraphView::setActiveNote(const QString& relPath)
{
    if (m_activeRelPath == relPath) {
        return;
    }
    m_activeRelPath = relPath;
    if (relPath.isEmpty() && m_localMode) {
        // Nothing to centre the local view on; fall back to the global graph.
        setLocalMode(false);
        return;
    }
    for (GraphNodeItem* item : m_nodeItems) {
        item->setActive(!relPath.isEmpty() && item->node().relPath == relPath);
    }
    if (m_localMode) {
        rebuild();
    }
}

void GraphView::setLocalMode(bool local)
{
    m_localMode = local;
    if (m_scopeButton) {
        m_scopeButton->setText(local ? QStringLiteral("局部") : QStringLiteral("全局"));
        if (m_scopeButton->isChecked() != local) {
            m_scopeButton->setChecked(local);
        }
    }
    rebuild();
}

QSet<QString> GraphView::visibleNodeIds() const
{
    QSet<QString> ids;
    if (!m_localMode || m_activeRelPath.isEmpty()) {
        return ids;
    }
    ids.insert(m_activeRelPath);
    for (const GraphEdge& edge : m_data.edges) {
        if (edge.sourceId == m_activeRelPath) {
            ids.insert(edge.targetId);
        } else if (edge.targetId == m_activeRelPath) {
            ids.insert(edge.sourceId);
        }
    }
    return ids;
}

void GraphView::rebuild()
{
    m_scene->clear();
    m_nodeItems.clear();
    m_edgeItems.clear();

    const QSet<QString> localIds = visibleNodeIds();

    for (const GraphNode& node : m_data.nodes) {
        if (node.title.isEmpty()) {
            continue;
        }
        if (!m_showDangling && node.isDangling) {
            continue;
        }
        if (!localIds.isEmpty() && !localIds.contains(node.id)) {
            continue;
        }

        auto* item = new GraphNodeItem(node, m_colors);
        item->setActive(!m_activeRelPath.isEmpty() && node.relPath == m_activeRelPath);
        m_scene->addItem(item);
        m_nodeItems.insert(node.id, item);

        item->setActivatedHandler([this, node]() {
            if (node.isDangling) {
                emit wikilinkClicked(node.title);
            } else {
                emit noteSelected(node.relPath);
            }
        });
        item->setHoverHandler([this, item](bool hovered) {
            applyHoverFocus(hovered ? item : nullptr);
        });
    }

    for (const GraphEdge& edge : m_data.edges) {
        GraphNodeItem* source = m_nodeItems.value(edge.sourceId);
        GraphNodeItem* target = m_nodeItems.value(edge.targetId);
        if (!source || !target || source == target) {
            continue;
        }
        auto* edgeItem = new GraphEdgeItem(source, target, edge.isDangling, m_colors);
        m_scene->addItem(edgeItem);
        source->addEdge(edgeItem);
        target->addEdge(edgeItem);
        edgeItem->updateGeometry();
        m_edgeItems.append(edgeItem);
    }

    if (m_nodeItems.isEmpty()) {
        return;
    }

    const QRectF content = m_scene->itemsBoundingRect();
    m_scene->setSceneRect(content.adjusted(-600, -600, 600, 600));

    resetTransform();
    m_zoom = 1.0;
    m_fitPending = true;
    fitContent();

    for (GraphNodeItem* item : m_nodeItems) {
        item->setOpacity(1.0);
    }
    for (GraphEdgeItem* edge : m_edgeItems) {
        edge->applyOpacity(1.0);
    }
}

void GraphView::fitContent()
{
    const QRectF content = m_scene->itemsBoundingRect();
    if (content.isEmpty() || viewport()->width() < 80 || viewport()->height() < 80) {
        return;
    }

    resetTransform();
    fitInView(content.adjusted(-70, -70, 70, 70), Qt::KeepAspectRatio);
    if (transform().m11() > 1.0) {
        resetTransform();
        centerOn(content.center());
    }
    m_zoom = transform().m11();
    m_fitPending = false;
}

void GraphView::applyHoverFocus(GraphNodeItem* hovered)
{
    if (!hovered) {
        for (GraphNodeItem* item : m_nodeItems) {
            item->setOpacity(1.0);
        }
        for (GraphEdgeItem* edge : m_edgeItems) {
            edge->applyOpacity(1.0);
        }
        return;
    }

    const QString hoveredId = hovered->node().id;
    QSet<QString> keep;
    keep.insert(hoveredId);
    for (const GraphEdge& edge : m_data.edges) {
        if (edge.sourceId == hoveredId) {
            keep.insert(edge.targetId);
        } else if (edge.targetId == hoveredId) {
            keep.insert(edge.sourceId);
        }
    }

    for (auto it = m_nodeItems.cbegin(); it != m_nodeItems.cend(); ++it) {
        it.value()->setOpacity(keep.contains(it.key()) ? 1.0 : 0.2);
    }
    for (GraphEdgeItem* edge : m_edgeItems) {
        const bool touches =
            (edge->sourceId() == hoveredId || edge->targetId() == hoveredId);
        edge->applyOpacity(touches ? 1.0 : 0.2);
    }
}

void GraphView::wheelEvent(QWheelEvent* event)
{
    const qreal step = event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
    const qreal next = m_zoom * step;
    if (next < 0.2 || next > 3.0) {
        event->accept();
        return;
    }
    m_zoom = next;
    scale(step, step);
    event->accept();
}

void GraphView::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    if (m_fitPending) {
        fitContent();
    }
    if (m_overlay) {
        m_overlay->adjustSize();
        m_overlay->move(14, 12);
        m_overlay->raise();
    }
}

} // namespace miniobsidian
