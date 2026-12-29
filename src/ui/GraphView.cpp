#include "ui/GraphView.h"

#include <QFont>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QHash>
#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QResizeEvent>
#include <QWheelEvent>

namespace miniobsidian {

namespace {

constexpr qreal kNodeRadius = 7.0;
constexpr qreal kDanglingRadius = 5.5;
constexpr int kClickTolerance = 5;

} // namespace

GraphNodeItem::GraphNodeItem(const GraphNode& node)
    : QGraphicsEllipseItem(nullptr)
    , m_node(node)
{
    const qreal radius = node.isDangling ? kDanglingRadius : kNodeRadius;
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
    label->setBrush(QColor(node.isDangling ? 0x6d : 0x99, node.isDangling ? 0x6d : 0x99,
                           node.isDangling ? 0x73 : 0x9f));
    label->setPos(radius + 6, -radius - 3);
    label->setAcceptedMouseButtons(Qt::NoButton);

    refreshStyle(false);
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

void GraphNodeItem::refreshStyle(bool hovered)
{
    if (m_node.isDangling) {
        setBrush(QColor(158, 158, 164, hovered ? 120 : 64));
        QPen pen(QColor(178, 178, 186, 150));
        pen.setStyle(Qt::DashLine);
        pen.setWidthF(1.0);
        if (hovered) {
            pen.setColor(QColor(205, 205, 214, 200));
        }
        setPen(pen);
        return;
    }

    setBrush(hovered ? QColor(0x8b, 0x7f, 0xd6) : QColor(0x5c, 0x55, 0x74));
    QPen pen(QColor(0xa9, 0x9e, 0xe0));
    pen.setWidthF(hovered ? 1.6 : 1.1);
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
    refreshStyle(true);
    QGraphicsEllipseItem::hoverEnterEvent(event);
}

void GraphNodeItem::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
    refreshStyle(false);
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

GraphEdgeItem::GraphEdgeItem(GraphNodeItem* source, GraphNodeItem* target, bool dangling)
    : m_source(source)
    , m_target(target)
    , m_dangling(dangling)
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

    QPen pen(m_dangling ? QColor(0x55, 0x55, 0x5f) : QColor(0x3c, 0x3c, 0x46));
    pen.setWidthF(1.0);
    if (m_dangling) {
        pen.setStyle(Qt::DashLine);
        QVector<qreal> pattern{3.0, 4.0};
        pen.setDashPattern(pattern);
    }
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawLine(m_line);
}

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
    setBackgroundBrush(QColor(0x1e, 0x1e, 0x1e));
    setSceneRect(QRectF(-800, -600, 1600, 1200));
}

void GraphView::setGraphData(const GraphData& graphData)
{
    m_data = graphData;
    rebuild();
}

void GraphView::rebuild()
{
    m_scene->clear();

    QHash<QString, GraphNodeItem*> items;
    for (const GraphNode& node : m_data.nodes) {
        // Nodes without a title are useless on screen; keep the canvas clean.
        if (node.title.isEmpty()) {
            continue;
        }
        auto* item = new GraphNodeItem(node);
        m_scene->addItem(item);
        items.insert(node.id, item);
        item->setActivatedHandler([this, node]() {
            if (node.isDangling) {
                emit wikilinkClicked(node.title);
            } else {
                emit noteSelected(node.relPath);
            }
        });
    }

    for (const GraphEdge& edge : m_data.edges) {
        GraphNodeItem* source = items.value(edge.sourceId);
        GraphNodeItem* target = items.value(edge.targetId);
        if (!source || !target || source == target) {
            continue;
        }
        auto* edgeItem = new GraphEdgeItem(source, target, edge.isDangling);
        m_scene->addItem(edgeItem);
        source->addEdge(edgeItem);
        target->addEdge(edgeItem);
        edgeItem->updateGeometry();
    }

    if (items.isEmpty()) {
        return;
    }

    const QRectF content = m_scene->itemsBoundingRect();
    m_scene->setSceneRect(content.adjusted(-600, -600, 600, 600));

    resetTransform();
    m_zoom = 1.0;
    m_fitPending = true;
    fitContent();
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

void GraphView::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    if (m_fitPending) {
        fitContent();
    }
}

void GraphView::wheelEvent(QWheelEvent* event)
{
    const qreal step = event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
    const qreal next = m_zoom * step;
    if (next < 0.3 || next > 2.6) {
        event->accept();
        return;
    }
    m_zoom = next;
    scale(step, step);
    event->accept();
}

} // namespace miniobsidian
