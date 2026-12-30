#pragma once

#include "contracts/VaultModels.h"
#include "ui/HotkeyManager.h"
#include "ui/NoteTab.h"
#include "ui/Theme.h"

#include <QDate>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

class QCheckBox;
class QComboBox;
class QDialog;
class QFrame;
class QHoverEvent;
class QJsonObject;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPoint;
class QResizeEvent;
class QScrollArea;
class QShortcut;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QTextBrowser;
class QTextEdit;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace miniobsidian {

class AiContextRing;
class AiSessionsPanel;
class BaseViewWidget;
class GraphView;
class JournalCalendarWidget;
class OutlinePanel;
class WorkspaceArea;

// Owned by 王婷 (UI module).
// M2: dual themes, folder-count tree, template/daily entries, editor key habits,
// backlink pill, status bar, graph focus modes and the outline rail.
// M3: Claudian chat rail (streaming bubbles, action preview cards, settings
// dialog, prompt pills) and the tag rename entry point.
// v2.0: live split preview, hover previews, relations rail context rows and
// unlinked mentions, graph filter options, multi-hit search tree and fuzzy
// quick switcher.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

    int splitPaneCount() const;
    QJsonObject exportWorkspaceJson() const;
    bool restoreWorkspaceJson(
        const QJsonObject& json,
        const std::function<bool(const QString&, NoteDocument*, QString*)>& loadNoteFn,
        const std::function<bool(const QString&, const QString&, BaseTableResult*)>& loadBaseFn);

public slots:
    void setVaultPath(const QString& vaultRootPath);
    void setNoteTree(const QVector<NoteMeta>& notes, const QHash<QString, int>& folderCounts);
    void openNoteTab(const NoteDocument& doc, const QString& previewMarkdown);
    QStringList openNoteRelPaths() const;
    QString activeNoteRelPath() const { return m_activeRelPath; }
    void toggleSplitModeForCurrentNote();
    void restoreWindowLayout();
    void saveWindowLayout() const;
    void setBacklinks(const QString& relPath,
                      const QVector<NoteLink>& outgoing,
                      const QVector<NoteLink>& incoming);
    void setGraphData(const GraphData& graphData);
    void setSearchHits(const QVector<SearchHit>& hits);
    void setTagStats(const QVector<TagStat>& tags);
    void setPropertyKeyStats(const QVector<QPair<QString, int>>& stats);
    void showExternalChangedBanner(const QString& relPath);
    void hideExternalChangedBanner(const QString& relPath);
    void appendAiChunk(const QString& delta);
    void setAiStatus(const QString& status);
    void setAiConfig(const miniobsidian::AiConfig& config);
    void showAiActions(const QVector<miniobsidian::AiFileAction>& actions);
    void setTemplates(const QStringList& templateRelPaths);
    void setAiTestResult(bool ok, const QString& message);
    // Claudian v2.1 / v3.0 additions (non-breaking).
    void appendAiThinkingChunk(const QString& delta);
    void appendAiToolEvent(const miniobsidian::AiToolEvent& event);
    void appendAiAppliedFileChip(const QString& relPath, const QString& label = {});
    void setAiConversationList(const QVector<QPair<QString, QString>>& sessions,
                               const QString& activeSessionId);
    void setAiSessionList(const QVector<miniobsidian::AiSessionMeta>& sessions,
                          const QString& activeSessionId);
    void loadAiConversationMessages(const QVector<miniobsidian::AiMessage>& messages);
    void prepareAiResend(const QString& prompt);
    void setAiUndoDepth(int count);
    void showAiActionDiff(const miniobsidian::AiFileAction& action,
                          const QString& existingContent);
    // v2.0 additions (see docs/V2_ARCHITECTURE.md section 4).
    void openNoteAtLine(const QString& relPath, int lineNumber, const QString& highlightTerm = {});
    void setLivePreviewMarkdown(const QString& relPath, const QString& previewMarkdown);
    void setHoverPreviewData(const miniobsidian::HoverPreviewData& data);
    void setUnlinkedMentions(const QString& relPath,
                             const QVector<miniobsidian::UnlinkedMention>& mentions);
    void setNoteHeadings(const QString& targetTitle, const QStringList& headings);
    void setEmbedContent(const QString& fromRelPath, const QString& key, const QString& markdown);
    void invalidateOpenNoteEmbeds(const QString& suffixFilter = {});
    void setGraphLoading(bool loading);
    void setVaultSyncStatus(const QString& statusText);
    void setAttachments(const QStringList& attachmentRelPaths);
    void openBaseTableTab(const miniobsidian::BaseTableResult& result);
    QVector<QPair<QString, QString>> openBaseViews() const;
    void updateOpenBaseTableTab(const miniobsidian::BaseTableResult& result);
    void togglePinCurrentTab();
    void splitCurrentTabRight();
    void splitCurrentTabDown();
    void clearWorkspaceTabs(bool addWelcome = true);
    void toggleBookmarkForNote(const QString& relPath);
    bool isNoteBookmarked(const QString& relPath) const;
    void openPeriodicNote(const QString& period);
    void openRandomNote();
    void setEditorZoom(double scale);
    double editorZoom() const { return m_editorZoom; }
    void setReadableLineLength(bool enabled);
    bool readableLineLength() const { return m_readableLineLength; }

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
    void aiTestConnectionRequested(const miniobsidian::AiConfig& config);
    void aiTestCancelRequested();
    void aiSendWithContextRequested(const QString& prompt,
                                    bool includeLinkedNotes,
                                    const QStringList& extraRelPaths);
    void aiNewConversationRequested();
    void aiSelectConversationRequested(const QString& sessionId);
    void aiRenameConversationRequested(const QString& sessionId, const QString& newTitle);
    void aiToggleArchiveConversationRequested(const QString& sessionId);
    void aiDeleteConversationRequested(const QString& sessionId);
    void aiExportConversationRequested();
    void aiRegenerateRequested();
    void aiCancelRequested();
    void aiUndoRequested();
    void renameTagRequested(const QString& oldTag, const QString& newTag);
    // v2.0 additions (see docs/V2_ARCHITECTURE.md section 4).
    void noteLineSelected(const QString& relPath, int lineNumber, const QString& highlightTerm);
    void wikilinkClickedWithAnchor(const QString& targetTitle, const QString& anchor);
    void hoverPreviewRequested(const QString& targetTitle, const QString& fromRelPath);
    void livePreviewRequested(const QString& relPath, const QString& rawContent);
    void graphOptionsChanged(const miniobsidian::GraphFilterOptions& options);
    void linkUnlinkedMentionRequested(const miniobsidian::UnlinkedMention& mention,
                                      const QString& targetTitle);
    void noteHeadingsRequested(const QString& targetTitle);
    void embedRequested(const QString& fromRelPath,
                        const QString& key,
                        const QString& target,
                        const QString& anchor);
    void createFolderRequested(const QString& relFolder);
    void renameFolderRequested(const QString& oldFolder, const QString& newFolder);
    void deleteFolderRequested(const QString& relFolder);
    void baseTableRequested(const QString& baseRelPath, const QString& viewName);
    void searchAdvancedRequested(const QString& query,
                                 const QString& tagFilter,
                                 bool caseSensitive,
                                 bool useRegex);
    void vaultReplaceRequested(const QString& findQuery,
                               const QString& replacement,
                               const QStringList& targetRelPaths,
                               bool caseSensitive,
                               bool useRegex);
    void aboutToClose();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void setupUi();
    void buildWindowControls();
    void syncWindowControlsGeometry();
    void updateMaximizeIcon();
    void updateTabCloseVisibility(QTabWidget* tabs);
    void showWordCountPopover();
    void applyTheme();
    void toggleTheme();
    void openThemeMenu();
    void selectThemeById(const QString& themeId);
    void importExternalThemeFile();

    QWidget* createRibbon();
    QWidget* createLeftSidebar();
    QWidget* createRightPanel();
    QWidget* createFileTreePage();
    QWidget* createSearchPage();
    QWidget* createTagsPage();
    QWidget* createBookmarksPage();
    QWidget* createAiPage();
    QWidget* createCenterTabs();
    QWidget* createWelcomeTab();
    void createGraphTab();
    void setupShortcuts();
    void rebuildGlobalShortcuts();
    void reloadHotkeysFromVault();
    void deleteCurrentNote();
    void gotoTabIndex(int index);

    void showLeftPanel(int page);
    void toggleLeftSidebar();
    void toggleRightPanel();
    void selectRightTopPage(int index);
    void selectRightBottomPage(int index);
    void showHelpDialog();
    void showAboutDialog();
    void openSettingsMenu();
    void showGraphTab();
    void chooseVaultDirectory();
    void showTreeContextMenu(const QPoint& pos);
    void showTagContextMenu(const QPoint& pos);
    void createNoteInFolder(const QString& folder);
    QJsonObject readObsidianAppConfig() const;
    QString defaultNewNoteFolder() const;
    bool shouldPromptBeforeDelete() const;
    void createNoteFromTemplate(const QString& templateRelPath);
    void rebuildTemplateMenu();
    void deleteNoteAt(const QString& relPath);
    void renameNoteAt(const QString& relPath);
    void createFolderIn(const QString& parentFolder);
    void renameFolderAt(const QString& oldFolder);
    void deleteFolderAt(const QString& relFolder);
    void loadBookmarksFromVault();
    void saveBookmarksToVault() const;
    void rebuildBookmarkTree();
    void emitCurrentSearch();
    void openVaultReplaceDialog();
    void revealActiveNoteInTree();
    void applyFileTreeFilter();
    void openAttachmentTab(const QString& relPath);
    void openDailyNote();
    void openJournalForDate(const QDate& date);
    void openWeeklyNoteFor(int isoYear, int isoWeek);
    void closeTab(int index);
    void closeTabInPane(QTabWidget* tabs, int index);
    void attachTabCloseButton(int index);
    void attachTabCloseButton(QTabWidget* tabs, int index);
    void configureTabWidget(QTabWidget* tabs);
    QTabWidget* primaryTabs() const;
    QTabWidget* activeTabs() const;
    QVector<QTabWidget*> allPanes() const;
    QVector<NoteTab*> allOpenNoteTabs() const;
    QTabWidget* paneForWidget(QWidget* page) const;
    void consumeWelcomePageInPane(QTabWidget* pane);
    void showTabContextMenu(QTabWidget* tabs, const QPoint& pos);
    void moveTabToPane(QTabWidget* source, int index, Qt::Orientation orientation);
    void moveTabToPrimaryPane(QTabWidget* source, int index);
    NoteTab* createNoteTabWidget(const NoteDocument& doc,
                                 const QString& previewMarkdown,
                                 QWidget* parent);
    BaseViewWidget* createBaseViewWidget(const BaseTableResult& result, QWidget* parent);
    QWidget* createGraphPageWidget(QWidget* parent);
    QWidget* createAttachmentWidget(const QString& relPath, QWidget* parent) const;
    void togglePinTab(QTabWidget* tabs, int index);
    void refreshPinBadge(QTabWidget* tabs, int index);
    void refreshRibbonIcons();

    void openQuickSwitcher();
    void openCommandPalette();
    void moveCurrentNote();
    void closeCurrentTab();
    void reopenClosedTab();
    void nextTab();
    void prevTab();
    void focusGlobalSearch();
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
    QFrame* ensureAiStreamBubbleWidget();
    void renderAiAssistantBubbleContent(QFrame* bubble);
    void addAiActionCardWithDiff(const miniobsidian::AiFileAction& action,
                                 const QString& existingContent);
    void addAiActionCard(const miniobsidian::AiFileAction& action);
    void clearAiMessages();
    void flushAiStreamRender();
    void rebuildAiContextPills();
    void addAiMentionNote(const QString& relPath);
    void maybeShowAiInputPopup();
    void acceptAiPopupItem();
    void closeAiPopup();
    void resizeAiBubbles();
    void scrollAiToBottom();
    void updateAiContextRing();

    // v2.0 helpers.
    void refreshSearchTagChip();
    void addSearchHitItem(const miniobsidian::SearchHit& hit);
    void rebuildBacklinkTree(const QVector<miniobsidian::NoteLink>& incoming);
    void rebuildUnlinkedMentions();
    void setUnlinkedExpanded(bool expanded);
    void jumpToLine(const QString& relPath, int lineNumber, const QString& term);
    void refreshCompletionData();
    void syncTabCompletion(NoteTab* tab) const;

    WorkspaceArea* m_workspace = nullptr;
    QSplitter* m_mainSplitter = nullptr;
    QTreeWidget* m_fileTree = nullptr;
    QLineEdit* m_fileFilterEdit = nullptr;
    int m_fileSortMode = 0;
    QStringList m_attachments;
    QSet<QString> m_createdFolders;
    QSet<QString> m_pinnedTabs;
    QLineEdit* m_searchEdit = nullptr;
    QToolButton* m_searchCaseBtn = nullptr;
    QToolButton* m_searchRegexBtn = nullptr;
    QComboBox* m_searchSortCombo = nullptr;
    QToolButton* m_searchPropBtn = nullptr;
    QMenu* m_searchPropMenu = nullptr;
    QWidget* m_searchReplaceRow = nullptr;
    QLineEdit* m_searchReplaceEdit = nullptr;
    QWidget* m_tagChipRow = nullptr;
    QLabel* m_tagChipLabel = nullptr;
    QTreeWidget* m_searchTree = nullptr;
    QMenu* m_templateMenu = nullptr;
    QListWidget* m_tagList = nullptr;
    QTreeWidget* m_bookmarkTree = nullptr;
    QJsonArray m_bookmarkItems;
    QListWidget* m_outgoingList = nullptr;
    QTreeWidget* m_backlinkTree = nullptr;
    QToolButton* m_unlinkedToggle = nullptr;
    QListWidget* m_unlinkedList = nullptr;
    QListWidget* m_rightTagList = nullptr;
    OutlinePanel* m_outlinePanel = nullptr;
    JournalCalendarWidget* m_journalCalendar = nullptr;
    QSplitter* m_rightSplitter = nullptr;
    QStackedWidget* m_leftSidebarStack = nullptr;
    QStackedWidget* m_rightTopStack = nullptr;
    QStackedWidget* m_rightBottomStack = nullptr;
    QVector<QToolButton*> m_rightTopButtons;
    QVector<QToolButton*> m_rightBottomButtons;
    QWidget* m_leftSidebar = nullptr;
    QWidget* m_rightPanel = nullptr;
    QFrame* m_windowRoot = nullptr;
    QWidget* m_rightTopBar = nullptr;
    QPointer<QWidget> m_primaryTabCorner;
    QWidget* m_windowControls = nullptr;
    QToolButton* m_winMinBtn = nullptr;
    QToolButton* m_winMaxBtn = nullptr;
    QToolButton* m_winCloseBtn = nullptr;
    QPointer<QTabBar> m_hoveredTabBar;
    int m_hoveredTabIndex = -1;
    QWidget* m_welcomePage = nullptr;
    QWidget* m_graphPage = nullptr;
    GraphView* m_graphView = nullptr;
    QToolButton* m_vaultButton = nullptr;
    QToolButton* m_ribbonLeftBtn = nullptr;
    QToolButton* m_ribbonRightBtn = nullptr;
    QPointer<QToolButton> m_tabRightToggleBtn;
    QLabel* m_aiStatusLabel = nullptr;
    QToolButton* m_statusBacklinksBtn = nullptr;
    QLabel* m_statusPropsLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_statusSyncLabel = nullptr;
    QScrollArea* m_aiScroll = nullptr;
    QWidget* m_aiChatBody = nullptr;
    QVBoxLayout* m_aiChatLayout = nullptr;
    QSplitter* m_aiBodySplitter = nullptr;
    AiSessionsPanel* m_aiSessionsPanel = nullptr;
    QToolButton* m_aiSessionsToggleBtn = nullptr;
    AiContextRing* m_aiContextRing = nullptr;
    QComboBox* m_aiApprovalCombo = nullptr;
    QCheckBox* m_aiLinkedBox = nullptr;
    QToolButton* m_aiGearButton = nullptr;
    QToolButton* m_aiUndoButton = nullptr;
    QToolButton* m_aiNewChatButton = nullptr;
    QToolButton* m_aiHistoryButton = nullptr;
    QToolButton* m_aiModelBadge = nullptr;
    QToolButton* m_aiSendButton = nullptr;
    QWidget* m_aiContextBar = nullptr;
    QFrame* m_aiComposerFrame = nullptr;
    QFrame* m_aiPopupCard = nullptr;
    QListWidget* m_aiPopupList = nullptr;
    QTextEdit* m_aiInput = nullptr;
    QFrame* m_aiStreamBubble = nullptr;
    QDialog* m_aiSettingsDialog = nullptr;
    QLineEdit* m_aiBaseUrlEdit = nullptr;
    QLineEdit* m_aiApiKeyEdit = nullptr;
    QLineEdit* m_aiModelEdit = nullptr;
    QToolButton* m_aiTestButton = nullptr;
    QLabel* m_aiTestStatusLabel = nullptr;
    QVector<QToolButton*> m_aiChips;
    QVector<QFrame*> m_aiAssistantBubbles;
    QVector<QPair<QString, QString>> m_aiSessions;
    QVector<AiSessionMeta> m_aiSessionMetas;
    QVector<AiMessage> m_aiLoadedMessages;
    QString m_aiActiveSessionId;
    QStringList m_aiExtraRelPaths;
    QStringList m_aiPopupValues;
    bool m_aiPopupSlashMode = false;
    int m_aiUndoDepth = 0;
    QElapsedTimer m_aiStreamTimer;
    int m_aiStreamChars = 0;
    QTimer* m_aiRenderTimer = nullptr;
    QTimer* m_searchDebounce = nullptr;
    QToolButton* m_themeButton = nullptr;
    QVector<QPair<QPointer<QToolButton>, int>> m_iconButtons;
    QVector<QToolButton*> m_panelButtons;
    QVector<NoteMeta> m_allNotes;
    QHash<QString, int> m_folderCounts;
    bool m_fileTreeInitialized = false;
    QVector<SearchHit> m_lastHits;
    QVector<TagStat> m_lastTags;
    QVector<QPair<QString, int>> m_propertyKeyStats;
    QVector<NoteLink> m_lastIncoming;
    QVector<NoteLink> m_lastOutgoing;
    QVector<UnlinkedMention> m_unlinkedMentions;
    QSet<QString> m_knownNoteTitles;
    QVector<CompletionItem> m_completionItems;
    GraphData m_graphData;
    GraphFilterOptions m_graphOptions;
    QString m_vaultRoot;
    QString m_vaultSyncStatus;
    QString m_activeRelPath;
    QString m_tagFilter;
    QString m_aiStreamText;
    QString m_aiStreamThinking;
    QStringList m_templateRelPaths;
    AiConfig m_aiConfig;
    bool m_aiBusy = false;
    bool m_unlinkedExpanded = true;
    bool m_graphLoading = false;
    int m_tabSwitchGuard = 0;
    QSet<QString> m_knownNotes;
    QStringList m_closedTabs;
    QStringList m_history;
    QHash<QDate, QString> m_journalPathByDate;
    int m_historyIndex = -1;
    int m_outgoingCount = 0;
    int m_incomingCount = 0;
    int m_charCount = 0;
    int m_wordCount = 0;
    int m_propCount = 0;
    double m_editorZoom = 1.0;
    bool m_readableLineLength = true;
    HotkeyManager m_hotkeys;
    QVector<QShortcut*> m_dynamicShortcuts;
    ThemeColors m_colors = ThemeColors::lightTheme();
};

} // namespace miniobsidian
