#pragma once

#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"
#include "contracts/INoteRepository.h"

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVector>
#include <atomic>
#include <memory>

namespace miniobsidian {

class MainWindow;

// Owned by 肖子翎 (Integration Lead).
// Glues MainWindow <-> INoteRepository <-> IKnowledgeEngine <-> IAiBackend.
class AppController : public QObject {
    Q_OBJECT
public:
    AppController(std::unique_ptr<INoteRepository> repo,
                  std::unique_ptr<IKnowledgeEngine> engine,
                  MainWindow* window,
                  QObject* parent = nullptr);
    ~AppController() override;

    void setAiBackend(std::unique_ptr<IAiBackend> backend);
    void setAiConfig(const AiConfig& config, bool persist = false);
    AiConfig aiConfig() const { return m_aiConfig; }
    void cancelAiRequest();

    void setSaveDebounceMs(int ms) { m_saveDebounceMs = qMax(0, ms); m_saveDebounceTimer.setInterval(m_saveDebounceMs); }
    void setSearchDebounceMs(int ms) { m_searchDebounceMs = qMax(0, ms); m_searchDebounceTimer.setInterval(m_searchDebounceMs); }
    void setGraphDebounceMs(int ms) { m_graphDebounceMs = qMax(0, ms); m_graphDebounceTimer.setInterval(m_graphDebounceMs); }
    void setGraphFilterOptions(const GraphFilterOptions& options) { m_graphOptions = options; }
    GraphFilterOptions graphFilterOptions() const { return m_graphOptions; }
    void requestGraphRefresh(bool immediate = true);
    bool isGraphDirty() const { return m_graphDirty; }

    void flushPendingSaves();
    QStringList syncVaultFromDisk(bool checkExternalBanner = true);
    bool undoLastAiAction();
    void restoreLastWorkspace();
    void saveWorkspaceState() const;

    QString activeRelPath() const { return m_activeRelPath; }
    bool isNoteDirty(const QString& relPath) const;
    QString executeAiToolCall(const QString& toolName,
                              const QJsonObject& args,
                              QVector<AiFileAction>* proposedActions) const;

    static QString sanitizeRelativeNotePath(const QString& rawPathOrTitle,
                                            const QString& defaultFolder = {});

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void vaultSynced(const QStringList& changedPaths);
    void noteOpened(const QString& relPath);
    void noteSaved(const QString& relPath);
    void externalConflictDetected(const QString& relPath);
    void externalAutoReloaded(const QString& relPath);
    void aiActionsReady(const QVector<miniobsidian::AiFileAction>& actions);
    void errorOccurred(const QString& message);
    void graphLayoutReady(const miniobsidian::GraphData& graph);
    void livePreviewReady(const QString& relPath, const QString& previewMarkdown);
    void hoverPreviewReady(const miniobsidian::HoverPreviewData& data);
    void unlinkedMentionsReady(const QString& relPath,
                               const QVector<miniobsidian::UnlinkedMention>& mentions);
    void noteHeadingsReady(const QString& targetTitle, const QStringList& headings);
    void noteLineNavigationRequested(const QString& relPath,
                                     int lineNumber,
                                     const QString& highlightTerm);
    void searchHitsReady(const QVector<miniobsidian::SearchHit>& hits);

public slots:
    void onNoteLineSelected(const QString& relPath,
                            int lineNumber,
                            const QString& highlightTerm = {});
    void onWikilinkClickedWithAnchor(const QString& targetTitle, const QString& anchor);
    void onHoverPreviewRequested(const QString& targetTitle, const QString& fromRelPath);
    void onLivePreviewRequested(const QString& relPath, const QString& rawContent);
    void onGraphOptionsChanged(const miniobsidian::GraphFilterOptions& options);
    void onLinkUnlinkedMentionRequested(const miniobsidian::UnlinkedMention& mention,
                                        const QString& targetTitle);
    void onNoteHeadingsRequested(const QString& targetTitle);
    void onEmbedRequested(const QString& fromRelPath,
                          const QString& key,
                          const QString& target,
                          const QString& anchor);

private slots:
    void onOpenVaultRequested(const QString& vaultRootPath);
    void onNoteSelected(const QString& relPath);
    void onNoteSaveRequested(const QString& relPath, const QString& content);
    void onCreateNoteRequested(const QString& relPath, const QString& templateRelPath);
    void onRenameNoteRequested(const QString& oldRelPath, const QString& newTitle);
    void onDeleteNoteRequested(const QString& relPath);
    void onCreateFolderRequested(const QString& relFolder);
    void onRenameFolderRequested(const QString& oldFolder, const QString& newFolder);
    void onDeleteFolderRequested(const QString& relFolder);
    void onBaseTableRequested(const QString& baseRelPath, const QString& viewName);
    void onWikilinkClicked(const QString& targetTitle);
    void onSearchRequested(const QString& query, const QString& tagFilter);
    void onSearchAdvancedRequested(const QString& query,
                                   const QString& tagFilter,
                                   bool caseSensitive,
                                   bool useRegex);
    void onVaultReplaceRequested(const QString& findQuery,
                                 const QString& replacement,
                                 const QStringList& targetRelPaths,
                                 bool caseSensitive,
                                 bool useRegex);
    void onRefactorRequested(const QString& relPath,
                             int selStart,
                             int selLength,
                             const QString& newTitle);
    void onReloadExternalRequested(const QString& relPath);
    void onWatcherTriggered();
    void onAiSendRequested(const QString& prompt, bool includeLinkedNotes);
    void onAiSendWithContextRequested(const QString& prompt,
                                      bool includeLinkedNotes,
                                      const QStringList& extraRelPaths);
    void onAiNewConversationRequested();
    void onAiSelectConversationRequested(const QString& sessionId);
    void onAiRenameConversationRequested(const QString& sessionId, const QString& newTitle);
    void onAiToggleArchiveConversationRequested(const QString& sessionId);
    void onAiDeleteConversationRequested(const QString& sessionId);
    void onAiExportConversationRequested();
    void onAiRegenerateRequested();
    void onAiTestConnectionRequested(const miniobsidian::AiConfig& config);
    void cancelAiConnectionTest();
    void onAiActionApplyRequested(const miniobsidian::AiFileAction& action);
    void onRenameTagRequested(const QString& oldTag, const QString& newTag);
    void executePendingSearch();
    void dispatchAsyncGraphRecompute();

private:
    struct UndoSnapshot {
        QString relPath;
        bool existed = false;
        QString previousContent;
    };

    struct AiConversation {
        QString id;
        QString title;
        qint64 updatedAtMs = 0;
        bool archived = false;
        QVector<AiMessage> messages;
    };

    void connectWindowSignals();
    void connectAiBackendSignals(IAiBackend* backend);
    QString sessionsStoragePath() const;
    IAiBackend* activeAiBackend() const;
    AiConversation& ensureActiveAiConversation();
    void syncAiConversationsToWindow();
    void loadAiConversations();
    void saveAiConversations() const;
    bool saveNoteImmediate(const QString& relPath, const QString& content);
    bool buildDisplayNote(const QString& relPath, NoteDocument* outDoc, QString* outPreviewMd) const;
    void openAndRenderNote(const QString& relPath);
    QString workspaceStoragePath() const;
    void saveVaultWorkspaceJson() const;
    bool restoreVaultWorkspaceJson();
    QString expandBaseEmbeds(const QString& markdown, const QString& contextRelPath) const;
    void refreshVaultViews(bool structureChanged = true, bool immediateGraph = false);
    void refreshOpenBaseViews();
    void refreshActiveBacklinks(const QString& relPath);
    void scheduleAsyncGraphRecompute(int delayMs);
    void onAsyncGraphLayoutFinished(quint64 generation, const GraphData& graph);
    void rebuildFileWatcher();
    void suppressWatcherTemporarily(int ms = 450);
    int findHeadingLine(const QString& relPath,
                        const QString& anchor,
                        const QString& fallbackContent = {}) const;
    QStringList collectHeadingTexts(const QString& relPath) const;

    std::unique_ptr<INoteRepository> m_repo;
    std::shared_ptr<IKnowledgeEngine> m_engine;
    std::unique_ptr<IAiBackend> m_httpBackend;
    std::unique_ptr<IAiBackend> m_customBackend;
    std::unique_ptr<IAiBackend> m_testBackend;
    QTimer m_testTimeoutTimer;
    QElapsedTimer m_testElapsedTimer;
    MainWindow* m_window = nullptr;

    AiConfig m_aiConfig;
    QTimer m_saveDebounceTimer;
    int m_saveDebounceMs = 500;
    QTimer m_searchDebounceTimer;
    int m_searchDebounceMs = 0;
    QString m_pendingSearchQuery;
    QString m_pendingSearchTag;
    bool m_pendingSearchCase = false;
    bool m_pendingSearchRegex = false;

    QThreadPool m_graphPool;
    std::shared_ptr<std::atomic<quint64>> m_graphGeneration;
    QTimer m_graphDebounceTimer;
    int m_graphDebounceMs = 600;
    GraphFilterOptions m_graphOptions;
    bool m_graphDirty = false;

    QFileSystemWatcher m_fileWatcher;
    QTimer m_watcherDebounceTimer;
    qint64 m_suppressWatcherUntilMs = 0;

    QString m_lastLivePreviewPath;
    QString m_lastLivePreviewRaw;

    QString m_activeRelPath;
    QHash<QString, qint64> m_loadedMtimeMs;
    QSet<QString> m_dirtyNotes;
    QHash<QString, QString> m_pendingSaves;
    QVector<UndoSnapshot> m_undoSnapshots;
    QVector<AiConversation> m_aiConversations;
    QString m_activeAiSessionId;
    QString m_lastAiPrompt;
    bool m_lastAiIncludeLinked = true;
    QStringList m_lastAiExtraPaths;
};

} // namespace miniobsidian
