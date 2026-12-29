#pragma once

#include "contracts/VaultModels.h"

#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QLineF>
#include <QVector>
#include <functional>

class QGraphicsScene;

namespace miniobsidian {

class GraphEdgeItem;

// Circular node: drag moves it (edges follow), a plain click runs the activated handler.
class GraphNodeItem : public QGraphicsEllipseItem {
public:
    explicit GraphNodeItem(const GraphNode& node);

    const GraphNode& node() const { return m_node; }
    void addEdge(GraphEdgeItem* edge);
    void setActivatedHandler(std::function<void()> handler);

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override;
    void mousePressEvent(QGraphicsSceneMouseEvent* event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* event) override;

private:
    void refreshStyle(bool hovered);

    GraphNode m_node;
    QVector<GraphEdgeItem*> m_edges;
    QPointF m_pressScenePos;
    std::function<void()> m_activatedHandler;
};

// Straight edge; dashed when it points at a dangling (unresolved) note.
class GraphEdgeItem : public QGraphicsItem {
public:
    GraphEdgeItem(GraphNodeItem* source, GraphNodeItem* target, bool dangling);

    void updateGeometry();
    QRectF boundingRect() const override;
    void paint(QPainter* painter,
               const QStyleOptionGraphicsItem* option,
               QWidget* widget = nullptr) override;

private:
    GraphNodeItem* m_source = nullptr;
    GraphNodeItem* m_target = nullptr;
    bool m_dangling = false;
    QLineF m_line;
};

// Graph canvas: wheel zoom, hand panning on empty space, draggable nodes.
class GraphView : public QGraphicsView {
    Q_OBJECT
public:
    explicit GraphView(QWidget* parent = nullptr);

    void setGraphData(const GraphData& graphData);

signals:
    void noteSelected(const QString& relPath);
    void wikilinkClicked(const QString& targetTitle);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();
    void fitContent();

    QGraphicsScene* m_scene = nullptr;
    GraphData m_data;
    qreal m_zoom = 1.0;
    bool m_fitPending = false;
};

} // namespace miniobsidian
