#include "ui/GraphView.h"

#include "ui/Icons.h"

#include <QCheckBox>
#include <QFont>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace miniobsidian {

namespace {

constexpr qreal kDanglingRadius = 6.0;
constexpr int kClickTolerance = 5;
constexpr int kPhysicsIntervalMs = 16;
constexpr qreal kLodZoomThreshold = 0.55;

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

    m_label = new QGraphicsSimpleTextItem(node.title, this);
    QFont font = m_label->font();
    font.setPointSizeF(8.5);
    m_label->setFont(font);
    QColor labelColor = colors.dark ? QColor(0x9a, 0x9a, 0xa0) : QColor(0x5b, 0x5b, 0x63);
    labelColor.setAlphaF(node.isDangling ? 0.55 : 0.9);
    m_label->setBrush(labelColor);
    m_label->setPos(-m_label->boundingRect().width() / 2.0, radius + 4);
    m_label->setAcceptedMouseButtons(Qt::NoButton);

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

void GraphNodeItem::setDragHandler(std::function<void(bool)> handler)
{
    m_dragHandler = std::move(handler);
}

void GraphNodeItem::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    update();
}

void GraphNodeItem::setLabelOpacity(qreal opacity)
{
    if (!m_label) {
        return;
    }
    m_label->setVisible(opacity > 0.02);
    m_label->setOpacity(qBound(0.0, opacity, 1.0));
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
    if (event->button() == Qt::LeftButton && m_dragHandler) {
        m_dragHandler(true);
    }
    QGraphicsEllipseItem::mousePressEvent(event);
}

void GraphNodeItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* event)
{
    QGraphicsEllipseItem::mouseReleaseEvent(event);
    if (m_dragHandler) {
        m_dragHandler(false);
    }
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

void GraphEdgeItem::setShowArrow(bool show)
{
    if (m_showArrow == show) {
        return;
    }
    m_showArrow = show;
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
    return QRectF(m_line.p1(), m_line.p2()).normalized().adjusted(-6, -6, 6, 6);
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

    const qreal length = m_line.length();
    if (!m_showArrow || length < 18.0) {
        return;
    }
    const QPointF unit = (m_line.p2() - m_line.p1()) / length;
    const QPointF normal(-unit.y(), unit.x());
    const QPointF tip = m_line.p2() - unit * 7.0;
    QPolygonF head;
    head << (tip + unit * 6.0) << (tip + normal * 3.0) << (tip - normal * 3.0);
    painter->setPen(Qt::NoPen);
    painter->setBrush(pen.color());
    painter->drawPolygon(head);
}

// -------------------------------------------------------------------- GraphView

GraphView::GraphView(QWidget* parent)
    : QGraphicsView(parent)
{
    m_scene = new QGraphicsScene(this);
    setScene(m_scene);
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setOptimizationFlag(QGraphicsView::DontSavePainterState, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setBackgroundBrush(m_colors.canvasBg);
    setSceneRect(QRectF(-800, -600, 1600, 1200));

    m_physicsTimer = new QTimer(this);
    m_physicsTimer->setInterval(kPhysicsIntervalMs);
    connect(m_physicsTimer, &QTimer::timeout, this, &GraphView::stepPhysics);

    m_filterDebounce = new QTimer(this);
    m_filterDebounce->setSingleShot(true);
    m_filterDebounce->setInterval(180);
    connect(m_filterDebounce, &QTimer::timeout, this, &GraphView::updateOptionsFromOverlay);

    buildOverlay();
}

void GraphView::buildOverlay()
{
    m_overlay = new QWidget(this);
    m_overlay->setObjectName(QStringLiteral("GraphOverlay"));

    auto* outer = new QVBoxLayout(m_overlay);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(6);

    auto* bar = new QWidget(m_overlay);
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(0, 0, 0, 0);
    barLayout->setSpacing(4);

    auto makePill = [this](QWidget* parent, const QString& text, const QString& tooltip,
                           bool checkable) {
        auto* button = new QToolButton(parent);
        button->setObjectName(QStringLiteral("GraphPill"));
        button->setText(text);
        button->setToolTip(tooltip);
        button->setCheckable(checkable);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };

    m_globalButton = makePill(bar, QStringLiteral("全局"), QStringLiteral("显示全库图谱"), true);
    m_globalButton->setChecked(true);
    barLayout->addWidget(m_globalButton);

    for (int hop = 1; hop <= 3; ++hop) {
        auto* button = makePill(bar, QString::number(hop),
                                QStringLiteral("以当前笔记为中心的 %1 跳局部图谱").arg(hop), true);
        connect(button, &QToolButton::clicked, this, [this, hop]() {
            for (int i = 0; i < m_hopButtons.size(); ++i) {
                const QSignalBlocker blocker(m_hopButtons[i]);
                m_hopButtons[i]->setChecked(i + 1 == hop);
            }
            m_options.maxHops = hop;
            updateOptionsFromOverlay();
        });
        m_hopButtons.append(button);
        barLayout->addWidget(button);
    }

    auto* fitButton = makePill(bar, QStringLiteral("居中"), QStringLiteral("适配画布居中（或双击空白处）"), false);
    connect(fitButton, &QToolButton::clicked, this, [this]() {
        fitContent();
    });
    barLayout->addWidget(fitButton);

    auto* resetButton = makePill(bar, QStringLiteral("重置"), QStringLiteral("重置视图"), false);
    connect(resetButton, &QToolButton::clicked, this, [this]() {
        resetTransform();
        m_zoom = 1.0;
        m_fitPending = true;
        fitContent();
    });
    barLayout->addWidget(resetButton);

    m_gearButton = makePill(bar, QString(), QStringLiteral("过滤"), false);
    m_gearButton->setIcon(makeIcon(UiIcon::Settings));
    m_gearButton->setIconSize(QSize(13, 13));
    connect(m_gearButton, &QToolButton::clicked, this, [this]() {
        if (!m_filterPanel) {
            return;
        }
        m_filterPanel->setVisible(!m_filterPanel->isVisible());
        layoutOverlay();
    });
    barLayout->addWidget(m_gearButton);

    connect(m_globalButton, &QToolButton::clicked, this, [this]() {
        for (auto* hopButton : m_hopButtons) {
            const QSignalBlocker blocker(hopButton);
            hopButton->setChecked(false);
        }
        m_options.centerRelPath.clear();
        updateOptionsFromOverlay();
    });

    outer->addWidget(bar);

    m_filterPanel = new QWidget(m_overlay);
    m_filterPanel->setObjectName(QStringLiteral("GraphPanel"));
    auto* panelLayout = new QVBoxLayout(m_filterPanel);
    panelLayout->setContentsMargins(8, 6, 8, 6);
    panelLayout->setSpacing(4);

    m_filterEdit = new QLineEdit(m_filterPanel);
    m_filterEdit->setObjectName(QStringLiteral("GraphFilterInput"));
    m_filterEdit->setPlaceholderText(QStringLiteral("过滤"));
    m_filterEdit->setFixedHeight(22);
    panelLayout->addWidget(m_filterEdit);

    m_orphanBox = new QCheckBox(QStringLiteral("孤立"), m_filterPanel);
    m_orphanBox->setObjectName(QStringLiteral("GraphToggle"));
    m_orphanBox->setChecked(true);
    m_danglingBox = new QCheckBox(QStringLiteral("悬空"), m_filterPanel);
    m_danglingBox->setObjectName(QStringLiteral("GraphToggle"));
    m_danglingBox->setChecked(true);
    m_arrowBox = new QCheckBox(QStringLiteral("箭头"), m_filterPanel);
    m_arrowBox->setObjectName(QStringLiteral("GraphToggle"));
    panelLayout->addWidget(m_orphanBox);
    panelLayout->addWidget(m_danglingBox);
    panelLayout->addWidget(m_arrowBox);

    m_filterPanel->hide();
    outer->addWidget(m_filterPanel);

    m_loadingLabel = new QLabel(QStringLiteral("布局计算中…"), m_overlay);
    m_loadingLabel->setObjectName(QStringLiteral("GraphLoading"));
    m_loadingLabel->hide();
    outer->addWidget(m_loadingLabel);

    connect(m_filterEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        if (m_filterDebounce) {
            m_filterDebounce->start();
        }
    });
    connect(m_orphanBox, &QCheckBox::toggled, this, [this](bool) { updateOptionsFromOverlay(); });
    connect(m_danglingBox, &QCheckBox::toggled, this, [this](bool) { updateOptionsFromOverlay(); });
    connect(m_arrowBox, &QCheckBox::toggled, this, [this](bool checked) {
        m_showArrow = checked;
        for (GraphEdgeItem* edge : m_edgeItems) {
            edge->setShowArrow(checked);
        }
    });

    m_overlay->adjustSize();
    layoutOverlay();
}

void GraphView::layoutOverlay()
{
    if (!m_overlay) {
        return;
    }
    m_overlay->adjustSize();
    m_overlay->move(14, 12);
    m_overlay->raise();
}

void GraphView::syncOverlay()
{
    if (!m_globalButton) {
        return;
    }
    m_globalButton->setChecked(!m_localMode);
    if (m_hopButtons.size() == 3) {
        for (int i = 0; i < 3; ++i) {
            m_hopButtons[i]->setChecked(m_localMode && m_options.maxHops == i + 1);
        }
    }
    if (m_filterEdit) {
        const QSignalBlocker blocker(m_filterEdit);
        m_filterEdit->setText(m_options.searchFilter);
    }
    if (m_orphanBox) {
        const QSignalBlocker blocker(m_orphanBox);
        m_orphanBox->setChecked(m_options.showOrphans);
    }
    if (m_danglingBox) {
        const QSignalBlocker blocker(m_danglingBox);
        m_danglingBox->setChecked(m_options.showDangling);
    }
}

void GraphView::updateOptionsFromOverlay()
{
    const bool local = m_hopButtons.size() == 3
        && (m_hopButtons[0]->isChecked() || m_hopButtons[1]->isChecked()
            || m_hopButtons[2]->isChecked());
    m_localMode = local && !m_activeRelPath.isEmpty();
    m_options.centerRelPath = m_localMode ? m_activeRelPath : QString();
    if (m_localMode) {
        for (int i = 0; i < 3; ++i) {
            if (m_hopButtons[i]->isChecked()) {
                m_options.maxHops = i + 1;
            }
        }
    }
    if (m_filterEdit) {
        m_options.searchFilter = m_filterEdit->text().trimmed();
    }
    if (m_orphanBox) {
        m_options.showOrphans = m_orphanBox->isChecked();
    }
    if (m_danglingBox) {
        m_options.showDangling = m_danglingBox->isChecked();
    }
    syncOverlay();
    rebuild();
    emit graphOptionsChanged(m_options);
}

void GraphView::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    setBackgroundBrush(colors.canvasBg);
    if (m_gearButton) {
        m_gearButton->setIcon(makeIcon(UiIcon::Settings,
                                       colors.dark ? QColor(0x8e, 0x8e, 0x93)
                                                   : QColor(0x6b, 0x72, 0x80)));
    }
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
        m_options.centerRelPath = relPath;
        syncOverlay();
        rebuild();
        emit graphOptionsChanged(m_options);
    }
}

void GraphView::setLocalMode(bool local)
{
    m_localMode = local && !m_activeRelPath.isEmpty();
    m_options.centerRelPath = m_localMode ? m_activeRelPath : QString();
    if (m_localMode && m_options.maxHops < 1) {
        m_options.maxHops = 1;
    }
    syncOverlay();
    rebuild();
    emit graphOptionsChanged(m_options);
}

void GraphView::setOptions(const GraphFilterOptions& options)
{
    m_options = options;
    m_localMode = !options.centerRelPath.isEmpty();
    if (m_options.maxHops < 1 || m_options.maxHops > 3) {
        m_options.maxHops = 1;
    }
    syncOverlay();
    rebuild();
}

void GraphView::setLoading(bool loading)
{
    if (m_loadingLabel) {
        m_loadingLabel->setVisible(loading);
        layoutOverlay();
    }
}

QSet<QString> GraphView::visibleNodeIds() const
{
    QSet<QString> ids;
    if (!m_localMode || m_activeRelPath.isEmpty()) {
        return ids;
    }

    ids.insert(m_activeRelPath);
    QSet<QString> frontier;
    frontier.insert(m_activeRelPath);
    const int hops = qBound(1, m_options.maxHops, 3);
    for (int hop = 0; hop < hops; ++hop) {
        QSet<QString> next;
        for (const GraphEdge& edge : m_data.edges) {
            if (frontier.contains(edge.sourceId) && !ids.contains(edge.targetId)) {
                next.insert(edge.targetId);
            }
            if (frontier.contains(edge.targetId) && !ids.contains(edge.sourceId)) {
                next.insert(edge.sourceId);
            }
        }
        if (next.isEmpty()) {
            break;
        }
        ids.unite(next);
        frontier = next;
    }
    return ids;
}

bool GraphView::matchesFilter(const GraphNode& node) const
{
    const QString filter = m_options.searchFilter.trimmed();
    if (filter.isEmpty()) {
        return true;
    }
    if (node.title.contains(filter, Qt::CaseInsensitive)
        || node.relPath.contains(filter, Qt::CaseInsensitive)
        || node.primaryTag.contains(filter, Qt::CaseInsensitive)) {
        return true;
    }
    return false;
}

void GraphView::rebuild()
{
    m_scene->clear();
    m_nodeItems.clear();
    m_edgeItems.clear();
    m_physicsTimer->stop();
    m_velocities.clear();
    m_dragRestLengths.clear();
    m_dragged = nullptr;

    const QSet<QString> localIds = visibleNodeIds();

    for (const GraphNode& node : m_data.nodes) {
        if (node.title.isEmpty()) {
            continue;
        }
        if (!m_options.showDangling && node.isDangling) {
            continue;
        }
        if (!m_options.showOrphans && !node.isDangling && node.degree == 0) {
            continue;
        }
        if (!localIds.isEmpty() && !localIds.contains(node.id)) {
            continue;
        }
        if (!matchesFilter(node)) {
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
        item->setDragHandler([this, item](bool pressed) {
            if (pressed) {
                m_dragged = item;
                m_dragRestLengths.clear();
                for (GraphEdgeItem* edge : item->edges()) {
                    if (!edge) {
                        continue;
                    }
                    GraphNodeItem* source = edge->sourceItem();
                    GraphNodeItem* target = edge->targetItem();
                    if (!source || !target) {
                        continue;
                    }
                    GraphNodeItem* neighbor = (source == item) ? target
                                             : (target == item) ? source
                                                                : nullptr;
                    if (!neighbor) {
                        continue;
                    }
                    const qreal len = QLineF(item->pos(), neighbor->pos()).length();
                    m_dragRestLengths.insert(neighbor, qBound(65.0, len, 180.0));
                }
                startPhysics();
            } else if (m_dragged == item) {
                m_dragged = nullptr;
                m_dragRestLengths.clear();
            }
        });
    }

    for (const GraphEdge& edge : m_data.edges) {
        GraphNodeItem* source = m_nodeItems.value(edge.sourceId);
        GraphNodeItem* target = m_nodeItems.value(edge.targetId);
        if (!source || !target || source == target) {
            continue;
        }
        auto* edgeItem = new GraphEdgeItem(source, target, edge.isDangling, m_colors);
        edgeItem->setShowArrow(m_showArrow);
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
    updateLabelLod();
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
    updateLabelLod();
}

void GraphView::updateLabelLod()
{
    const qreal zoom = transform().m11();
    for (GraphNodeItem* item : m_nodeItems) {
        qreal opacity = 1.0;
        if (zoom < kLodZoomThreshold) {
            const int degree = item->degree();
            if (degree >= 6) {
                opacity = 0.85;
            } else if (degree >= 3) {
                opacity = 0.35;
            } else {
                opacity = 0.0;
            }
        }
        item->setLabelOpacity(opacity);
    }
}

void GraphView::startPhysics()
{
    if (!m_physicsTimer->isActive()) {
        m_physicsTimer->start();
    }
}

void GraphView::stepPhysics()
{
    if (m_dragged == nullptr && m_velocities.isEmpty()) {
        m_physicsTimer->stop();
        return;
    }

    QVector<GraphNodeItem*> activeFollowers;
    if (m_dragged != nullptr) {
        for (GraphEdgeItem* edge : m_dragged->edges()) {
            if (!edge) {
                continue;
            }
            GraphNodeItem* source = edge->sourceItem();
            GraphNodeItem* target = edge->targetItem();
            if (!source || !target) {
                continue;
            }
            GraphNodeItem* follower = (source == m_dragged) ? target
                                     : (target == m_dragged) ? source
                                                             : nullptr;
            if (follower == nullptr) {
                continue;
            }
            if (!activeFollowers.contains(follower)) {
                activeFollowers.push_back(follower);
            }
            const QPointF delta = m_dragged->pos() - follower->pos();
            const qreal dist = std::hypot(delta.x(), delta.y());
            if (dist < 1e-3) {
                continue;
            }
            const qreal restLen = m_dragRestLengths.value(follower, 95.0);
            const qreal stretch = dist - restLen;
            const QPointF unit = delta / dist;
            m_velocities.insert(follower, m_velocities.value(follower) + unit * (stretch * 0.08));
        }
        // Short-range repulsion among moving followers so neighbours stay separated.
        for (int i = 0; i < activeFollowers.size(); ++i) {
            for (int j = i + 1; j < activeFollowers.size(); ++j) {
                GraphNodeItem* a = activeFollowers.at(i);
                GraphNodeItem* b = activeFollowers.at(j);
                const QPointF diff = a->pos() - b->pos();
                const qreal dist = std::hypot(diff.x(), diff.y());
                if (dist >= 56.0) {
                    continue;
                }
                const QPointF dir = (dist > 1e-3) ? (diff / dist) : QPointF(1.0, 0.0);
                const QPointF push = dir * ((56.0 - dist) * 0.06);
                m_velocities.insert(a, m_velocities.value(a) + push);
                m_velocities.insert(b, m_velocities.value(b) - push);
            }
        }
    }

    qreal maxSpeed = 0.0;
    for (auto it = m_velocities.begin(); it != m_velocities.end(); ++it) {
        GraphNodeItem* item = it.key();
        if (item == nullptr || item == m_dragged) {
            continue;
        }
        QPointF velocity = it.value() * 0.78;
        const qreal speed = std::hypot(velocity.x(), velocity.y());
        if (speed > 24.0) {
            velocity *= (24.0 / speed);
        }
        if (velocity.manhattanLength() < 0.08) {
            velocity = QPointF();
        } else {
            item->setPos(item->pos() + velocity);
        }
        it.value() = velocity;
        maxSpeed = qMax(maxSpeed, velocity.manhattanLength());
    }

    if (m_dragged == nullptr && maxSpeed == 0.0) {
        m_velocities.clear();
        m_physicsTimer->stop();
    }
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
    for (GraphEdgeItem* edge : hovered->edges()) {
        if (!edge) {
            continue;
        }
        keep.insert(edge->sourceId());
        keep.insert(edge->targetId());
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
    if (next < 0.05 || next > 4.0) {
        event->accept();
        return;
    }
    m_zoom = next;
    scale(step, step);
    updateLabelLod();
    event->accept();
}

void GraphView::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && itemAt(event->pos()) == nullptr) {
        fitContent();
        event->accept();
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

void GraphView::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    if (m_fitPending) {
        fitContent();
    }
    layoutOverlay();
}

} // namespace miniobsidian
