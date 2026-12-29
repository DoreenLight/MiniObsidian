#pragma once

#include "contracts/VaultModels.h"
#include "ui/Theme.h"

#include <QMainWindow>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPoint;
class QScrollArea;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QTextEdit;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace miniobsidian {

class GraphView;
class NoteTab;
struct OutlineEntry;

// Owned by 王婷 (UI module).
// M2: dual themes, folder-count tree, template/daily entries, editor key habits,
// backlink pill, status bar, graph focus modes and the outline rail.
// M3: Claudian chat rail (streaming bubbles, action preview cards, settings
// dialog, prompt pills) and the tag rename entry point.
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
    void setAiConfig(const miniobsidian::AiConfig& config);
    void showAiActions(const QVector<miniobsidian::AiFileAction>& actions);
    void setTemplates(const QStringList& templateRelPaths);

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
    // M2 addition (new, non-conflicting): rename requested from the tab / tree menu.
    void renameNoteRequested(const QString& relPath, const QString& newTitle);
    // M3 additions (new, non-conflicting): Claudian settings / cancel / undo and
    // the tag rename entry point inside the tag overview rail.
    void aiConfigChanged(const miniobsidian::AiConfig& config);
    void aiCancelRequested();
    void aiUndoRequested();
    void renameTagRequested(const QString& oldTag, const QString& newTag);

private:
    void setupUi();
    void applyTheme();
    void toggleTheme();

    QWidget* createRibbon();
    QWidget* createLeftSidebar();
    QWidget* createRightPanel();
    QWidget* createFileTreePage();
    QWidget* createSearchPage();
    QWidget* createTagsPage();
    QWidget* createAiPage();
    QWidget* createCenterTabs();
    QWidget* createWelcomeTab();
    void createGraphTab();
    void setupShortcuts();

    void showLeftPanel(int page);
    void showGraphTab();
    void chooseVaultDirectory();
    void showTreeContextMenu(const QPoint& pos);
    void showTagContextMenu(const QPoint& pos);
    void createNoteInFolder(const QString& folder);
    void createNoteFromTemplate(const QString& templateRelPath);
    void rebuildTemplateMenu();
    void deleteNoteAt(const QString& relPath);
    void renameNoteAt(const QString& relPath);
    void openDailyNote();
    void closeTab(int index);
    void attachTabCloseButton(int index);
    void refreshRibbonIcons();

    void openQuickSwitcher();
    void navigateHistory(int delta);
    void recordHistory(const QString& relPath);
    void createNoteInFolderShortcut();
    void saveCurrentNote();
    void goBack();
    void goForward();

    void updateStatusBar();
    void refreshOutline();
    void refreshActiveNote();
    void showRightPage(int page);
    bool hasNoteTabs() const;
    NoteTab* noteTabAt(const QString& relPath) const;
    NoteTab* currentNoteTab() const;

    void applyAiConfigToWidgets();
    void refreshAiIcons();
    void openAiSettings();
    void sendAiInput();
    void setAiBusy(bool busy);
    void appendUserBubble(const QString& text);
    QLabel* ensureAiStreamBubble();
    void addAiActionCard(const miniobsidian::AiFileAction& action);
    void scrollAiToBottom();

    QTabWidget* m_centerTabs = nullptr;
    QSplitter* m_mainSplitter = nullptr;
    QTreeWidget* m_fileTree = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QListWidget* m_searchList = nullptr;
    QMenu* m_templateMenu = nullptr;
    QListWidget* m_tagList = nullptr;
    QListWidget* m_outgoingList = nullptr;
    QListWidget* m_backlinkList = nullptr;
    QListWidget* m_outlineList = nullptr;
    QStackedWidget* m_leftSidebarStack = nullptr;
    QTabBar* m_rightTabBar = nullptr;
    QStackedWidget* m_rightStack = nullptr;
    QWidget* m_leftSidebar = nullptr;
    QWidget* m_rightPanel = nullptr;
    QWidget* m_welcomePage = nullptr;
    QWidget* m_graphPage = nullptr;
    GraphView* m_graphView = nullptr;
    QLabel* m_vaultLabel = nullptr;
    QLabel* m_aiStatusLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QScrollArea* m_aiScroll = nullptr;
    QWidget* m_aiChatBody = nullptr;
    QVBoxLayout* m_aiChatLayout = nullptr;
    QComboBox* m_aiModeCombo = nullptr;
    QCheckBox* m_aiAutoApplyBox = nullptr;
    QCheckBox* m_aiLinkedBox = nullptr;
    QToolButton* m_aiGearButton = nullptr;
    QToolButton* m_aiUndoButton = nullptr;
    QToolButton* m_aiSendButton = nullptr;
    QTextEdit* m_aiInput = nullptr;
    QLabel* m_aiStreamLabel = nullptr;
    QDialog* m_aiSettingsDialog = nullptr;
    QLineEdit* m_aiBaseUrlEdit = nullptr;
    QLineEdit* m_aiApiKeyEdit = nullptr;
    QLineEdit* m_aiModelEdit = nullptr;
    QLineEdit* m_aiCliPathEdit = nullptr;
    QLineEdit* m_aiArgsEdit = nullptr;
    QVector<QToolButton*> m_aiChips;
    QTimer* m_searchDebounce = nullptr;
    QToolButton* m_themeButton = nullptr;
    QVector<QPair<QToolButton*, int>> m_iconButtons;
    QVector<QToolButton*> m_panelButtons;
    QVector<NoteMeta> m_allNotes;
    QHash<QString, int> m_folderCounts;
    QVector<SearchHit> m_lastHits;
    QVector<TagStat> m_lastTags;
    GraphData m_graphData;
    QString m_vaultRoot;
    QString m_activeRelPath;
    QString m_tagFilter;
    QString m_aiStreamText;
    QStringList m_templateRelPaths;
    AiConfig m_aiConfig;
    bool m_aiBusy = false;
    int m_tabSwitchGuard = 0;
    QSet<QString> m_knownNotes;
    QStringList m_history;
    int m_historyIndex = -1;
    int m_outgoingCount = 0;
    int m_incomingCount = 0;
    int m_charCount = 0;
    ThemeColors m_colors = ThemeColors::darkTheme();
};

} // namespace miniobsidian
