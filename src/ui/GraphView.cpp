#include "ui/GraphView.h"

#include "ui/Icons.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QSlider>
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

void GraphNodeItem::setCustomColor(const QColor& color)
{
    if (m_customColor == color) {
        return;
    }
    m_customColor = color;
    refreshStyle();
}

void GraphNodeItem::setNodeScale(qreal scale)
{
    const qreal clamped = qBound(0.5, scale, 2.5);
    if (qFuzzyCompare(m_nodeScale, clamped)) {
        return;
    }
    m_nodeScale = clamped;
    const qreal radius = nodeRadius(m_node) * m_nodeScale;
    prepareGeometryChange();
    setRect(-radius, -radius, radius * 2.0, radius * 2.0);
    if (m_label) {
        m_label->setPos(-m_label->boundingRect().width() / 2.0, radius + 4.0);
    }
    update();
}

void GraphNodeItem::setThemeColors(const ThemeColors& colors)
{
    m_colors = colors;
    if (m_label) {
        QColor labelColor = colors.dark ? QColor(0x9a, 0x9a, 0xa0) : QColor(0x5b, 0x5b, 0x63);
        labelColor.setAlphaF(m_node.isDangling ? 0.55 : 0.9);
        m_label->setBrush(labelColor);
    }
    refreshStyle();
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

    const QColor base = m_customColor.isValid()
        ? m_customColor
        : (m_node.id.startsWith(QStringLiteral("tag:"))
               ? (m_colors.dark ? QColor(0x34, 0xd3, 0x99) : QColor(0x05, 0x96, 0x69))
               : tagColor(m_node.primaryTag, m_colors));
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

void GraphEdgeItem::setThicknessScale(qreal scale)
{
    const qreal clamped = qBound(0.4, scale, 3.5);
    if (qFuzzyCompare(m_thicknessScale, clamped)) {
        return;
    }
    m_thicknessScale = clamped;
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
    pen.setWidthF(1.0 * m_thicknessScale);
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
    m_filterPanel->setMinimumWidth(210);
    auto* panelLayout = new QVBoxLayout(m_filterPanel);
    panelLayout->setContentsMargins(8, 6, 8, 6);
    panelLayout->setSpacing(4);

    auto addSectionTitle = [&](const QString& text) {
        auto* lbl = new QLabel(text, m_filterPanel);
        lbl->setStyleSheet(QStringLiteral("font-size:10px; font-weight:600; opacity:0.75;"));
        panelLayout->addWidget(lbl);
    };

    addSectionTitle(QStringLiteral("过滤"));
    m_filterEdit = new QLineEdit(m_filterPanel);
    m_filterEdit->setObjectName(QStringLiteral("GraphFilterInput"));
    m_filterEdit->setPlaceholderText(QStringLiteral("过滤 (#tag / path:)"));
    m_filterEdit->setFixedHeight(22);
    panelLayout->addWidget(m_filterEdit);

    m_orphanBox = new QCheckBox(QStringLiteral("孤立节点"), m_filterPanel);
    m_orphanBox->setObjectName(QStringLiteral("GraphToggle"));
    m_orphanBox->setChecked(true);
    m_danglingBox = new QCheckBox(QStringLiteral("悬空引用"), m_filterPanel);
    m_danglingBox->setObjectName(QStringLiteral("GraphToggle"));
    m_danglingBox->setChecked(true);
    m_tagsBox = new QCheckBox(QStringLiteral("显示标签节点"), m_filterPanel);
    m_tagsBox->setObjectName(QStringLiteral("GraphToggle"));
    m_tagsBox->setChecked(false);
    panelLayout->addWidget(m_orphanBox);
    panelLayout->addWidget(m_danglingBox);
    panelLayout->addWidget(m_tagsBox);

    addSectionTitle(QStringLiteral("分组着色"));
    m_colorGroupList = new QListWidget(m_filterPanel);
    m_colorGroupList->setMaximumHeight(68);
    panelLayout->addWidget(m_colorGroupList);
    auto* groupBtns = new QHBoxLayout();
    groupBtns->setContentsMargins(0, 0, 0, 0);
    groupBtns->setSpacing(4);
    auto* addGroupBtn = new QToolButton(m_filterPanel);
    addGroupBtn->setObjectName(QStringLiteral("GraphPill"));
    addGroupBtn->setText(QStringLiteral("+ 添加分组"));
    auto* delGroupBtn = new QToolButton(m_filterPanel);
    delGroupBtn->setObjectName(QStringLiteral("GraphPill"));
    delGroupBtn->setText(QStringLiteral("移除"));
    groupBtns->addWidget(addGroupBtn);
    groupBtns->addWidget(delGroupBtn);
    groupBtns->addStretch(1);
    panelLayout->addLayout(groupBtns);

    addSectionTitle(QStringLiteral("显示"));
    m_arrowBox = new QCheckBox(QStringLiteral("显示方向箭头"), m_filterPanel);
    m_arrowBox->setObjectName(QStringLiteral("GraphToggle"));
    panelLayout->addWidget(m_arrowBox);

    auto makeSliderRow = [&](const QString& label, int minVal, int maxVal, int initVal) {
        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);
        auto* lbl = new QLabel(label, m_filterPanel);
        lbl->setFixedWidth(56);
        lbl->setStyleSheet(QStringLiteral("font-size:11px;"));
        auto* slider = new QSlider(Qt::Horizontal, m_filterPanel);
        slider->setRange(minVal, maxVal);
        slider->setValue(initVal);
        row->addWidget(lbl);
        row->addWidget(slider, 1);
        panelLayout->addLayout(row);
        return slider;
    };

    m_nodeSizeSlider = makeSliderRow(QStringLiteral("节点大小"), 50, 220, 100);
    m_linkThicknessSlider = makeSliderRow(QStringLiteral("连线粗细"), 40, 300, 100);
    m_textFadeSlider = makeSliderRow(QStringLiteral("文字淡出"), 15, 120, 45);

    addSectionTitle(QStringLiteral("受力"));
    m_centerSlider = makeSliderRow(QStringLiteral("向心力"), 20, 300, 100);
    m_repelSlider = makeSliderRow(QStringLiteral("斥力"), 30, 300, 100);
    m_linkDistSlider = makeSliderRow(QStringLiteral("连线长度"), 40, 250, 100);

    auto* resetBtn = new QToolButton(m_filterPanel);
    resetBtn->setObjectName(QStringLiteral("GraphResetButton"));
    resetBtn->setText(QStringLiteral("重置默认"));
    resetBtn->setToolTip(QStringLiteral("恢复默认图谱过滤、显示、配色分组与受力参数"));
    resetBtn->setCursor(Qt::PointingHandCursor);
    connect(resetBtn, &QToolButton::clicked, this, &GraphView::resetOptionsToDefaults);
    panelLayout->addWidget(resetBtn, 0, Qt::AlignRight);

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
    connect(m_tagsBox, &QCheckBox::toggled, this, [this](bool) { updateOptionsFromOverlay(); });

    connect(addGroupBtn, &QToolButton::clicked, this, [this]() {
        bool ok = false;
        const QString query = QInputDialog::getText(
            this, QStringLiteral("添加配色分组"), QStringLiteral("匹配条件 (#标签 / path:目录 / 关键词):"),
            QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || query.isEmpty()) {
            return;
        }
        const QColor color = QColorDialog::getColor(QColor(0x7c, 0x3a, 0xed), this, QStringLiteral("选择节点颜色"));
        if (!color.isValid()) {
            return;
        }
        m_options.colorGroups.push_back(GraphColorGroup{query, color.name()});
        rebuildColorGroupList();
        applyVisualOptionsInPlace();
        saveGraphConfig();
    });
    connect(delGroupBtn, &QToolButton::clicked, this, [this]() {
        if (!m_colorGroupList) {
            return;
        }
        const int row = m_colorGroupList->currentRow();
        if (row >= 0 && row < m_options.colorGroups.size()) {
            m_options.colorGroups.removeAt(row);
            rebuildColorGroupList();
            applyVisualOptionsInPlace();
            saveGraphConfig();
        }
    });

    connect(m_arrowBox, &QCheckBox::toggled, this, [this](bool checked) {
        m_showArrow = checked;
        applyVisualOptionsInPlace();
        saveGraphConfig();
    });
    connect(m_nodeSizeSlider, &QSlider::valueChanged, this, [this](int val) {
        m_options.nodeSizeScale = val / 100.0;
        applyVisualOptionsInPlace();
        saveGraphConfig();
    });
    connect(m_linkThicknessSlider, &QSlider::valueChanged, this, [this](int val) {
        m_options.linkThickness = val / 100.0;
        applyVisualOptionsInPlace();
        saveGraphConfig();
    });
    connect(m_textFadeSlider, &QSlider::valueChanged, this, [this](int val) {
        m_options.textFadeThreshold = val / 100.0;
        updateLabelLod();
        saveGraphConfig();
    });

    auto onForceChanged = [this](int) {
        if (m_centerSlider) {
            m_options.centerStrength = m_centerSlider->value() / 100.0;
        }
        if (m_repelSlider) {
            m_options.repelStrength = m_repelSlider->value() / 100.0;
        }
        if (m_linkDistSlider) {
            m_options.linkDistance = m_linkDistSlider->value() / 100.0;
        }
        saveGraphConfig();
        if (m_filterDebounce) {
            m_filterDebounce->start();
        }
    };
    connect(m_centerSlider, &QSlider::valueChanged, this, onForceChanged);
    connect(m_repelSlider, &QSlider::valueChanged, this, onForceChanged);
    connect(m_linkDistSlider, &QSlider::valueChanged, this, onForceChanged);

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
    if (m_tagsBox) {
        const QSignalBlocker blocker(m_tagsBox);
        m_tagsBox->setChecked(m_options.showTags);
    }
    if (m_arrowBox) {
        const QSignalBlocker blocker(m_arrowBox);
        m_arrowBox->setChecked(m_showArrow);
    }
    if (m_nodeSizeSlider) {
        const QSignalBlocker blocker(m_nodeSizeSlider);
        m_nodeSizeSlider->setValue(qRound(m_options.nodeSizeScale * 100.0));
    }
    if (m_linkThicknessSlider) {
        const QSignalBlocker blocker(m_linkThicknessSlider);
        m_linkThicknessSlider->setValue(qRound(m_options.linkThickness * 100.0));
    }
    if (m_textFadeSlider) {
        const QSignalBlocker blocker(m_textFadeSlider);
        m_textFadeSlider->setValue(qRound(m_options.textFadeThreshold * 100.0));
    }
    if (m_centerSlider) {
        const QSignalBlocker blocker(m_centerSlider);
        m_centerSlider->setValue(qRound(m_options.centerStrength * 100.0));
    }
    if (m_repelSlider) {
        const QSignalBlocker blocker(m_repelSlider);
        m_repelSlider->setValue(qRound(m_options.repelStrength * 100.0));
    }
    if (m_linkDistSlider) {
        const QSignalBlocker blocker(m_linkDistSlider);
        m_linkDistSlider->setValue(qRound(m_options.linkDistance * 100.0));
    }
    rebuildColorGroupList();
}

void GraphView::updateOptionsFromOverlay()
{
    const bool local = m_hopButtons.size() == 3
        && (m_hopButtons[0]->isChecked() || m_hopButtons[1]->isChecked()
            || m_hopButtons[2]->isChecked());
    const bool nextLocal = local && !m_activeRelPath.isEmpty();
    if (nextLocal != m_localMode) {
        m_fitPending = true;
    }
    m_localMode = nextLocal;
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
    if (m_tagsBox) {
        m_options.showTags = m_tagsBox->isChecked();
    }
    syncOverlay();
    saveGraphConfig();
    if (receivers(SIGNAL(graphOptionsChanged(miniobsidian::GraphFilterOptions))) == 0) {
        rebuild();
    }
    emit graphOptionsChanged(m_options);
}

void GraphView::applyVisualOptionsInPlace()
{
    for (auto it = m_nodeItems.cbegin(); it != m_nodeItems.cend(); ++it) {
        if (GraphNodeItem* item = it.value()) {
            item->setCustomColor(resolveNodeColor(item->node()));
            item->setNodeScale(m_options.nodeSizeScale);
        }
    }
    for (GraphEdgeItem* edge : m_edgeItems) {
        if (edge) {
            edge->setShowArrow(m_showArrow);
            edge->setThicknessScale(m_options.linkThickness);
        }
    }
    updateLabelLod();
}

void GraphView::resetOptionsToDefaults()
{
    const QString center = m_options.centerRelPath;
    m_options = GraphFilterOptions{};
    m_options.centerRelPath = m_localMode ? center : QString();
    m_showArrow = false;
    syncOverlay();
    applyVisualOptionsInPlace();
    saveGraphConfig();
    if (receivers(SIGNAL(graphOptionsChanged(miniobsidian::GraphFilterOptions))) == 0) {
        rebuild();
    }
    emit graphOptionsChanged(m_options);
}

QColor GraphView::resolveNodeColor(const GraphNode& node) const
{
    auto stripQuotes = [](QString s) {
        s = s.trimmed();
        if (s.size() >= 2
            && ((s.front() == u'"' && s.back() == u'"')
                || (s.front() == u'\'' && s.back() == u'\''))) {
            s = s.mid(1, s.size() - 2).trimmed();
        }
        return s;
    };

    for (const GraphColorGroup& group : m_options.colorGroups) {
        const QString q = group.query.trimmed();
        if (q.isEmpty() || group.colorHex.trimmed().isEmpty()) {
            continue;
        }
        bool matched = false;
        if (q.startsWith(QLatin1Char('#'))
            || q.startsWith(QStringLiteral("tag:"), Qt::CaseInsensitive)) {
            QString tag = q.startsWith(QLatin1Char('#')) ? q.mid(1) : q.mid(4);
            tag = stripQuotes(tag);
            if (tag.startsWith(QLatin1Char('#'))) {
                tag = tag.mid(1).trimmed();
            }
            if (!tag.isEmpty()) {
                matched = (node.primaryTag.compare(tag, Qt::CaseInsensitive) == 0);
                if (!matched) {
                    for (const QString& nt : node.tags) {
                        if (nt.compare(tag, Qt::CaseInsensitive) == 0) {
                            matched = true;
                            break;
                        }
                    }
                }
            }
        } else if (q.startsWith(QStringLiteral("path:"), Qt::CaseInsensitive)) {
            const QString prefix = stripQuotes(q.mid(5));
            matched = (!prefix.isEmpty()
                       && node.relPath.startsWith(prefix, Qt::CaseInsensitive));
        } else {
            matched = node.title.contains(q, Qt::CaseInsensitive)
                || node.relPath.contains(q, Qt::CaseInsensitive);
        }
        if (matched) {
            const QColor c(group.colorHex);
            if (c.isValid()) {
                return c;
            }
        }
    }
    return QColor();
}

void GraphView::rebuildColorGroupList()
{
    if (!m_colorGroupList) {
        return;
    }
    m_colorGroupList->clear();
    for (const GraphColorGroup& group : m_options.colorGroups) {
        auto* item = new QListWidgetItem(
            QStringLiteral("● %1 (%2)").arg(group.query, group.colorHex),
            m_colorGroupList);
        const QColor c(group.colorHex);
        if (c.isValid()) {
            item->setForeground(c);
        }
    }
}

void GraphView::setVaultRoot(const QString& vaultRoot)
{
    if (m_vaultRoot == vaultRoot) {
        return;
    }
    m_vaultRoot = vaultRoot;
    loadGraphConfig();
    syncOverlay();
    applyVisualOptionsInPlace();
}

void GraphView::loadGraphConfig()
{
    if (m_vaultRoot.isEmpty()) {
        return;
    }
    bool fromNativeObsidian = false;
    QFile f(QDir(m_vaultRoot).filePath(QStringLiteral(".miniobsidian/graph.json")));
    if (!f.open(QIODevice::ReadOnly)) {
        f.setFileName(QDir(m_vaultRoot).filePath(QStringLiteral(".obsidian/graph.json")));
        if (!f.open(QIODevice::ReadOnly)) {
            return;
        }
        fromNativeObsidian = true;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject obj = doc.object();
    if (obj.contains(QStringLiteral("showTags"))) {
        m_options.showTags = obj.value(QStringLiteral("showTags")).toBool(false);
    }
    if (obj.contains(QStringLiteral("showArrow"))) {
        m_showArrow = obj.value(QStringLiteral("showArrow")).toBool(false);
    }
    if (obj.contains(QStringLiteral("textFadeMultiplier"))) {
        const double raw = obj.value(QStringLiteral("textFadeMultiplier")).toDouble(0.45);
        if (fromNativeObsidian && (raw <= 0.0 || raw > 1.5)) {
            m_options.textFadeThreshold = qBound(0.15, 0.45 + raw * 0.12, 1.5);
        } else {
            m_options.textFadeThreshold = qBound(0.15, raw, 1.5);
        }
    }
    if (obj.contains(QStringLiteral("nodeSizeMultiplier"))) {
        m_options.nodeSizeScale =
            qBound(0.5, obj.value(QStringLiteral("nodeSizeMultiplier")).toDouble(1.0), 2.5);
    }
    if (obj.contains(QStringLiteral("lineSizeMultiplier"))) {
        m_options.linkThickness =
            qBound(0.4, obj.value(QStringLiteral("lineSizeMultiplier")).toDouble(1.0), 3.0);
    }
    if (obj.contains(QStringLiteral("centerStrength"))) {
        m_options.centerStrength =
            qBound(0.2, obj.value(QStringLiteral("centerStrength")).toDouble(1.0), 3.0);
    }
    if (obj.contains(QStringLiteral("repelStrength"))) {
        const double raw = obj.value(QStringLiteral("repelStrength")).toDouble(1.0);
        const double scaled = (raw > 3.5) ? (raw / 10.0) : raw;
        m_options.repelStrength = qBound(0.3, scaled, 3.0);
    }
    if (obj.contains(QStringLiteral("linkDistance"))) {
        const double raw = obj.value(QStringLiteral("linkDistance")).toDouble(1.0);
        const double scaled = (raw > 10.0) ? (raw / 250.0) : raw;
        m_options.linkDistance = qBound(0.4, scaled, 2.5);
    }
    if (obj.contains(QStringLiteral("colorGroups"))) {
        m_options.colorGroups.clear();
        const QJsonArray arr = obj.value(QStringLiteral("colorGroups")).toArray();
        for (const QJsonValue& val : arr) {
            const QJsonObject go = val.toObject();
            const QString query = go.value(QStringLiteral("query")).toString().trimmed();
            QString hex = go.value(QStringLiteral("colorHex")).toString().trimmed();
            if (hex.isEmpty() && go.value(QStringLiteral("color")).isObject()) {
                const QJsonValue rgbVal = go.value(QStringLiteral("color")).toObject().value(QStringLiteral("rgb"));
                if (!rgbVal.isUndefined() && !rgbVal.isNull()) {
                    const int rgb = rgbVal.toInt(0);
                    if (rgb >= 0) {
                        hex = QColor::fromRgb(0xFF000000u | static_cast<QRgb>(rgb & 0xFFFFFF)).name();
                    }
                }
            }
            if (!query.isEmpty() && !hex.isEmpty()) {
                m_options.colorGroups.push_back(GraphColorGroup{query, hex});
            }
        }
    }
}

void GraphView::saveGraphConfig() const
{
    if (m_vaultRoot.isEmpty()) {
        return;
    }
    QJsonObject obj;
    QFile rf(QDir(m_vaultRoot).filePath(QStringLiteral(".miniobsidian/graph.json")));
    if (rf.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(rf.readAll());
        if (doc.isObject()) {
            obj = doc.object();
        }
        rf.close();
    }
    obj.insert(QStringLiteral("showTags"), m_options.showTags);
    obj.insert(QStringLiteral("showArrow"), m_showArrow);
    obj.insert(QStringLiteral("textFadeMultiplier"), m_options.textFadeThreshold);
    obj.insert(QStringLiteral("nodeSizeMultiplier"), m_options.nodeSizeScale);
    obj.insert(QStringLiteral("lineSizeMultiplier"), m_options.linkThickness);
    obj.insert(QStringLiteral("centerStrength"), m_options.centerStrength);
    obj.insert(QStringLiteral("repelStrength"), m_options.repelStrength);
    obj.insert(QStringLiteral("linkDistance"), m_options.linkDistance);
    QJsonArray groups;
    for (const GraphColorGroup& g : m_options.colorGroups) {
        QJsonObject go;
        go.insert(QStringLiteral("query"), g.query);
        go.insert(QStringLiteral("colorHex"), g.colorHex);
        groups.append(go);
    }
    obj.insert(QStringLiteral("colorGroups"), groups);

    QDir(m_vaultRoot).mkpath(QStringLiteral(".miniobsidian"));
    QFile wf(QDir(m_vaultRoot).filePath(QStringLiteral(".miniobsidian/graph.json")));
    if (wf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        wf.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    }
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
    for (GraphNodeItem* item : m_nodeItems) {
        if (item) {
            item->setThemeColors(colors);
        }
    }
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
        if (receivers(SIGNAL(graphOptionsChanged(miniobsidian::GraphFilterOptions))) == 0) {
            rebuild();
        }
        emit graphOptionsChanged(m_options);
    }
}

void GraphView::setLocalMode(bool local)
{
    const bool nextLocal = local && !m_activeRelPath.isEmpty();
    if (nextLocal != m_localMode) {
        m_fitPending = true;
    }
    m_localMode = nextLocal;
    m_options.centerRelPath = m_localMode ? m_activeRelPath : QString();
    if (m_localMode && m_options.maxHops < 1) {
        m_options.maxHops = 1;
    }
    syncOverlay();
    if (receivers(SIGNAL(graphOptionsChanged(miniobsidian::GraphFilterOptions))) == 0) {
        rebuild();
    }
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
    if (!m_data.nodes.isEmpty()) {
        rebuild();
    }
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
    for (const QString& tag : node.tags) {
        if (tag.contains(filter, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

void GraphView::rebuild()
{
    const bool hadItems = !m_nodeItems.isEmpty();
    const QTransform savedTransform = transform();
    const QPointF savedCenter = hadItems
        ? mapToScene(viewport()->rect().center())
        : QPointF();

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
        item->setCustomColor(resolveNodeColor(node));
        item->setNodeScale(m_options.nodeSizeScale);
        item->setActive(!m_activeRelPath.isEmpty() && node.relPath == m_activeRelPath);
        m_scene->addItem(item);
        m_nodeItems.insert(node.id, item);

        item->setActivatedHandler([this, node]() {
            if (node.isDangling) {
                emit wikilinkClicked(node.title);
            } else if (node.id.startsWith(QStringLiteral("tag:"))) {
                emit tagNodeClicked(node.id.mid(4));
            } else if (!node.relPath.isEmpty()) {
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
        edgeItem->setThicknessScale(m_options.linkThickness);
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

    if (!hadItems || m_fitPending) {
        resetTransform();
        m_zoom = 1.0;
        m_fitPending = true;
        fitContent();
    } else {
        setTransform(savedTransform);
        centerOn(savedCenter);
        m_zoom = transform().m11();
    }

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
    const qreal threshold = qBound(0.15, m_options.textFadeThreshold, 1.5);
    for (GraphNodeItem* item : m_nodeItems) {
        qreal opacity = 1.0;
        if (zoom < threshold) {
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
