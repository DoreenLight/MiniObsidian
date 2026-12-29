#pragma once

#include "contracts/VaultModels.h"
#include "ui/Theme.h"

#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QHash>
#include <QLineF>
#include <QVector>
#include <functional>

class QGraphicsScene;
class QToolButton;

namespace miniobsidian {

class GraphEdgeItem;

// Circular node: radius follows degree, drag moves it (edges follow),
// a plain click runs the activated handler, hover drives 1-hop focus.
class GraphNodeItem : public QGraphicsEllipseItem {
public:
    GraphNodeItem(const GraphNode& node, const ThemeColors& colors);

    const GraphNode& node() const { return m_node; }
    void addEdge(GraphEdgeItem* edge);
    void setActivatedHandler(std::function<void()> handler);
    void setHoverHandler(std::function<void(bool)> handler);
    void setActive(bool active);

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override;
    void mousePressEvent(QGraphicsSceneMouseEvent* event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* event) override;
    void paint(QPainter* painter,
               const QStyleOptionGraphicsItem* option,
               QWidget* widget = nullptr) override;

private:
    void refreshStyle();

    GraphNode m_node;
    QVector<GraphEdgeItem*> m_edges;
    QPointF m_pressScenePos;
    std::function<void()> m_activatedHandler;
    std::function<void(bool)> m_hoverHandler;
    ThemeColors m_colors;
    bool m_active = false;
    bool m_hovered = false;
};

// Straight edge; dashed when it points at a dangling (unresolved) note.
class GraphEdgeItem : public QGraphicsItem {
public:
    GraphEdgeItem(GraphNodeItem* source,
                  GraphNodeItem* target,
                  bool dangling,
                  const ThemeColors& colors);

    void updateGeometry();
    QString sourceId() const;
    QString targetId() const;
    void applyOpacity(qreal opacity);

    QRectF boundingRect() const override;
    void paint(QPainter* painter,
               const QStyleOptionGraphicsItem* option,
               QWidget* widget = nullptr) override;

private:
    GraphNodeItem* m_source = nullptr;
    GraphNodeItem* m_target = nullptr;
    bool m_dangling = false;
    QLineF m_line;
    ThemeColors m_colors;
};

// Graph canvas: wheel zoom, hand panning on empty space, draggable nodes,
// degree-sized nodes, active-note ring, hover focus and a floating pill bar.
class GraphView : public QGraphicsView {
    Q_OBJECT
public:
    explicit GraphView(QWidget* parent = nullptr);

    void setTheme(const ThemeColors& colors);
    void setGraphData(const GraphData& graphData);
    void setActiveNote(const QString& relPath);
    void setLocalMode(bool local);

signals:
    void noteSelected(const QString& relPath);
    void wikilinkClicked(const QString& targetTitle);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();
    void fitContent();
    void applyHoverFocus(GraphNodeItem* hovered);
    void buildOverlay();
    QSet<QString> visibleNodeIds() const;

    QGraphicsScene* m_scene = nullptr;
    GraphData m_data;
    ThemeColors m_colors = ThemeColors::darkTheme();
    QHash<QString, GraphNodeItem*> m_nodeItems;
    QVector<GraphEdgeItem*> m_edgeItems;
    QString m_activeRelPath;
    bool m_localMode = false;
    bool m_showDangling = true;
    qreal m_zoom = 1.0;
    bool m_fitPending = false;
    QWidget* m_overlay = nullptr;
    QToolButton* m_scopeButton = nullptr;
    QToolButton* m_danglingButton = nullptr;
};

} // namespace miniobsidian
