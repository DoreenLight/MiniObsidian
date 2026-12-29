#pragma once

#include "ui/NoteTab.h"
#include "ui/Theme.h"

#include <QVector>
#include <QWidget>

class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace miniobsidian {

// Hierarchical, searchable outline tree matching Obsidian's top-right outline
// pane: compact icon toolbar (search toggle, expand/collapse all, fold to top),
// rounded search filter input, and nested H1..H6 heading tree.
class OutlinePanel : public QWidget {
    Q_OBJECT
public:
    explicit OutlinePanel(QWidget* parent = nullptr);
    ~OutlinePanel() override = default;

    void setEntries(const QVector<OutlineEntry>& entries);
    void setActiveLine(int lineNumber);
    void setTheme(const ThemeColors& colors);
    void clear();

signals:
    void headingClicked(int lineNumber);

private:
    void rebuildTree();
    void applyFilter(const QString& query);
    void toggleExpandAll();
    void refreshIcons();

    QToolButton* m_searchToggle = nullptr;
    QToolButton* m_expandAllBtn = nullptr;
    QToolButton* m_collapseTopBtn = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QTreeWidget* m_tree = nullptr;
    QVector<OutlineEntry> m_entries;
    ThemeColors m_colors = ThemeColors::lightTheme();
    bool m_allExpanded = true;
};

} // namespace miniobsidian
