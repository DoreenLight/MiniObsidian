#include "ui/OutlinePanel.h"

#include "ui/Icons.h"

#include <QBrush>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace miniobsidian {

namespace {

bool filterOutlineItem(QTreeWidgetItem* item, const QString& needle)
{
    if (!item) {
        return false;
    }
    const bool selfMatch = needle.isEmpty()
        || item->text(0).contains(needle, Qt::CaseInsensitive);
    bool childMatch = false;
    for (int i = 0; i < item->childCount(); ++i) {
        if (filterOutlineItem(item->child(i), needle)) {
            childMatch = true;
        }
    }
    const bool visible = selfMatch || childMatch;
    item->setHidden(!visible);
    if (childMatch && !needle.isEmpty()) {
        item->setExpanded(true);
    }
    return visible;
}

QTreeWidgetItem* findDeepestItemBeforeLine(QTreeWidgetItem* item,
                                           int lineNumber,
                                           int* bestLine)
{
    if (!item) {
        return nullptr;
    }
    QTreeWidgetItem* best = nullptr;
    const int itemLine = item->data(0, Qt::UserRole).toInt();
    if (itemLine <= lineNumber && itemLine >= *bestLine) {
        *bestLine = itemLine;
        best = item;
    }
    for (int i = 0; i < item->childCount(); ++i) {
        if (QTreeWidgetItem* childBest = findDeepestItemBeforeLine(item->child(i), lineNumber, bestLine)) {
            best = childBest;
        }
    }
    return best;
}

class OutlineTreeWidget final : public QTreeWidget {
public:
    explicit OutlineTreeWidget(QWidget* parent = nullptr) : QTreeWidget(parent) {}
    void setGuideColor(const QColor& color) { m_guideColor = color; viewport()->update(); }

protected:
    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override
    {
        const int step = indentation();
        if (rect.isEmpty() || step <= 0) { return; }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        QColor guide = m_guideColor;
        guide.setAlpha(48);
        painter->setPen(QPen(guide, 1.0));
        for (int x = rect.left() + step / 2; x < rect.right() - step; x += step) {
            painter->drawLine(x, rect.top(), x, rect.bottom());
        }
        if (model() && model()->hasChildren(index)) {
            const QRect ind(qMax(rect.left(), rect.right() - step + 1), rect.top(),
                            qMin(step, rect.width()), rect.height());
            const QPointF c = ind.center();
            QColor chev = m_guideColor;
            chev.setAlpha(200);
            painter->setPen(QPen(chev, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath path;
            if (isExpanded(index)) {
                path.moveTo(c.x() - 3.2, c.y() - 1.5);
                path.lineTo(c.x(), c.y() + 2.0);
                path.lineTo(c.x() + 3.2, c.y() - 1.5);
            } else {
                path.moveTo(c.x() - 1.5, c.y() - 3.2);
                path.lineTo(c.x() + 2.0, c.y());
                path.lineTo(c.x() - 1.5, c.y() + 3.2);
            }
            painter->drawPath(path);
        }
        painter->restore();
    }

private:
    QColor m_guideColor = QColor(0x88, 0x88, 0x90);
};

} // namespace

OutlinePanel::OutlinePanel(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("OutlinePanel"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto* toolbar = new QHBoxLayout();
    toolbar->setContentsMargins(4, 2, 4, 0);
    toolbar->setSpacing(4);
    toolbar->addStretch(1);

    m_searchToggle = new QToolButton(this);
    m_searchToggle->setObjectName(QStringLiteral("IconButton"));
    m_searchToggle->setCheckable(true);
    m_searchToggle->setChecked(true);
    m_searchToggle->setFixedSize(24, 24);
    m_searchToggle->setToolTip(QStringLiteral("搜索大纲"));
    m_searchToggle->setCursor(Qt::PointingHandCursor);

    m_expandAllBtn = new QToolButton(this);
    m_expandAllBtn->setObjectName(QStringLiteral("IconButton"));
    m_expandAllBtn->setFixedSize(24, 24);
    m_expandAllBtn->setToolTip(QStringLiteral("全部展开 / 折叠"));
    m_expandAllBtn->setCursor(Qt::PointingHandCursor);

    m_collapseTopBtn = new QToolButton(this);
    m_collapseTopBtn->setObjectName(QStringLiteral("IconButton"));
    m_collapseTopBtn->setFixedSize(24, 24);
    m_collapseTopBtn->setToolTip(QStringLiteral("折叠到一级标题"));
    m_collapseTopBtn->setCursor(Qt::PointingHandCursor);

    toolbar->addWidget(m_searchToggle);
    toolbar->addWidget(m_expandAllBtn);
    toolbar->addWidget(m_collapseTopBtn);
    toolbar->addStretch(1);
    layout->addLayout(toolbar);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setObjectName(QStringLiteral("OutlineSearchInput"));
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedHeight(26);
    layout->addWidget(m_searchEdit);

    m_tree = new OutlineTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("OutlineTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setFrameShape(QFrame::NoFrame);
    m_tree->setIndentation(14);
    m_tree->setAnimated(true);
    layout->addWidget(m_tree, 1);

    connect(m_searchToggle, &QToolButton::toggled, this, [this](bool visible) {
        if (!m_searchEdit) {
            return;
        }
        m_searchEdit->setVisible(visible);
        if (visible) {
            m_searchEdit->setFocus();
        } else {
            m_searchEdit->clear();
        }
    });
    connect(m_searchEdit, &QLineEdit::textChanged, this, &OutlinePanel::applyFilter);
    connect(m_expandAllBtn, &QToolButton::clicked, this, &OutlinePanel::toggleExpandAll);
    connect(m_collapseTopBtn, &QToolButton::clicked, this, [this]() {
        if (!m_tree) {
            return;
        }
        m_tree->collapseAll();
        m_allExpanded = false;
        refreshIcons();
    });
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (item) {
            emit headingClicked(item->data(0, Qt::UserRole).toInt());
        }
    });

    refreshIcons();
}

void OutlinePanel::setEntries(const QVector<OutlineEntry>& entries)
{
    m_entries = entries;
    rebuildTree();
}

void OutlinePanel::clear()
{
    m_entries.clear();
    if (m_tree) {
        m_tree->clear();
    }
}

void OutlinePanel::setActiveLine(int lineNumber)
{
    if (!m_tree) {
        return;
    }
    int bestLine = -1;
    QTreeWidgetItem* best = nullptr;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        if (QTreeWidgetItem* cand = findDeepestItemBeforeLine(m_tree->topLevelItem(i), lineNumber, &bestLine)) {
            best = cand;
        }
    }
    if (best) {
        for (QTreeWidgetItem* p = best->parent(); p != nullptr; p = p->parent()) {
            if (!p->isExpanded()) {
                m_tree->expandItem(p);
            }
        }
        if (m_tree->currentItem() != best) {
            const QSignalBlocker blocker(m_tree);
            m_tree->setCurrentItem(best);
        }
        m_tree->scrollToItem(best);
    }
}

void OutlinePanel::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    if (auto* ot = static_cast<OutlineTreeWidget*>(m_tree)) {
        ot->setGuideColor(colors.muted);
    }
    refreshIcons();
    rebuildTree();
}

void OutlinePanel::rebuildTree()
{
    if (!m_tree) {
        return;
    }
    m_tree->clear();

    struct StackFrame {
        int level = 0;
        QTreeWidgetItem* item = nullptr;
    };
    QVector<StackFrame> stack;

    for (const OutlineEntry& entry : m_entries) {
        while (!stack.isEmpty() && stack.last().level >= entry.level) {
            stack.pop_back();
        }
        auto* item = stack.isEmpty()
            ? new QTreeWidgetItem(m_tree)
            : new QTreeWidgetItem(stack.last().item);
        item->setText(0, entry.text);
        item->setToolTip(0, entry.text);
        item->setData(0, Qt::UserRole, entry.line);
        item->setData(0, Qt::UserRole + 1, entry.level);
        item->setForeground(0, QBrush(entry.level <= 2 ? m_colors.text : m_colors.muted));
        stack.push_back({entry.level, item});
    }

    if (m_allExpanded) {
        m_tree->expandAll();
    }
    if (m_searchEdit && !m_searchEdit->text().trimmed().isEmpty()) {
        applyFilter(m_searchEdit->text());
    }
}

void OutlinePanel::applyFilter(const QString& query)
{
    if (!m_tree) {
        return;
    }
    const QString needle = query.trimmed();
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        filterOutlineItem(m_tree->topLevelItem(i), needle);
    }
}

void OutlinePanel::toggleExpandAll()
{
    if (!m_tree) {
        return;
    }
    m_allExpanded = !m_allExpanded;
    if (m_allExpanded) {
        m_tree->expandAll();
    } else {
        m_tree->collapseAll();
    }
    refreshIcons();
}

void OutlinePanel::refreshIcons()
{
    const QColor iconColor = m_colors.dark ? QColor(0x9a, 0x9a, 0x9f) : QColor(0x5f, 0x5f, 0x66);
    if (m_searchToggle) {
        m_searchToggle->setIcon(makeIcon(UiIcon::Search, iconColor));
    }
    if (m_expandAllBtn) {
        m_expandAllBtn->setIcon(makeIcon(m_allExpanded ? UiIcon::CollapseAll : UiIcon::ExpandAll, iconColor));
    }
    if (m_collapseTopBtn) {
        m_collapseTopBtn->setIcon(makeIcon(UiIcon::Collapse, iconColor));
    }
}

} // namespace miniobsidian
