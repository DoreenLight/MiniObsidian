#pragma once

#include "contracts/VaultModels.h"
#include "ui/Theme.h"

#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QHash>
#include <QLineF>
#include <QPointF>
#include <QSet>
#include <QVector>
#include <functional>

class QCheckBox;
class QGraphicsScene;
class QGraphicsSimpleTextItem;
class QLabel;
class QLineEdit;
class QListWidget;
class QSlider;
class QTimer;
class QToolButton;

namespace miniobsidian {

class GraphEdgeItem;

// Circular node: radius follows degree, drag moves it (edges follow),
// a plain click runs the activated handler, hover drives 1-hop focus.
class GraphNodeItem : public QGraphicsEllipseItem {
public:
    GraphNodeItem(const GraphNode& node, const ThemeColors& colors);

    const GraphNode& node() const { return m_node; }
    int degree() const { return m_node.degree; }
    const QVector<GraphEdgeItem*>& edges() const { return m_edges; }
    void addEdge(GraphEdgeItem* edge);
    void setActivatedHandler(std::function<void()> handler);
    void setHoverHandler(std::function<void(bool)> handler);
    void setDragHandler(std::function<void(bool)> handler);
    void setActive(bool active);
    void setLabelOpacity(qreal opacity);
    void setCustomColor(const QColor& color);
    void setNodeScale(qreal scale);
    void setThemeColors(const ThemeColors& colors);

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
    std::function<void(bool)> m_dragHandler;
    QGraphicsSimpleTextItem* m_label = nullptr;
    ThemeColors m_colors;
    QColor m_customColor;
    qreal m_nodeScale = 1.0;
    bool m_active = false;
    bool m_hovered = false;
};

// Straight edge; dashed when it points at a dangling (unresolved) note and
// optionally finished with an arrow head.
class GraphEdgeItem : public QGraphicsItem {
public:
    GraphEdgeItem(GraphNodeItem* source,
                  GraphNodeItem* target,
                  bool dangling,
                  const ThemeColors& colors);

    void updateGeometry();
    void setShowArrow(bool show);
    void setThicknessScale(qreal scale);
    QString sourceId() const;
    QString targetId() const;
    GraphNodeItem* sourceItem() const { return m_source; }
    GraphNodeItem* targetItem() const { return m_target; }
    void applyOpacity(qreal opacity);

    QRectF boundingRect() const override;
    void paint(QPainter* painter,
               const QStyleOptionGraphicsItem* option,
               QWidget* widget = nullptr) override;

private:
    GraphNodeItem* m_source = nullptr;
    GraphNodeItem* m_target = nullptr;
    bool m_dangling = false;
    bool m_showArrow = false;
    qreal m_thicknessScale = 1.0;
    QLineF m_line;
    ThemeColors m_colors;
};

// Graph canvas: wheel zoom with degree-based label LOD, hand panning on empty
// space, draggable nodes with a 16ms damped spring on their neighbours,
// degree-sized nodes, active-note ring, hover focus and a floating pill bar
// with global / local 1-2-3 hops and a collapsible filter panel.
class GraphView : public QGraphicsView {
    Q_OBJECT
public:
    explicit GraphView(QWidget* parent = nullptr);

    void setTheme(const ThemeColors& colors);
    void setGraphData(const GraphData& graphData);
    void setActiveNote(const QString& relPath);
    void setLocalMode(bool local);
    void setOptions(const GraphFilterOptions& options);
    void setVaultRoot(const QString& vaultRoot);
    void resetOptionsToDefaults();
    GraphFilterOptions options() const { return m_options; }
    void setLoading(bool loading);

signals:
    void noteSelected(const QString& relPath);
    void wikilinkClicked(const QString& targetTitle);
    void tagNodeClicked(const QString& tagName);
    void graphOptionsChanged(const miniobsidian::GraphFilterOptions& options);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();
    void fitContent();
    void applyHoverFocus(GraphNodeItem* hovered);
    void buildOverlay();
    void layoutOverlay();
    void syncOverlay();
    void updateOptionsFromOverlay();
    void applyVisualOptionsInPlace();
    void loadGraphConfig();
    void saveGraphConfig() const;
    QColor resolveNodeColor(const GraphNode& node) const;
    void rebuildColorGroupList();
    void updateLabelLod();
    void startPhysics();
    void stepPhysics();
    QSet<QString> visibleNodeIds() const;
    bool matchesFilter(const GraphNode& node) const;

    QGraphicsScene* m_scene = nullptr;
    GraphData m_data;
    ThemeColors m_colors = ThemeColors::darkTheme();
    GraphFilterOptions m_options;
    QHash<QString, GraphNodeItem*> m_nodeItems;
    QVector<GraphEdgeItem*> m_edgeItems;
    QString m_activeRelPath;
    bool m_localMode = false;
    bool m_showArrow = false;
    qreal m_zoom = 1.0;
    bool m_fitPending = false;

    QWidget* m_overlay = nullptr;
    QToolButton* m_globalButton = nullptr;
    QVector<QToolButton*> m_hopButtons;
    QToolButton* m_gearButton = nullptr;
    QWidget* m_filterPanel = nullptr;
    QLineEdit* m_filterEdit = nullptr;
    QCheckBox* m_orphanBox = nullptr;
    QCheckBox* m_danglingBox = nullptr;
    QCheckBox* m_tagsBox = nullptr;
    QCheckBox* m_arrowBox = nullptr;
    QListWidget* m_colorGroupList = nullptr;
    QSlider* m_nodeSizeSlider = nullptr;
    QSlider* m_linkThicknessSlider = nullptr;
    QSlider* m_textFadeSlider = nullptr;
    QSlider* m_centerSlider = nullptr;
    QSlider* m_repelSlider = nullptr;
    QSlider* m_linkDistSlider = nullptr;
    QLabel* m_loadingLabel = nullptr;
    QString m_vaultRoot;

    QTimer* m_physicsTimer = nullptr;
    QTimer* m_filterDebounce = nullptr;
    GraphNodeItem* m_dragged = nullptr;
    QHash<GraphNodeItem*, QPointF> m_velocities;
    QHash<GraphNodeItem*, qreal> m_dragRestLengths;
};

} // namespace miniobsidian
