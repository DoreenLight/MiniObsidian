#pragma once

#include "ui/Theme.h"

#include <QJsonObject>
#include <QVector>
#include <QWidget>
#include <functional>

class QSplitter;
class QTabWidget;
class QVBoxLayout;

namespace miniobsidian {

// Recursive horizontal/vertical split workspace hosting an arbitrary tree of
// QSplitter nodes and QTabWidget leaf panes, with active-pane tracking and
// JSON layout serialization/restoration.
class WorkspaceArea : public QWidget {
    Q_OBJECT
public:
    using TabFactory = std::function<QWidget*(
        QTabWidget* pane, const QJsonObject& tabSpec, QString* outTitle, QString* outTooltip)>;
    using PostAddTabCallback = std::function<void(QTabWidget* pane, int index)>;
    using SerializeTabCallback = std::function<QJsonObject(QWidget* page)>;

    explicit WorkspaceArea(QWidget* parent = nullptr);
    ~WorkspaceArea() override = default;

    QTabWidget* primaryPane() const { return m_primaryPane; }
    QTabWidget* activePane() const;
    void setActivePane(QTabWidget* pane);

    QVector<QTabWidget*> panes() const { return m_panes; }
    int paneCount() const { return m_panes.size(); }
    QTabWidget* paneForWidget(const QWidget* page) const;

    // Splits `sourcePane` in `orientation` and returns the newly created
    // adjacent QTabWidget pane (empty; caller moves or adds tabs and notifies).
    QTabWidget* createSplitPaneFor(QTabWidget* sourcePane, Qt::Orientation orientation);

    // Removes an empty non-sole pane and collapses any single-child QSplitter.
    void pruneEmptyPane(QTabWidget* pane);

    // Removes all panes/splitters and resets back to a single empty primary pane.
    void resetToSinglePane();

    void setTheme(const ThemeColors& colors);
    void refreshPaneStyles();

    QJsonObject saveLayoutTree(const SerializeTabCallback& serializeTab) const;
    bool restoreLayoutTree(const QJsonObject& root,
                           const TabFactory& tabFactory,
                           const PostAddTabCallback& postAddTab = {});

signals:
    void paneCreated(QTabWidget* pane);
    void activePaneChanged(QTabWidget* pane);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QTabWidget* createPaneWidget(const QString& objectName, QWidget* parent);
    QString nextSplitPaneName();
    void collapseSplitterChain(QSplitter* splitter);
    QJsonObject serializeNode(const QWidget* node, const SerializeTabCallback& serializeTab) const;
    QWidget* deserializeNode(const QJsonObject& node,
                             QWidget* parent,
                             const TabFactory& tabFactory,
                             const PostAddTabCallback& postAddTab,
                             QVector<QTabWidget*>& outPanes,
                             QTabWidget*& activeCandidate,
                             int& splitSeq);

    QVBoxLayout* m_rootLayout = nullptr;
    QWidget* m_rootWidget = nullptr;
    QTabWidget* m_primaryPane = nullptr;
    QTabWidget* m_activePane = nullptr;
    QVector<QTabWidget*> m_panes;
    int m_nextSplitId = 3;
    ThemeColors m_colors = ThemeColors::lightTheme();
};

} // namespace miniobsidian
