#pragma once

#include "contracts/VaultModels.h"

#include <QMainWindow>
#include <QString>
#include <QVector>

class QLabel;
class QLineEdit;
class QListWidget;
class QPoint;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QTextEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace miniobsidian {

class GraphView;
class NoteTab;

// Owned by 王婷 (UI module).
// M1: ribbon + swappable sidebars, multi-tab edit/preview workspace,
// outgoing/backlink rail and an interactive graph canvas.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

public slots:
    void setVaultPath(const QString& vaultRootPath);
    void setNoteTree(const QVector<NoteMeta>& notes, const QHash<QString, int>& folderCounts);
    void openNoteTab(const NoteDocument& doc, const QString& previewMarkdown);
    void setBacklinks(const QString& relPath,
                      const QVector<NoteLink>& outgoing,
                      const QVector<NoteLink>& incoming);
    void setGraphData(const GraphData& graphData);
    void setSearchHits(const QVector<SearchHit>& hits);
    void setTagStats(const QVector<TagStat>& tags);
    void showExternalChangedBanner(const QString& relPath);
    void hideExternalChangedBanner(const QString& relPath);
    void appendAiChunk(const QString& delta);
    void setAiStatus(const QString& status);

signals:
    void openVaultRequested(const QString& vaultRootPath);
    void noteSelected(const QString& relPath);
    void noteSaveRequested(const QString& relPath, const QString& content);
    void createNoteRequested(const QString& relPath, const QString& templateRelPath);
    void deleteNoteRequested(const QString& relPath);
    void wikilinkClicked(const QString& targetTitle);
    void searchRequested(const QString& query, const QString& tagFilter);
    void refactorRequested(const QString& relPath,
                           int selStart,
                           int selLength,
                           const QString& newTitle);
    void reloadExternalRequested(const QString& relPath);
    void aiSendRequested(const QString& prompt, bool includeLinkedNotes);
    void aiActionApplyRequested(const miniobsidian::AiFileAction& action);

private:
    void setupUi();
    void applyObsidianDarkTheme();

    QWidget* createRibbon();
    QWidget* createLeftSidebar();
    QWidget* createRightPanel();
    QWidget* createFileTreePage();
    QWidget* createSearchPage();
    QWidget* createTagsPage();
    QWidget* createCenterTabs();
    QWidget* createWelcomeTab();
    void createGraphTab();

    void showLeftPanel(int page);
    void showGraphTab();
    void chooseVaultDirectory();
    void showTreeContextMenu(const QPoint& pos);
    void createNoteInFolder(const QString& folder);
    void deleteNoteAt(const QString& relPath);
    void closeTab(int index);
    void attachTabCloseButton(int index);
    NoteTab* noteTabAt(const QString& relPath) const;

    QTabWidget* m_centerTabs = nullptr;
    QSplitter* m_mainSplitter = nullptr;
    QTreeWidget* m_fileTree = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QListWidget* m_searchList = nullptr;
    QListWidget* m_tagList = nullptr;
    QListWidget* m_outgoingList = nullptr;
    QListWidget* m_backlinkList = nullptr;
    QStackedWidget* m_leftSidebarStack = nullptr;
    QWidget* m_leftSidebar = nullptr;
    QWidget* m_rightPanel = nullptr;
    QWidget* m_welcomePage = nullptr;
    QWidget* m_graphPage = nullptr;
    GraphView* m_graphView = nullptr;
    QLabel* m_vaultLabel = nullptr;
    QLabel* m_aiStatusLabel = nullptr;
    QTextEdit* m_aiTranscript = nullptr;
    QVector<QToolButton*> m_panelButtons;
    QString m_vaultRoot;
    GraphData m_graphData;
};

} // namespace miniobsidian
