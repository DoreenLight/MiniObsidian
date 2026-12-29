#pragma once

#include "contracts/VaultModels.h"
#include "ui/Theme.h"

#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QToolButton;

namespace miniobsidian {

// Compact circular context-window utilization indicator + percentage text
// displayed in the Claudian composer footer (matching Codex/Obsidian UI).
class AiContextRing : public QWidget {
    Q_OBJECT
public:
    explicit AiContextRing(QWidget* parent = nullptr);
    ~AiContextRing() override = default;

    void setUsage(int percent, const QString& detailTooltip);
    void setTheme(const ThemeColors& colors);
    int percent() const { return m_percent; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int m_percent = 0;
    ThemeColors m_colors = ThemeColors::lightTheme();
};

// Collapsible right-side SESSIONS sidebar for Claudian: New / Search / Archive
// quick actions, inline session filter, and Today / Past 2 weeks / Past month /
// Older grouped session list with context menu (rename, archive, export, delete).
class AiSessionsPanel : public QWidget {
    Q_OBJECT
public:
    explicit AiSessionsPanel(QWidget* parent = nullptr);
    ~AiSessionsPanel() override = default;

    void setSessions(const QVector<AiSessionMeta>& sessions, const QString& activeSessionId);
    void setTheme(const ThemeColors& colors);
    bool showingArchived() const { return m_showArchived; }

signals:
    void newSessionRequested();
    void sessionSelected(const QString& sessionId);
    void renameSessionRequested(const QString& sessionId, const QString& newTitle);
    void toggleArchiveSessionRequested(const QString& sessionId);
    void deleteSessionRequested(const QString& sessionId);
    void exportSessionRequested();

private:
    void rebuildList();
    void refreshIcons();
    void showContextMenu(const QPoint& pos);

    QToolButton* m_newBtn = nullptr;
    QToolButton* m_searchBtn = nullptr;
    QToolButton* m_archiveBtn = nullptr;
    QToolButton* m_moreBtn = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QListWidget* m_list = nullptr;

    QVector<AiSessionMeta> m_sessions;
    QString m_activeSessionId;
    bool m_showArchived = false;
    ThemeColors m_colors = ThemeColors::lightTheme();
};

} // namespace miniobsidian
