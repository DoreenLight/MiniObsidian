#pragma once

#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"
#include "contracts/INoteRepository.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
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
    ~AppController() override = default;

    void setAiBackend(std::unique_ptr<IAiBackend> backend);
    void setAiConfig(const AiConfig& config, bool persist = false);
    AiConfig aiConfig() const;
    void cancelAiRequest();

    void setSaveDebounceMs(int ms);
    void setSearchDebounceMs(int ms);
    void flushPendingSaves();
    QStringList syncVaultFromDisk(bool checkExternalBanner = true);
    bool undoLastAiAction();

    QString activeRelPath() const;
    bool isNoteDirty(const QString& relPath) const;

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

private slots:
    void onOpenVaultRequested(const QString& vaultRootPath);
    void onNoteSelected(const QString& relPath);
    void onNoteSaveRequested(const QString& relPath, const QString& content);
    void onCreateNoteRequested(const QString& relPath, const QString& templateRelPath);
    void onRenameNoteRequested(const QString& oldRelPath, const QString& newTitle);
    void onDeleteNoteRequested(const QString& relPath);
    void onWikilinkClicked(const QString& targetTitle);
    void onSearchRequested(const QString& query, const QString& tagFilter);
    void onRefactorRequested(const QString& relPath,
                             int selStart,
                             int selLength,
                             const QString& newTitle);
    void onReloadExternalRequested(const QString& relPath);
    void onAiSendRequested(const QString& prompt, bool includeLinkedNotes);
    void onAiActionApplyRequested(const miniobsidian::AiFileAction& action);
    void onRenameTagRequested(const QString& oldTag, const QString& newTag);
    void executePendingSearch();

private:
    struct UndoSnapshot {
        QString relPath;
        bool existed = false;
        QString previousContent;
    };

    void connectWindowSignals();
    void connectAiBackendSignals(IAiBackend* backend);
    IAiBackend* activeAiBackend() const;
    bool saveNoteImmediate(const QString& relPath, const QString& content);
    void openAndRenderNote(const QString& relPath);
    void refreshVaultViews();
    void refreshActiveBacklinks(const QString& relPath);

    std::unique_ptr<INoteRepository> m_repo;
    std::unique_ptr<IKnowledgeEngine> m_engine;
    std::unique_ptr<IAiBackend> m_httpBackend;
    std::unique_ptr<IAiBackend> m_cliBackend;
    std::unique_ptr<IAiBackend> m_customBackend;
    MainWindow* m_window = nullptr;

    AiConfig m_aiConfig;
    QTimer m_saveDebounceTimer;
    int m_saveDebounceMs = 500;
    QTimer m_searchDebounceTimer;
    int m_searchDebounceMs = 180;
    QString m_pendingSearchQuery;
    QString m_pendingSearchTag;

    QString m_activeRelPath;
    QHash<QString, qint64> m_loadedMtimeMs;
    QSet<QString> m_dirtyNotes;
    QHash<QString, QString> m_pendingSaves;
    QVector<UndoSnapshot> m_undoSnapshots;
};

} // namespace miniobsidian
