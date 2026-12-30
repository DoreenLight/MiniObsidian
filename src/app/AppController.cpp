#include "app/AiConfigStore.h"
#include "app/AppController.h"
#include "app/HttpApiAiBackend.h"
#include "app/LocalCliAiBackend.h"
#include "data/BaseQueryEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/MainWindow.h"
#include "ui/MarkdownRenderer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSizeF>
#include <QStandardPaths>
#include <QStatusBar>
#include <QUuid>

namespace miniobsidian {

namespace {

constexpr int kMaxLinkedContextNotes = 12;

QString normalizeLineEndingsToLf(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

bool isWorkspaceSessionStoreEnabled()
{
    return qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_SESSION_STORE")
        || (!QStandardPaths::isTestModeEnabled()
            && !qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_SESSION_STORE")
            && !QCoreApplication::applicationName().startsWith(QLatin1String("test_")));
}

struct SplitWikilink {
    QString target;
    QString anchor;
};

SplitWikilink splitWikilinkTarget(const QString& rawTarget)
{
    QString target = rawTarget.trimmed();
    const int pipeIdx = target.indexOf(QLatin1Char('|'));
    if (pipeIdx >= 0) {
        target = target.left(pipeIdx);
    }
    QString anchor;
    const int hashIdx = target.indexOf(QLatin1Char('#'));
    if (hashIdx >= 0) {
        anchor = target.mid(hashIdx + 1).trimmed();
        target = target.left(hashIdx);
    }
    return {target.trimmed(), anchor};
}

QVector<QPair<int, QString>> extractHeadingsFromMarkdown(const QString& rawMarkdown)
{
    QVector<QPair<int, QString>> headings;
    const QString text = normalizeLineEndingsToLf(rawMarkdown);
    const QStringList lines = text.split(QLatin1Char('\n'));

    bool inFence = false;
    QChar fenceChar;
    int fenceLen = 0;

    static const QRegularExpression headingRe(QStringLiteral(R"(^#{1,6}[ \t]+(.+?)[ \t]*#*[ \t]*$)"));

    for (int i = 0; i < lines.size(); ++i) {
        const QString& line = lines.at(i);
        const QString trimmed = line.trimmed();
        if (!inFence) {
            if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
                const QChar ch = trimmed.at(0);
                int count = 0;
                while (count < trimmed.size() && trimmed.at(count) == ch) {
                    ++count;
                }
                if (count >= 3) {
                    inFence = true;
                    fenceChar = ch;
                    fenceLen = count;
                    continue;
                }
            }
            const QRegularExpressionMatch match = headingRe.match(line);
            if (match.hasMatch()) {
                const QString headingText = match.captured(1).trimmed();
                if (!headingText.isEmpty()) {
                    headings.push_back({i, headingText});
                }
            }
        } else if (trimmed.size() >= fenceLen && trimmed.at(0) == fenceChar) {
            int count = 0;
            while (count < trimmed.size() && trimmed.at(count) == fenceChar) {
                ++count;
            }
            if (count == trimmed.size()) {
                inFence = false;
                fenceChar = QChar();
                fenceLen = 0;
            }
        }
    }
    return headings;
}

QString normalizeAnchorKey(QString text)
{
    text = text.trimmed();
    while (text.startsWith(QLatin1Char('#'))) {
        text.remove(0, 1);
    }
    return text.simplified().toLower();
}

} // namespace

AppController::AppController(std::unique_ptr<INoteRepository> repo,
                             std::unique_ptr<IKnowledgeEngine> engine,
                             MainWindow* window,
                             QObject* parent)
    : QObject(parent)
    , m_repo(std::move(repo))
    , m_engine(std::move(engine))
    , m_httpBackend(std::make_unique<HttpApiAiBackend>(m_engine.get(), this))
    , m_cliBackend(std::make_unique<LocalCliAiBackend>(this))
    , m_window(window)
    , m_aiConfig(AiConfigStore::load())
    , m_graphGeneration(std::make_shared<std::atomic<quint64>>(0))
{
    registerContractMetaTypes();
    qRegisterMetaType<QVector<miniobsidian::UnlinkedMention>>(
        "QVector<miniobsidian::UnlinkedMention>");
    qRegisterMetaType<QVector<miniobsidian::SearchHit>>(
        "QVector<miniobsidian::SearchHit>");

    m_saveDebounceTimer.setSingleShot(true);
    m_saveDebounceTimer.setInterval(m_saveDebounceMs);
    connect(&m_saveDebounceTimer, &QTimer::timeout,
            this, &AppController::flushPendingSaves);

    m_searchDebounceTimer.setSingleShot(true);
    m_searchDebounceTimer.setInterval(m_searchDebounceMs);
    connect(&m_searchDebounceTimer, &QTimer::timeout,
            this, &AppController::executePendingSearch);

    m_graphPool.setMaxThreadCount(1);
    m_graphDebounceTimer.setSingleShot(true);
    m_graphDebounceTimer.setInterval(m_graphDebounceMs);
    connect(&m_graphDebounceTimer, &QTimer::timeout,
            this, &AppController::dispatchAsyncGraphRecompute);

    m_watcherDebounceTimer.setSingleShot(true);
    m_watcherDebounceTimer.setInterval(200);
    connect(&m_watcherDebounceTimer, &QTimer::timeout,
            this, &AppController::onWatcherTriggered);
    connect(&m_fileWatcher, &QFileSystemWatcher::directoryChanged,
            this, [this](const QString&) {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                const int delay = (now < m_suppressWatcherUntilMs)
                    ? static_cast<int>(m_suppressWatcherUntilMs - now) + 60
                    : 200;
                m_watcherDebounceTimer.start(qMax(50, delay));
            });

    m_testTimeoutTimer.setSingleShot(true);
    connect(&m_testTimeoutTimer, &QTimer::timeout, this, [this]() {
        const qint64 elapsed = m_testElapsedTimer.isValid() ? m_testElapsedTimer.elapsed() : 0;
        cancelAiConnectionTest();
        if (m_window) {
            m_window->setAiTestResult(
                false,
                QStringLiteral("连接失败（%1 ms）：请求超时，请检查网络代理或服务地址。")
                    .arg(elapsed));
        }
    });

    connectWindowSignals();
    if (auto* http = qobject_cast<HttpApiAiBackend*>(m_httpBackend.get())) {
        http->setToolExecutor([this](const QString& toolName, const QJsonObject& args,
                                     QVector<AiFileAction>* proposed) {
            return executeAiToolCall(toolName, args, proposed);
        });
    }
    connectAiBackendSignals(m_httpBackend.get());
    connectAiBackendSignals(m_cliBackend.get());
    loadAiConversations();
    syncAiConversationsToWindow();
}

AppController::~AppController()
{
    cancelAiConnectionTest();
    m_saveDebounceTimer.stop();
    m_searchDebounceTimer.stop();
    m_graphDebounceTimer.stop();
    m_watcherDebounceTimer.stop();
    const QStringList watchedDirs = m_fileWatcher.directories();
    if (!watchedDirs.isEmpty()) {
        m_fileWatcher.removePaths(watchedDirs);
    }
    if (m_graphGeneration) {
        m_graphGeneration->fetch_add(1, std::memory_order_acq_rel);
    }
    m_graphPool.clear();
    m_graphPool.waitForDone();
}

void AppController::connectWindowSignals()
{
    if (!m_window) {
        return;
    }

    m_window->installEventFilter(this);
    m_window->setAiConfig(m_aiConfig);

    connect(m_window, &MainWindow::openVaultRequested,
            this, &AppController::onOpenVaultRequested);
    connect(m_window, &MainWindow::noteSelected,
            this, &AppController::onNoteSelected);
    connect(m_window, &MainWindow::noteSaveRequested,
            this, &AppController::onNoteSaveRequested);
    connect(m_window, &MainWindow::createNoteRequested,
            this, &AppController::onCreateNoteRequested);
    connect(m_window, &MainWindow::renameNoteRequested,
            this, &AppController::onRenameNoteRequested);
    connect(m_window, &MainWindow::deleteNoteRequested,
            this, &AppController::onDeleteNoteRequested);
    connect(m_window, &MainWindow::createFolderRequested,
            this, &AppController::onCreateFolderRequested);
    connect(m_window, &MainWindow::renameFolderRequested,
            this, &AppController::onRenameFolderRequested);
    connect(m_window, &MainWindow::deleteFolderRequested,
            this, &AppController::onDeleteFolderRequested);
    connect(m_window, &MainWindow::baseTableRequested,
            this, &AppController::onBaseTableRequested);
    connect(m_window, &MainWindow::wikilinkClicked,
            this, &AppController::onWikilinkClicked);
    connect(m_window, &MainWindow::searchRequested,
            this, &AppController::onSearchRequested);
    connect(m_window, &MainWindow::searchAdvancedRequested,
            this, &AppController::onSearchAdvancedRequested);
    connect(m_window, &MainWindow::vaultReplaceRequested,
            this, &AppController::onVaultReplaceRequested);
    connect(m_window, &MainWindow::refactorRequested,
            this, &AppController::onRefactorRequested);
    connect(m_window, &MainWindow::reloadExternalRequested,
            this, &AppController::onReloadExternalRequested);
    connect(m_window, &MainWindow::aiSendRequested,
            this, &AppController::onAiSendRequested);
    connect(m_window, &MainWindow::aiSendWithContextRequested,
            this, &AppController::onAiSendWithContextRequested);
    connect(m_window, &MainWindow::aiNewConversationRequested,
            this, &AppController::onAiNewConversationRequested);
    connect(m_window, &MainWindow::aiSelectConversationRequested,
            this, &AppController::onAiSelectConversationRequested);
    connect(m_window, &MainWindow::aiRenameConversationRequested,
            this, &AppController::onAiRenameConversationRequested);
    connect(m_window, &MainWindow::aiToggleArchiveConversationRequested,
            this, &AppController::onAiToggleArchiveConversationRequested);
    connect(m_window, &MainWindow::aiDeleteConversationRequested,
            this, &AppController::onAiDeleteConversationRequested);
    connect(m_window, &MainWindow::aiExportConversationRequested,
            this, &AppController::onAiExportConversationRequested);
    connect(m_window, &MainWindow::aiRegenerateRequested,
            this, &AppController::onAiRegenerateRequested);
    connect(m_window, &MainWindow::aiActionApplyRequested,
            this, &AppController::onAiActionApplyRequested);
    connect(m_window, &MainWindow::aiConfigChanged,
            this, [this](const AiConfig& config) {
                setAiConfig(config, true);
            });
    connect(m_window, &MainWindow::aiTestConnectionRequested,
            this, &AppController::onAiTestConnectionRequested);
    connect(m_window, &MainWindow::aiTestCancelRequested,
            this, &AppController::cancelAiConnectionTest);
    connect(m_window, &MainWindow::aiCancelRequested,
            this, &AppController::cancelAiRequest);
    connect(m_window, &MainWindow::aiUndoRequested,
            this, [this]() {
                undoLastAiAction();
            });
    connect(m_window, &MainWindow::renameTagRequested,
            this, &AppController::onRenameTagRequested);
    connect(m_window, &MainWindow::noteLineSelected,
            this, &AppController::onNoteLineSelected);
    connect(m_window, &MainWindow::wikilinkClickedWithAnchor,
            this, &AppController::onWikilinkClickedWithAnchor);
    connect(m_window, &MainWindow::hoverPreviewRequested,
            this, &AppController::onHoverPreviewRequested);
    connect(m_window, &MainWindow::livePreviewRequested,
            this, &AppController::onLivePreviewRequested);
    connect(m_window, &MainWindow::graphOptionsChanged,
            this, &AppController::onGraphOptionsChanged);
    connect(m_window, &MainWindow::linkUnlinkedMentionRequested,
            this, &AppController::onLinkUnlinkedMentionRequested);
    connect(m_window, &MainWindow::noteHeadingsRequested,
            this, &AppController::onNoteHeadingsRequested);
    connect(m_window, &MainWindow::embedRequested,
            this, &AppController::onEmbedRequested);
    connect(m_window, &MainWindow::aboutToClose,
            this, [this]() {
                flushPendingSaves();
                saveWorkspaceState();
            });
}

void AppController::connectAiBackendSignals(IAiBackend* backend)
{
    if (!backend) {
        return;
    }

    if (auto* http = qobject_cast<HttpApiAiBackend*>(backend)) {
        connect(http, &HttpApiAiBackend::thinkingChunkReceived,
                this, [this](const QString& delta) {
                    if (m_window) {
                        m_window->appendAiThinkingChunk(delta);
                    }
                });
    }
    if (auto* cli = qobject_cast<LocalCliAiBackend*>(backend)) {
        connect(cli, &LocalCliAiBackend::thinkingChunkReceived,
                this, [this](const QString& delta) {
                    if (m_window) {
                        m_window->appendAiThinkingChunk(delta);
                    }
                });
    }

    connect(backend, &IAiBackend::toolEventReceived,
            this, [this](const AiToolEvent& ev) {
                if (m_window) {
                    m_window->appendAiToolEvent(ev);
                }
            });

    connect(backend, &IAiBackend::actionProposed,
            this, [this](const AiFileAction& action) {
                emit aiActionsReady({action});
                if (m_aiConfig.autoApply) {
                    onAiActionApplyRequested(action);
                    if (m_window) {
                        m_window->setAiStatus(QStringLiteral("已自动应用修改"));
                    }
                } else if (m_window) {
                    QString existingContent;
                    if (m_repo && m_repo->isOpen()) {
                        const QString normPath = sanitizeRelativeNotePath(action.targetRelPath);
                        if (!normPath.isEmpty()) {
                            if (const auto doc = m_repo->readNote(normPath); doc.has_value()) {
                                existingContent = doc->content;
                            }
                        }
                    }
                    m_window->showAiActionDiff(action, existingContent);
                }
            });

    connect(backend, &IAiBackend::chunkReceived,
            this, [this](const QString& delta) {
                if (m_window) {
                    m_window->appendAiChunk(delta);
                }
            });

    connect(backend, &IAiBackend::statusChanged,
            this, [this](const QString& status) {
                if (m_window) {
                    m_window->setAiStatus(status);
                }
            });

    connect(backend, &IAiBackend::errorOccurred,
            this, [this](const QString& err) {
                if (m_window) {
                    m_window->appendAiChunk(QStringLiteral("\n> **错误**：%1\n").arg(err));
                    m_window->setAiStatus(QStringLiteral("请求失败"));
                }
                emit errorOccurred(err);
            });

    connect(backend, &IAiBackend::finished,
            this, [this, backend](const QString& fullText) {
                if (!fullText.trimmed().isEmpty()) {
                    AiConversation& conv = ensureActiveAiConversation();
                    conv.messages.push_back(AiMessage{QStringLiteral("assistant"), fullText});
                    conv.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
                    saveAiConversations();
                    syncAiConversationsToWindow();
                }

                if (m_engine) {
                    const QVector<AiFileAction> actions = m_engine->parseAiFileActions(fullText);
                    if (!actions.isEmpty()) {
                        emit aiActionsReady(actions);
                        if (m_aiConfig.autoApply) {
                            for (const AiFileAction& action : actions) {
                                onAiActionApplyRequested(action);
                            }
                            if (m_window) {
                                m_window->setAiStatus(QStringLiteral("已自动应用修改"));
                            }
                        } else if (m_window) {
                            for (const AiFileAction& action : actions) {
                                QString existingContent;
                                if (m_repo && m_repo->isOpen()) {
                                    const QString normPath = sanitizeRelativeNotePath(action.targetRelPath);
                                    if (!normPath.isEmpty()) {
                                        if (const auto doc = m_repo->readNote(normPath); doc.has_value()) {
                                            existingContent = doc->content;
                                        }
                                    }
                                }
                                m_window->showAiActionDiff(action, existingContent);
                            }
                        }
                    }
                }
                if (backend->backendType() == AiBackendType::LocalCli) {
                    syncVaultFromDisk(true);
                }
            });
}

IAiBackend* AppController::activeAiBackend() const
{
    if (m_customBackend) {
        return m_customBackend.get();
    }
    return (m_aiConfig.backendType == AiBackendType::LocalCli)
        ? m_cliBackend.get()
        : m_httpBackend.get();
}

void AppController::setAiBackend(std::unique_ptr<IAiBackend> backend)
{
    if (m_customBackend) {
        m_customBackend->disconnect(this);
    }
    m_customBackend = std::move(backend);
    if (m_customBackend) {
        if (m_customBackend->parent() == nullptr) {
            m_customBackend->setParent(this);
        }
        connectAiBackendSignals(m_customBackend.get());
    }
}

void AppController::setAiConfig(const AiConfig& config, bool persist)
{
    m_aiConfig = config;
    if (persist) {
        AiConfigStore::save(config);
    }
}

AiConfig AppController::aiConfig() const
{
    return m_aiConfig;
}

void AppController::cancelAiRequest()
{
    if (IAiBackend* backend = activeAiBackend()) {
        backend->cancel();
    }
}

void AppController::setSaveDebounceMs(int ms)
{
    m_saveDebounceMs = qMax(0, ms);
    m_saveDebounceTimer.setInterval(m_saveDebounceMs);
}

void AppController::setSearchDebounceMs(int ms)
{
    m_searchDebounceMs = qMax(0, ms);
    m_searchDebounceTimer.setInterval(m_searchDebounceMs);
}

void AppController::setGraphDebounceMs(int ms)
{
    m_graphDebounceMs = qMax(0, ms);
    m_graphDebounceTimer.setInterval(m_graphDebounceMs);
}

void AppController::setGraphFilterOptions(const GraphFilterOptions& options)
{
    m_graphOptions = options;
}

GraphFilterOptions AppController::graphFilterOptions() const
{
    return m_graphOptions;
}

void AppController::requestGraphRefresh(bool immediate)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }
    scheduleAsyncGraphRecompute(immediate ? 0 : m_graphDebounceMs);
}

bool AppController::isGraphDirty() const
{
    return m_graphDirty;
}

QString AppController::activeRelPath() const
{
    return m_activeRelPath;
}

bool AppController::isNoteDirty(const QString& relPath) const
{
    return m_dirtyNotes.contains(relPath);
}

QString AppController::sanitizeRelativeNotePath(const QString& rawPathOrTitle,
                                                const QString& defaultFolder)
{
    QString path = rawPathOrTitle.trimmed();
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (path.isEmpty()) {
        return {};
    }

    bool explicitRoot = false;
    while (path.startsWith(QStringLiteral("./"))) {
        explicitRoot = true;
        path.remove(0, 2);
    }
    if (path.isEmpty()) {
        return {};
    }

    // Reject absolute paths, drive letters (e.g. C:/...), or UNC paths.
    if (path.startsWith(QLatin1Char('/')) || QDir::isAbsolutePath(path)) {
        return {};
    }
    if (path.size() >= 2 && path.at(1) == QLatin1Char(':')) {
        return {};
    }

    QString folder = defaultFolder.trimmed();
    folder.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (folder.startsWith(QLatin1Char('/'))) {
        folder.remove(0, 1);
    }
    while (folder.endsWith(QLatin1Char('/'))) {
        folder.chop(1);
    }
    if (!explicitRoot && !folder.isEmpty() && !path.contains(QLatin1Char('/'))) {
        path = folder + QLatin1Char('/') + path;
    }

    const QStringList rawSegments = path.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    QStringList cleanSegments;
    const QRegularExpression illegalChars(QStringLiteral(R"([:*?"<>|])"));

    for (const QString& seg : rawSegments) {
        const QString trimmed = seg.trimmed();
        if (trimmed.isEmpty() || trimmed == QLatin1String(".") || trimmed == QLatin1String("..")) {
            return {};
        }
        QString cleaned = trimmed;
        cleaned.remove(illegalChars);
        cleaned = cleaned.trimmed();
        if (cleaned.isEmpty() || cleaned == QLatin1String(".") || cleaned == QLatin1String("..")) {
            return {};
        }
        cleanSegments.push_back(cleaned);
    }

    if (cleanSegments.isEmpty()) {
        return {};
    }

    QString& fileName = cleanSegments.last();
    if (!fileName.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        fileName.append(QStringLiteral(".md"));
    } else if (fileName.size() <= 3) {
        return {};
    }

    return cleanSegments.join(QLatin1Char('/'));
}

void AppController::onOpenVaultRequested(const QString& vaultRootPath)
{
    if (!m_repo || !m_engine) {
        return;
    }

    if (m_repo->isOpen()) {
        flushPendingSaves();
        saveWorkspaceState();
    }

    QString err;
    if (!m_repo->openVault(vaultRootPath, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("打开知识库失败") : err);
        return;
    }

    m_activeRelPath.clear();
    m_loadedMtimeMs.clear();
    m_dirtyNotes.clear();
    m_pendingSaves.clear();
    m_undoSnapshots.clear();
    m_lastLivePreviewPath.clear();
    m_lastLivePreviewRaw.clear();
    m_graphOptions = GraphFilterOptions{};
    m_graphDirty = false;
    m_graphDebounceTimer.stop();
    m_watcherDebounceTimer.stop();
    if (m_graphGeneration) {
        m_graphGeneration->fetch_add(1, std::memory_order_acq_rel);
    }

    invalidateVaultRenderCache(vaultRootPath);
    if (m_window) {
        m_window->clearWorkspaceTabs(true);
        m_window->setVaultPath(vaultRootPath);
    }

    m_aiConversations.clear();
    m_activeAiSessionId.clear();
    loadAiConversations();
    syncAiConversationsToWindow();
    if (m_window) {
        QVector<AiMessage> activeMsgs;
        for (const AiConversation& conv : m_aiConversations) {
            if (conv.id == m_activeAiSessionId) {
                activeMsgs = conv.messages;
                break;
            }
        }
        m_window->loadAiConversationMessages(activeMsgs);
    }

    syncVaultFromDisk(false);
    refreshVaultViews(true, true);
    rebuildFileWatcher();
    restoreVaultWorkspaceJson();
    saveWorkspaceState();
}

QString AppController::workspaceStoragePath() const
{
    if (!m_repo || !m_repo->isOpen() || m_repo->vaultRootPath().isEmpty()) {
        return {};
    }
    return QDir(m_repo->vaultRootPath()).filePath(QStringLiteral(".miniobsidian/workspace.json"));
}

void AppController::saveVaultWorkspaceJson() const
{
    if (!isWorkspaceSessionStoreEnabled() || !m_window) {
        return;
    }
    const QString path = workspaceStoragePath();
    if (path.isEmpty()) {
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    const QJsonObject obj = m_window->exportWorkspaceJson();
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

bool AppController::restoreVaultWorkspaceJson()
{
    if (!isWorkspaceSessionStoreEnabled() || !m_window || !m_repo || !m_repo->isOpen() || !m_engine) {
        return false;
    }
    const QString path = workspaceStoragePath();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return false;
    }

    const bool restored = m_window->restoreWorkspaceJson(
        doc.object(),
        [this](const QString& relPath, NoteDocument* outDoc, QString* outPreviewMd) -> bool {
            if (!buildDisplayNote(relPath, outDoc, outPreviewMd)) {
                return false;
            }
            m_loadedMtimeMs.insert(outDoc->meta.relPath, outDoc->meta.mtimeMs);
            m_dirtyNotes.remove(outDoc->meta.relPath);
            return true;
        },
        [this](const QString& baseRelPath, const QString& viewName, BaseTableResult* outResult) -> bool {
            if (!outResult || !m_repo || !m_repo->isOpen()) {
                return false;
            }
            *outResult = BaseQueryEngine::evaluateFile(
                *m_repo, baseRelPath, viewName, m_activeRelPath);
            return !outResult->basePath.isEmpty();
        });

    if (restored) {
        m_activeRelPath = m_window->activeNoteRelPath();
        if (!m_activeRelPath.isEmpty()) {
            if (const auto activeDoc = m_repo->readNote(m_activeRelPath)) {
                m_lastLivePreviewPath = m_activeRelPath;
                m_lastLivePreviewRaw = normalizeLineEndingsToLf(activeDoc->content);
            }
            refreshActiveBacklinks(m_activeRelPath);
        }
    }
    return restored;
}

void AppController::saveWorkspaceState() const
{
    if (!isWorkspaceSessionStoreEnabled()) {
        return;
    }
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    settings.beginGroup(QStringLiteral("Workspace"));
    const QString vaultPath = (m_repo && m_repo->isOpen()) ? m_repo->vaultRootPath() : QString();
    settings.setValue(QStringLiteral("lastVaultPath"), vaultPath);
    if (m_window) {
        settings.setValue(QStringLiteral("openTabs"), m_window->openNoteRelPaths());
        settings.setValue(QStringLiteral("activeTab"), m_window->activeNoteRelPath());
    }
    settings.endGroup();
    settings.sync();
    saveVaultWorkspaceJson();
}

void AppController::restoreLastWorkspace()
{
    if (!isWorkspaceSessionStoreEnabled()) {
        return;
    }
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    settings.beginGroup(QStringLiteral("Workspace"));
    const QString lastVault = settings.value(QStringLiteral("lastVaultPath")).toString().trimmed();
    const QStringList openTabs = settings.value(QStringLiteral("openTabs")).toStringList();
    const QString activeTab = settings.value(QStringLiteral("activeTab")).toString().trimmed();
    settings.endGroup();

    if (lastVault.isEmpty() || !QFileInfo(lastVault).isDir()) {
        return;
    }
    onOpenVaultRequested(lastVault);
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }

    if (!QFileInfo::exists(workspaceStoragePath())) {
        int restored = 0;
        for (const QString& relPath : openTabs) {
            if (restored >= 12) {
                break;
            }
            const QString trimmed = relPath.trimmed();
            if (!trimmed.isEmpty() && m_repo->readNote(trimmed).has_value()) {
                openAndRenderNote(trimmed);
                ++restored;
            }
        }
        if (!activeTab.isEmpty() && m_repo->readNote(activeTab).has_value()) {
            openAndRenderNote(activeTab);
        }
    }
}

QStringList AppController::syncVaultFromDisk(bool checkExternalBanner)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return {};
    }

    const QVector<VaultFileEntry> changes = m_repo->scanDiskChanges();
    QStringList changedPaths;
    bool activeNeedsReload = false;
    bool anyIndexChanged = false;

    auto* sqliteRepo = (changes.size() > 5)
        ? dynamic_cast<SqliteNoteRepository*>(m_repo.get())
        : nullptr;
    if (sqliteRepo) {
        QString bulkErr;
        if (!sqliteRepo->beginBulkIndex(&bulkErr)) {
            if (!bulkErr.isEmpty()) {
                emit errorOccurred(bulkErr);
            }
            sqliteRepo = nullptr;
        }
    }

    for (const VaultFileEntry& entry : changes) {
        if (entry.relPath.isEmpty()) {
            continue;
        }
        changedPaths.push_back(entry.relPath);

        if (entry.deleted) {
            m_repo->removeNoteIndex(entry.relPath);
            m_loadedMtimeMs.remove(entry.relPath);
            m_dirtyNotes.remove(entry.relPath);
            m_pendingSaves.remove(entry.relPath);
            if (m_activeRelPath == entry.relPath) {
                m_activeRelPath.clear();
            }
            anyIndexChanged = true;
            continue;
        }

        const bool isActive = (entry.relPath == m_activeRelPath);
        const bool wasKnown = m_loadedMtimeMs.contains(entry.relPath);
        const qint64 knownMtime = m_loadedMtimeMs.value(entry.relPath, -1);
        const bool externallyModified = wasKnown && (entry.mtimeMs != knownMtime);

        if (externallyModified && isNoteDirty(entry.relPath)) {
            if (checkExternalBanner) {
                if (m_window) {
                    m_window->showExternalChangedBanner(entry.relPath);
                }
                emit externalConflictDetected(entry.relPath);
            }
            continue;
        }

        QString err;
        const std::optional<NoteDocument> doc = m_repo->readNote(entry.relPath, &err);
        if (!doc.has_value()) {
            if (!err.isEmpty()) {
                emit errorOccurred(err);
            }
            continue;
        }

        const ParsedNote parsed = m_engine->parseNote(entry.relPath, doc->content);
        if (!m_repo->upsertNoteIndex(*doc, parsed, &err)) {
            if (!err.isEmpty()) {
                emit errorOccurred(err);
            }
            continue;
        }

        m_loadedMtimeMs.insert(entry.relPath, doc->meta.mtimeMs);
        anyIndexChanged = true;

        if (externallyModified && isActive && !isNoteDirty(entry.relPath)) {
            activeNeedsReload = true;
        }
    }

    if (sqliteRepo) {
        QString bulkErr;
        if (!sqliteRepo->endBulkIndex(&bulkErr) && !bulkErr.isEmpty()) {
            emit errorOccurred(bulkErr);
        }
    }

    if (anyIndexChanged) {
        invalidateVaultRenderCache(m_repo->vaultRootPath());
        refreshVaultViews(true, false);
    }

    if (activeNeedsReload && !m_activeRelPath.isEmpty()) {
        openAndRenderNote(m_activeRelPath);
        emit externalAutoReloaded(m_activeRelPath);
    }

    if (!changedPaths.isEmpty()) {
        emit vaultSynced(changedPaths);
    }
    return changedPaths;
}

bool AppController::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_window && event && event->type() == QEvent::WindowActivate
        && m_repo && m_repo->isOpen()) {
        syncVaultFromDisk(true);
    }
    return QObject::eventFilter(watched, event);
}

void AppController::onNoteSelected(const QString& relPath)
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }

    flushPendingSaves();
    if (relPath.trimmed().isEmpty()) {
        m_activeRelPath.clear();
        if (m_window) {
            m_window->setBacklinks({}, {}, {});
            m_window->setUnlinkedMentions({}, {});
        }
        emit unlinkedMentionsReady({}, {});
        emit noteOpened(QString());
        return;
    }
    openAndRenderNote(relPath);
}

void AppController::onNoteSaveRequested(const QString& relPath, const QString& content)
{
    if (!m_repo || !m_repo->isOpen() || relPath.isEmpty()) {
        return;
    }

    m_dirtyNotes.insert(relPath);
    m_pendingSaves.insert(relPath, content);
    m_saveDebounceTimer.start(m_saveDebounceMs);
}

void AppController::flushPendingSaves()
{
    m_saveDebounceTimer.stop();
    if (m_pendingSaves.isEmpty() || !m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }

    const QHash<QString, QString> toSave = std::move(m_pendingSaves);
    m_pendingSaves.clear();

    bool savedAny = false;
    bool activeSaved = false;
    QString savedActiveContent;

    for (auto it = toSave.cbegin(); it != toSave.cend(); ++it) {
        if (saveNoteImmediate(it.key(), it.value())) {
            savedAny = true;
            if (it.key() == m_activeRelPath) {
                activeSaved = true;
                savedActiveContent = it.value();
            }
        }
    }

    if (savedAny) {
        refreshVaultViews(false, false);
    }
    if (activeSaved && !m_activeRelPath.isEmpty()) {
        refreshActiveBacklinks(m_activeRelPath);
        if (savedActiveContent != m_lastLivePreviewRaw
            || m_activeRelPath != m_lastLivePreviewPath) {
            onLivePreviewRequested(m_activeRelPath, savedActiveContent);
        }
    }
}

bool AppController::saveNoteImmediate(const QString& relPath, const QString& content)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return false;
    }

    suppressWatcherTemporarily();
    const ParsedNote parsed = m_engine->parseNote(relPath, content);
    QString err;
    if (!m_repo->saveNote(relPath, content, parsed, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("保存笔记失败: ") + relPath : err);
        return false;
    }

    const qint64 diskMtime = m_repo->getDiskMtimeMs(relPath);
    if (diskMtime > 0) {
        m_loadedMtimeMs.insert(relPath, diskMtime);
    }
    m_dirtyNotes.remove(relPath);
    emit noteSaved(relPath);
    return true;
}

void AppController::onCreateNoteRequested(const QString& relPath, const QString& templateRelPath)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }

    QString normPath = sanitizeRelativeNotePath(relPath);
    if (normPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("无效的笔记路径: ") + relPath);
        return;
    }

    const QString title = QFileInfo(normPath).completeBaseName();
    QString initialContent = QStringLiteral("# %1\n\n").arg(title);

    if (!templateRelPath.isEmpty()) {
        const std::optional<QString> tpl = m_repo->readTemplate(templateRelPath);
        if (tpl.has_value()) {
            QDate targetDate = QDate::fromString(title, QStringLiteral("yyyy-MM-dd"));
            if (!targetDate.isValid()) {
                targetDate = QDate::fromString(title, QStringLiteral("yyyy/MM/dd"));
            }
            const QDateTime effectiveNow = targetDate.isValid()
                ? QDateTime(targetDate, QTime::currentTime())
                : QDateTime::currentDateTime();
            const TemplateRenderResult rendered = m_engine->renderTemplateEx(*tpl, title, effectiveNow);
            initialContent = rendered.content;
            if (!rendered.targetRelPath.trimmed().isEmpty()) {
                QString moved = rendered.targetRelPath.trimmed();
                moved.replace(QLatin1Char('\\'), QLatin1Char('/'));
                while (moved.startsWith(QLatin1Char('/'))) {
                    moved.remove(0, 1);
                }
                const QString movedNorm = sanitizeRelativeNotePath(moved);
                if (!movedNorm.isEmpty()) {
                    normPath = movedNorm;
                }
            }
        }
    }

    suppressWatcherTemporarily();
    const ParsedNote parsed = m_engine->parseNote(normPath, initialContent);
    QString err;
    if (!m_repo->createNote(normPath, initialContent, parsed, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("创建笔记失败: ") + normPath : err);
        return;
    }

    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
    openAndRenderNote(normPath);
}

void AppController::onRenameNoteRequested(const QString& oldRelPath, const QString& newTitle)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || oldRelPath.isEmpty()) {
        return;
    }

    flushPendingSaves();

    QString err;
    const std::optional<NoteDocument> doc = m_repo->readNote(oldRelPath, &err);
    if (!doc.has_value()) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("读取待重命名笔记失败: ") + oldRelPath : err);
        return;
    }

    const QString newRelPath = sanitizeRelativeNotePath(newTitle, doc->meta.folderPath);
    if (newRelPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("无效的新笔记标题: ") + newTitle);
        return;
    }
    if (newRelPath == oldRelPath) {
        return;
    }

    suppressWatcherTemporarily();
    const ParsedNote parsed = m_engine->parseNote(newRelPath, doc->content);
    if (!m_repo->renameNote(oldRelPath, newRelPath, parsed, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("重命名笔记失败: ") + newRelPath : err);
        return;
    }

    m_pendingSaves.remove(oldRelPath);
    m_dirtyNotes.remove(oldRelPath);
    m_loadedMtimeMs.remove(oldRelPath);
    const qint64 newMtime = m_repo->getDiskMtimeMs(newRelPath);
    if (newMtime > 0) {
        m_loadedMtimeMs.insert(newRelPath, newMtime);
    }

    // Refresh tracked clean mtimes in case alwaysUpdateLinks updated referring notes on disk.
    const QStringList trackedKeys = m_loadedMtimeMs.keys();
    for (const QString& key : trackedKeys) {
        if (!m_dirtyNotes.contains(key)) {
            const qint64 mtime = m_repo->getDiskMtimeMs(key);
            if (mtime > 0) {
                m_loadedMtimeMs.insert(key, mtime);
            }
        }
    }

    invalidateVaultRenderCache(m_repo->vaultRootPath());
    const QString prevActive = m_activeRelPath;
    refreshVaultViews(true, false);
    rebuildFileWatcher();
    if (prevActive == oldRelPath) {
        openAndRenderNote(newRelPath);
    } else if (!prevActive.isEmpty()) {
        openAndRenderNote(prevActive);
    }
}

void AppController::onDeleteNoteRequested(const QString& relPath)
{
    if (!m_repo || !m_repo->isOpen() || relPath.isEmpty()) {
        return;
    }

    m_pendingSaves.remove(relPath);
    m_dirtyNotes.remove(relPath);
    m_loadedMtimeMs.remove(relPath);

    suppressWatcherTemporarily();
    QString err;
    if (!m_repo->deleteNote(relPath, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("删除笔记失败: ") + relPath : err);
        return;
    }

    if (m_activeRelPath == relPath) {
        m_activeRelPath.clear();
    }
    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
}

void AppController::onCreateFolderRequested(const QString& relFolder)
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }
    suppressWatcherTemporarily();
    QString err;
    if (!m_repo->createFolder(relFolder, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("创建文件夹失败: ") + relFolder : err);
        return;
    }
    rebuildFileWatcher();
    refreshVaultViews(true, false);
}

void AppController::onRenameFolderRequested(const QString& oldFolder, const QString& newFolder)
{
    if (!m_repo || !m_repo->isOpen() || oldFolder.trimmed().isEmpty()) {
        return;
    }
    flushPendingSaves();
    suppressWatcherTemporarily();
    QString err;
    if (!m_repo->renameFolder(oldFolder, newFolder, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("重命名文件夹失败: ") + newFolder : err);
        return;
    }

    QString normOld = oldFolder.trimmed();
    QString normNew = newFolder.trimmed();
    normOld.replace(QLatin1Char('\\'), QLatin1Char('/'));
    normNew.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (normOld.endsWith(QLatin1Char('/'))) normOld.chop(1);
    while (normNew.endsWith(QLatin1Char('/'))) normNew.chop(1);

    const QString oldPrefix = normOld + QLatin1Char('/');
    const QStringList tracked = m_loadedMtimeMs.keys();
    for (const QString& p : tracked) {
        if (p.startsWith(oldPrefix)) {
            m_loadedMtimeMs.remove(p);
            m_dirtyNotes.remove(p);
            m_pendingSaves.remove(p);
        } else if (!m_dirtyNotes.contains(p)) {
            const qint64 mtime = m_repo->getDiskMtimeMs(p);
            if (mtime > 0) {
                m_loadedMtimeMs.insert(p, mtime);
            }
        }
    }
    if (m_activeRelPath.startsWith(oldPrefix)) {
        m_activeRelPath = normNew + QLatin1Char('/') + m_activeRelPath.mid(oldPrefix.size());
    }

    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
    if (!m_activeRelPath.isEmpty() && m_repo->readNote(m_activeRelPath).has_value()) {
        openAndRenderNote(m_activeRelPath);
    }
}

void AppController::onDeleteFolderRequested(const QString& relFolder)
{
    if (!m_repo || !m_repo->isOpen() || relFolder.trimmed().isEmpty()) {
        return;
    }
    flushPendingSaves();
    suppressWatcherTemporarily();

    QString norm = relFolder.trimmed();
    norm.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (norm.endsWith(QLatin1Char('/'))) norm.chop(1);
    const QString prefix = norm + QLatin1Char('/');

    QString err;
    if (!m_repo->deleteFolder(norm, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("删除文件夹失败: ") + norm : err);
        return;
    }
    for (const QString& p : m_loadedMtimeMs.keys()) {
        if (p.startsWith(prefix)) {
            m_loadedMtimeMs.remove(p);
            m_dirtyNotes.remove(p);
            m_pendingSaves.remove(p);
        }
    }
    if (m_activeRelPath.startsWith(prefix)) {
        m_activeRelPath.clear();
    }
    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
}

void AppController::onWikilinkClicked(const QString& targetTitle)
{
    const SplitWikilink split = splitWikilinkTarget(targetTitle);
    onWikilinkClickedWithAnchor(split.target, split.anchor);
}

void AppController::onWikilinkClickedWithAnchor(const QString& targetTitle, const QString& anchor)
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }

    flushPendingSaves();

    const SplitWikilink split = splitWikilinkTarget(targetTitle);
    const QString cleanTarget = split.target;
    const QString finalAnchor = anchor.trimmed().isEmpty() ? split.anchor : anchor.trimmed();

    if (cleanTarget.isEmpty() && finalAnchor.isEmpty()) {
        return;
    }

    QString resolved;
    if (cleanTarget.isEmpty()) {
        resolved = m_activeRelPath;
    } else {
        resolved = m_repo->resolveLinkTarget(cleanTarget, m_activeRelPath);
    }

    if (!resolved.isEmpty()) {
        if (resolved != m_activeRelPath) {
            openAndRenderNote(resolved);
        }
        if (!finalAnchor.isEmpty()) {
            const int line = findHeadingLine(resolved, finalAnchor);
            if (line >= 0) {
                if (m_window) {
                    m_window->openNoteAtLine(resolved, line, finalAnchor);
                }
                emit noteLineNavigationRequested(resolved, line, finalAnchor);
            }
        }
        return;
    }

    const QString newRelPath = sanitizeRelativeNotePath(cleanTarget);
    if (newRelPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("无法从双链创建笔记: ") + targetTitle);
        return;
    }
    onCreateNoteRequested(newRelPath, {});
}

void AppController::onNoteLineSelected(const QString& relPath,
                                       int lineNumber,
                                       const QString& highlightTerm)
{
    if (!m_repo || !m_repo->isOpen() || relPath.trimmed().isEmpty()) {
        return;
    }

    if (relPath != m_activeRelPath) {
        flushPendingSaves();
        openAndRenderNote(relPath);
    }

    if (m_window) {
        m_window->openNoteAtLine(relPath, lineNumber, highlightTerm);
    }
    emit noteLineNavigationRequested(relPath, lineNumber, highlightTerm);
}

void AppController::onHoverPreviewRequested(const QString& targetTitle, const QString& fromRelPath)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }

    const SplitWikilink split = splitWikilinkTarget(targetTitle);
    const QString baseRelPath = fromRelPath.trimmed().isEmpty() ? m_activeRelPath : fromRelPath;

    QString resolved;
    if (split.target.isEmpty() && !split.anchor.isEmpty()) {
        resolved = baseRelPath;
    } else if (!split.target.isEmpty()) {
        resolved = m_repo->resolveLinkTarget(split.target, baseRelPath);
    }

    HoverPreviewData data;
    data.targetTitle = split.target.isEmpty()
        ? QFileInfo(baseRelPath).completeBaseName()
        : split.target;

    if (!resolved.isEmpty()) {
        const std::optional<NoteDocument> doc = m_repo->readNote(resolved);
        if (doc.has_value()) {
            data.exists = true;
            data.relPath = resolved;
            data.tags = doc->meta.tags;
            const QString lfContent = normalizeLineEndingsToLf(doc->content);
            data.previewMarkdown = m_engine->toHoverPreviewMarkdown(
                lfContent,
                [this, resolved](const QString& target) {
                    return m_repo->resolveLinkTarget(target, resolved);
                },
                500);
        }
    }

    if (m_window) {
        m_window->setHoverPreviewData(data);
    }
    emit hoverPreviewReady(data);
}

void AppController::onLivePreviewRequested(const QString& relPath, const QString& rawContent)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || relPath.trimmed().isEmpty()) {
        return;
    }

    const QString lfContent = expandBaseEmbeds(normalizeLineEndingsToLf(rawContent), relPath);
    const QString previewMd = m_engine->toPreviewMarkdown(
        lfContent,
        [this, relPath](const QString& target) {
            return m_repo->resolveLinkTarget(target, relPath);
        });

    m_lastLivePreviewPath = relPath;
    m_lastLivePreviewRaw = rawContent;

    if (m_window) {
        m_window->setLivePreviewMarkdown(relPath, previewMd);
    }
    emit livePreviewReady(relPath, previewMd);
}

void AppController::onGraphOptionsChanged(const GraphFilterOptions& options)
{
    m_graphOptions = options;
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }
    scheduleAsyncGraphRecompute(0);
}

void AppController::onLinkUnlinkedMentionRequested(const UnlinkedMention& mention,
                                                 const QString& targetTitle)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine
        || mention.sourcePath.trimmed().isEmpty() || targetTitle.trimmed().isEmpty()) {
        return;
    }

    flushPendingSaves();

    QString err;
    const std::optional<NoteDocument> doc = m_repo->readNote(mention.sourcePath, &err);
    if (!doc.has_value()) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("读取笔记失败: ") + mention.sourcePath : err);
        return;
    }

    const QString updated = m_engine->linkMentionInMarkdown(doc->content, mention, targetTitle);
    if (updated == doc->content) {
        return;
    }

    if (!saveNoteImmediate(mention.sourcePath, updated)) {
        return;
    }

    refreshVaultViews(false, false);
    if (!m_activeRelPath.isEmpty()) {
        if (mention.sourcePath == m_activeRelPath) {
            openAndRenderNote(m_activeRelPath);
        } else {
            refreshActiveBacklinks(m_activeRelPath);
        }
    }
}

void AppController::onNoteHeadingsRequested(const QString& targetTitle)
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }

    const SplitWikilink split = splitWikilinkTarget(targetTitle);
    const QString targetRelPath = split.target.isEmpty()
        ? m_activeRelPath
        : m_repo->resolveLinkTarget(split.target, m_activeRelPath);

    QStringList headings;
    if (!targetRelPath.isEmpty()) {
        headings = collectHeadingTexts(targetRelPath);
    }

    if (m_window) {
        m_window->setNoteHeadings(targetTitle, headings);
    }
    emit noteHeadingsReady(targetTitle, headings);
}

void AppController::onEmbedRequested(const QString& fromRelPath,
                                     const QString& key,
                                     const QString& target,
                                     const QString& anchor)
{
    if (!m_repo || !m_repo->isOpen() || !m_window || key.isEmpty()) {
        return;
    }

    QString content;
    const QString cleanTarget = target.trimmed();
    if (cleanTarget.endsWith(QLatin1String(".base"), Qt::CaseInsensitive)) {
        QString normalized = cleanTarget;
        normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (normalized.startsWith(QLatin1Char('/'))) {
            normalized.remove(0, 1);
        }
        const QStringList attachments = m_repo->listAttachments();
        QString baseRelPath;
        for (const QString& att : attachments) {
            if (att.compare(normalized, Qt::CaseInsensitive) == 0) {
                baseRelPath = att;
                break;
            }
        }
        if (baseRelPath.isEmpty()) {
            const QString baseName = QFileInfo(normalized).fileName();
            for (const QString& att : attachments) {
                if (QFileInfo(att).fileName().compare(baseName, Qt::CaseInsensitive) == 0) {
                    baseRelPath = att;
                    break;
                }
            }
        }
        if (!baseRelPath.isEmpty()) {
            const BaseTableResult table = BaseQueryEngine::evaluateFile(
                *m_repo, baseRelPath, anchor, fromRelPath.isEmpty() ? m_activeRelPath : fromRelPath);
            if (table.viewType == QLatin1String("cards")) {
                QJsonObject payload;
                payload.insert(QStringLiteral("title"), QFileInfo(table.basePath).completeBaseName());
                payload.insert(QStringLiteral("viewName"), table.viewName);
                payload.insert(QStringLiteral("imageProperty"), table.imageProperty);
                payload.insert(QStringLiteral("imageFit"), table.imageFit);
                payload.insert(QStringLiteral("imageAspectRatio"), table.imageAspectRatio);
                payload.insert(QStringLiteral("cardSize"), table.cardSize);
                QJsonArray colsArr;
                for (const QString& col : table.columns) {
                    colsArr.append(col);
                }
                payload.insert(QStringLiteral("columns"), colsArr);

                const int limit = qMin<int>(60, table.rows.size());
                QJsonArray rowsArr;
                QJsonArray pathsArr;
                QJsonArray imgsArr;
                for (int r = 0; r < limit; ++r) {
                    QJsonArray rowArr;
                    for (const QString& cell : table.rows.at(r)) {
                        rowArr.append(cell);
                    }
                    rowsArr.append(rowArr);
                    pathsArr.append(r < table.rowPaths.size() ? table.rowPaths.at(r) : QString());
                    imgsArr.append(r < table.rowImages.size() ? table.rowImages.at(r) : QString());
                }
                payload.insert(QStringLiteral("rows"), rowsArr);
                payload.insert(QStringLiteral("rowPaths"), pathsArr);
                payload.insert(QStringLiteral("rowImages"), imgsArr);
                const QString json = QString::fromUtf8(
                    QJsonDocument(payload).toJson(QJsonDocument::Compact));
                content = QStringLiteral("```miniobsidian-base-cards\n%1\n```").arg(json);
            } else {
                content = BaseQueryEngine::toMarkdownTable(table, 100);
            }
        }
        if (content.isEmpty()) {
            content = QStringLiteral("> 无法解析数据库视图: `%1`").arg(key);
        }
    } else {
        const QString resolved = cleanTarget.isEmpty()
            ? (fromRelPath.isEmpty() ? m_activeRelPath : fromRelPath)
            : m_repo->resolveLinkTarget(cleanTarget, fromRelPath);
        if (!resolved.isEmpty()) {
            if (const auto doc = m_repo->readNote(resolved); doc.has_value()) {
                QString raw = normalizeLineEndingsToLf(doc->content);
                QStringList lines = raw.split(QLatin1Char('\n'));
                int startIdx = 0;
                if (!lines.isEmpty() && lines.first().trimmed() == QLatin1String("---")) {
                    for (int i = 1; i < lines.size() && i < 512; ++i) {
                        const QString t = lines.at(i).trimmed();
                        if (t == QLatin1String("---") || t == QLatin1String("...")) {
                            startIdx = i + 1;
                            break;
                        }
                    }
                }
                if (!anchor.trimmed().isEmpty()) {
                    const QString wantKey = normalizeAnchorKey(anchor);
                    int headingStart = -1;
                    int headingLevel = 0;
                    static const QRegularExpression hRe(QStringLiteral(R"(^(#{1,6})\s+(.+?)\s*#*\s*$)"));
                    for (int i = startIdx; i < lines.size(); ++i) {
                        const auto hm = hRe.match(lines.at(i).trimmed());
                        if (!hm.hasMatch()) {
                            continue;
                        }
                        const int lvl = hm.captured(1).size();
                        if (headingStart < 0) {
                            if (normalizeAnchorKey(hm.captured(2)) == wantKey) {
                                headingStart = i;
                                headingLevel = lvl;
                            }
                        } else if (lvl <= headingLevel) {
                            lines = lines.mid(headingStart, i - headingStart);
                            headingStart = -2;
                            break;
                        }
                    }
                    if (headingStart >= 0) {
                        lines = lines.mid(headingStart);
                    } else if (headingStart == -1) {
                        lines = lines.mid(startIdx);
                    }
                } else {
                    lines = lines.mid(startIdx);
                }
                content = lines.join(QLatin1Char('\n')).trimmed();
                if (content.size() > 4000) {
                    content = content.left(4000) + QStringLiteral("\n\n…");
                }
            }
        }
        if (content.isEmpty()) {
            content = QStringLiteral("> 未找到嵌入笔记: `%1`").arg(key);
        }
    }

    m_window->setEmbedContent(fromRelPath, key, content);
}

void AppController::onSearchRequested(const QString& query, const QString& tagFilter)
{
    onSearchAdvancedRequested(query, tagFilter, false, false);
}

void AppController::onSearchAdvancedRequested(const QString& query,
                                              const QString& tagFilter,
                                              bool caseSensitive,
                                              bool useRegex)
{
    m_pendingSearchQuery = query;
    m_pendingSearchTag = tagFilter;
    m_pendingSearchCase = caseSensitive;
    m_pendingSearchRegex = useRegex;

    if (!m_repo || !m_repo->isOpen() || !m_window) {
        return;
    }

    const QString q = query.trimmed();
    const QString tag = tagFilter.trimmed();
    if (q.isEmpty() || m_searchDebounceMs <= 0) {
        executePendingSearch();
        return;
    }

    m_searchDebounceTimer.start(m_searchDebounceMs);
}

void AppController::executePendingSearch()
{
    m_searchDebounceTimer.stop();
    if (!m_repo || !m_repo->isOpen() || !m_window) {
        return;
    }

    const QString q = m_pendingSearchQuery.trimmed();
    const QString tag = m_pendingSearchTag.trimmed();

    if (q.isEmpty() && tag.isEmpty()) {
        m_window->setSearchHits({});
        emit searchHitsReady({});
        return;
    }

    if (q.isEmpty() && !tag.isEmpty()) {
        const QVector<NoteMeta> taggedNotes = m_repo->getNotesByTag(tag);
        QVector<SearchHit> hits;
        hits.reserve(taggedNotes.size());
        for (const NoteMeta& meta : taggedNotes) {
            hits.push_back(SearchHit{meta.relPath, meta.title, meta.summary, meta.tags, 1.0});
        }
        m_window->setSearchHits(hits);
        emit searchHitsReady(hits);
        return;
    }

    SearchQuerySpec spec = m_engine
        ? m_engine->parseSearchQuery(q, tag)
        : SearchQuerySpec{q, {q}, {}, tag.isEmpty() ? QStringList{} : QStringList{tag}};
    if (m_pendingSearchCase) {
        spec.caseSensitive = true;
    }
    if (m_pendingSearchRegex) {
        spec.useRegex = true;
    }
    const QVector<SearchHit> hits = m_repo->searchNotesAdvanced(spec);
    m_window->setSearchHits(hits);
    emit searchHitsReady(hits);
}

void AppController::onVaultReplaceRequested(const QString& findQuery,
                                            const QString& replacement,
                                            const QStringList& targetRelPaths,
                                            bool caseSensitive,
                                            bool useRegex)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || findQuery.isEmpty() || targetRelPaths.isEmpty()) {
        return;
    }
    flushPendingSaves();

    QRegularExpression regex;
    if (useRegex) {
        regex = QRegularExpression(
            findQuery,
            caseSensitive ? QRegularExpression::NoPatternOption
                          : QRegularExpression::CaseInsensitiveOption);
        if (!regex.isValid()) {
            emit errorOccurred(QStringLiteral("无效的正则表达式: ") + findQuery);
            return;
        }
    }

    int changedNotes = 0;
    const Qt::CaseSensitivity sensitivity =
        caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    suppressWatcherTemporarily(1200);
    for (const QString& relPath : targetRelPaths) {
        const std::optional<NoteDocument> doc = m_repo->readNote(relPath);
        if (!doc.has_value()) {
            continue;
        }
        QString updated = doc->content;
        if (useRegex) {
            updated.replace(regex, replacement);
        } else {
            updated.replace(findQuery, replacement, sensitivity);
        }
        if (updated == doc->content) {
            continue;
        }
        const ParsedNote parsed = m_engine->parseNote(relPath, updated);
        QString err;
        if (!m_repo->saveNote(relPath, updated, parsed, &err)) {
            emit errorOccurred(err);
            continue;
        }
        ++changedNotes;
        m_loadedMtimeMs.insert(relPath, m_repo->getDiskMtimeMs(relPath));
        m_dirtyNotes.remove(relPath);
        if (relPath == m_activeRelPath) {
            openAndRenderNote(relPath);
        }
    }

    if (changedNotes > 0) {
        refreshVaultViews(false, false);
        executePendingSearch();
        if (m_window) {
            m_window->statusBar()->showMessage(
                QStringLiteral("全库替换完成：已更新 %1 篇笔记").arg(changedNotes), 4000);
        }
    }
}

void AppController::onRefactorRequested(const QString& relPath,
                                        int selStart,
                                        int selLength,
                                        const QString& newTitle)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || relPath.isEmpty()) {
        return;
    }

    flushPendingSaves();

    QString err;
    const std::optional<NoteDocument> doc = m_repo->readNote(relPath, &err);
    if (!doc.has_value()) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("读取源笔记失败: ") + relPath : err);
        return;
    }

    const QString lfContent = normalizeLineEndingsToLf(doc->content);
    const RefactorResult res = m_engine->refactorSelection(lfContent, selStart, selLength, newTitle);
    const QString newRelPath = sanitizeRelativeNotePath(res.newNoteTitle, doc->meta.folderPath);
    if (newRelPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("无效的新笔记标题: ") + newTitle);
        return;
    }

    suppressWatcherTemporarily();
    const ParsedNote newParsed = m_engine->parseNote(newRelPath, res.newNoteContent);
    if (!m_repo->createNote(newRelPath, res.newNoteContent, newParsed, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("创建抽离笔记失败: ") + newRelPath : err);
        return;
    }

    if (!saveNoteImmediate(relPath, res.updatedSourceContent)) {
        return;
    }

    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
    openAndRenderNote(relPath);
}

void AppController::onReloadExternalRequested(const QString& relPath)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || relPath.isEmpty()) {
        return;
    }

    m_pendingSaves.remove(relPath);
    m_dirtyNotes.remove(relPath);

    QString err;
    const std::optional<NoteDocument> doc = m_repo->readNote(relPath, &err);
    if (!doc.has_value()) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("重载外部文件失败: ") + relPath : err);
        return;
    }

    const ParsedNote parsed = m_engine->parseNote(relPath, doc->content);
    m_repo->upsertNoteIndex(*doc, parsed);
    m_loadedMtimeMs.insert(relPath, doc->meta.mtimeMs);

    refreshVaultViews(true, false);
    openAndRenderNote(relPath);
}

AppController::AiConversation& AppController::ensureActiveAiConversation()
{
    for (AiConversation& conv : m_aiConversations) {
        if (conv.id == m_activeAiSessionId) {
            return conv;
        }
    }
    AiConversation fresh;
    fresh.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    fresh.title = QStringLiteral("新对话");
    fresh.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    m_aiConversations.prepend(fresh);
    if (m_aiConversations.size() > 30) {
        m_aiConversations.resize(30);
    }
    m_activeAiSessionId = m_aiConversations.first().id;
    return m_aiConversations.first();
}

void AppController::syncAiConversationsToWindow()
{
    if (!m_window) {
        return;
    }
    QVector<QPair<QString, QString>> list;
    QVector<AiSessionMeta> metas;
    list.reserve(m_aiConversations.size());
    metas.reserve(m_aiConversations.size());
    for (const AiConversation& conv : m_aiConversations) {
        list.push_back({conv.id, conv.title});
        AiSessionMeta meta;
        meta.id = conv.id;
        meta.title = conv.title;
        meta.updatedAtMs = conv.updatedAtMs;
        meta.archived = conv.archived;
        metas.push_back(meta);
    }
    m_window->setAiConversationList(list, m_activeAiSessionId);
    m_window->setAiSessionList(metas, m_activeAiSessionId);
}

QString AppController::sessionsStoragePath() const
{
    if (m_repo && m_repo->isOpen() && !m_repo->vaultRootPath().isEmpty()) {
        return QDir(m_repo->vaultRootPath()).filePath(QStringLiteral(".miniobsidian/claudian_sessions.json"));
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty()) {
        return {};
    }
    return QDir(dir).filePath(QStringLiteral("claudian_sessions.json"));
}

void AppController::loadAiConversations()
{
    if (!qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_SESSION_STORE")
        && (QStandardPaths::isTestModeEnabled()
            || qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_SESSION_STORE")
            || QCoreApplication::applicationName().startsWith(QLatin1String("test_")))) {
        return;
    }
    const QString filePath = sessionsStoragePath();
    if (filePath.isEmpty()) {
        return;
    }
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return;
    }
    const QJsonArray arr = doc.object().value(QStringLiteral("sessions")).toArray();
    for (const QJsonValue& val : arr) {
        const QJsonObject obj = val.toObject();
        AiConversation conv;
        conv.id = obj.value(QStringLiteral("id")).toString();
        conv.title = obj.value(QStringLiteral("title")).toString();
        conv.updatedAtMs = obj.value(QStringLiteral("updatedAtMs")).toInteger(0);
        if (conv.updatedAtMs <= 0) {
            conv.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        }
        conv.archived = obj.value(QStringLiteral("archived")).toBool(false);
        if (conv.id.isEmpty()) {
            continue;
        }
        const QJsonArray msgs = obj.value(QStringLiteral("messages")).toArray();
        for (const QJsonValue& mv : msgs) {
            const QJsonObject mo = mv.toObject();
            const QString role = mo.value(QStringLiteral("role")).toString();
            const QString content = mo.value(QStringLiteral("content")).toString();
            if (!role.isEmpty() && !content.isEmpty()) {
                conv.messages.push_back(AiMessage{role, content});
            }
        }
        m_aiConversations.push_back(conv);
    }
    if (!m_aiConversations.isEmpty()) {
        m_activeAiSessionId = doc.object().value(QStringLiteral("activeId")).toString();
        if (m_activeAiSessionId.isEmpty()) {
            m_activeAiSessionId = m_aiConversations.first().id;
        }
    }
}

void AppController::saveAiConversations() const
{
    if (!qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_SESSION_STORE")
        && (QStandardPaths::isTestModeEnabled()
            || qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_SESSION_STORE")
            || QCoreApplication::applicationName().startsWith(QLatin1String("test_")))) {
        return;
    }
    const QString filePath = sessionsStoragePath();
    if (filePath.isEmpty()) {
        return;
    }
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QJsonArray arr;
    for (const AiConversation& conv : m_aiConversations) {
        if (conv.messages.isEmpty()) {
            continue;
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), conv.id);
        obj.insert(QStringLiteral("title"), conv.title);
        obj.insert(QStringLiteral("updatedAtMs"), conv.updatedAtMs);
        obj.insert(QStringLiteral("archived"), conv.archived);
        QJsonArray msgs;
        const int startIdx = qMax(0, conv.messages.size() - 40);
        for (int i = startIdx; i < conv.messages.size(); ++i) {
            QJsonObject mo;
            mo.insert(QStringLiteral("role"), conv.messages.at(i).role);
            mo.insert(QStringLiteral("content"), conv.messages.at(i).content);
            msgs.append(mo);
        }
        obj.insert(QStringLiteral("messages"), msgs);
        arr.append(obj);
    }
    QJsonObject root;
    root.insert(QStringLiteral("activeId"), m_activeAiSessionId);
    root.insert(QStringLiteral("sessions"), arr);
    QFile f(filePath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    }
}

void AppController::onAiNewConversationRequested()
{
    cancelAiRequest();
    AiConversation fresh;
    fresh.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    fresh.title = QStringLiteral("新对话");
    fresh.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    m_aiConversations.prepend(fresh);
    if (m_aiConversations.size() > 30) {
        m_aiConversations.resize(30);
    }
    m_activeAiSessionId = fresh.id;
    if (auto* cli = qobject_cast<LocalCliAiBackend*>(m_cliBackend.get())) {
        cli->setConversationSession(m_activeAiSessionId);
    }
    syncAiConversationsToWindow();
    if (m_window) {
        m_window->loadAiConversationMessages({});
    }
}

void AppController::onAiSelectConversationRequested(const QString& sessionId)
{
    cancelAiRequest();
    for (const AiConversation& conv : m_aiConversations) {
        if (conv.id == sessionId) {
            m_activeAiSessionId = sessionId;
            if (auto* cli = qobject_cast<LocalCliAiBackend*>(m_cliBackend.get())) {
                cli->setConversationSession(m_activeAiSessionId);
            }
            syncAiConversationsToWindow();
            if (m_window) {
                m_window->loadAiConversationMessages(conv.messages);
            }
            return;
        }
    }
}

void AppController::onAiRenameConversationRequested(const QString& sessionId, const QString& newTitle)
{
    const QString clean = newTitle.trimmed();
    if (sessionId.isEmpty() || clean.isEmpty()) {
        return;
    }
    for (AiConversation& conv : m_aiConversations) {
        if (conv.id == sessionId) {
            conv.title = clean;
            conv.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
            saveAiConversations();
            syncAiConversationsToWindow();
            return;
        }
    }
}

void AppController::onAiToggleArchiveConversationRequested(const QString& sessionId)
{
    if (sessionId.isEmpty()) {
        return;
    }
    for (AiConversation& conv : m_aiConversations) {
        if (conv.id == sessionId) {
            conv.archived = !conv.archived;
            saveAiConversations();
            syncAiConversationsToWindow();
            return;
        }
    }
}

void AppController::onAiDeleteConversationRequested(const QString& sessionId)
{
    for (int i = 0; i < m_aiConversations.size(); ++i) {
        if (m_aiConversations.at(i).id == sessionId) {
            m_aiConversations.removeAt(i);
            break;
        }
    }
    if (m_activeAiSessionId == sessionId) {
        m_activeAiSessionId = m_aiConversations.isEmpty() ? QString() : m_aiConversations.first().id;
        if (m_window) {
            m_window->loadAiConversationMessages(
                m_aiConversations.isEmpty() ? QVector<AiMessage>{} : m_aiConversations.first().messages);
        }
    }
    saveAiConversations();
    syncAiConversationsToWindow();
}

void AppController::onAiExportConversationRequested()
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }
    const AiConversation& conv = ensureActiveAiConversation();
    if (conv.messages.isEmpty()) {
        return;
    }
    QStringList mdLines;
    const QString title = conv.title.isEmpty() ? QStringLiteral("Claudian 对话记录") : conv.title;
    mdLines << QStringLiteral("# %1\n").arg(title);
    for (const AiMessage& msg : conv.messages) {
        const QString heading = (msg.role == QLatin1String("user"))
            ? QStringLiteral("## 用户")
            : QStringLiteral("## Claudian");
        mdLines << heading << msg.content.trimmed() << QString();
    }
    const QString relPath = QStringLiteral("Claudian导出/%1-%2.md")
                                .arg(title.left(24).remove(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]"))))
                                .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    const QString body = mdLines.join(QLatin1Char('\n'));
    QString err;
    suppressWatcherTemporarily(600);
    const ParsedNote parsed = m_engine->parseNote(relPath, body);
    if (!m_repo->createNote(relPath, body, parsed, &err)) {
        emit errorOccurred(err);
        return;
    }
    refreshVaultViews(true, false);
    openAndRenderNote(relPath);
}

QString AppController::executeAiToolCall(const QString& toolName,
                                         const QJsonObject& args,
                                         QVector<AiFileAction>* proposedActions) const
{
    if (!m_repo || !m_repo->isOpen()) {
        return QStringLiteral("{\"error\":\"当前未打开知识库\"}");
    }

    if (toolName == QLatin1String("search_notes")) {
        const QString q = args.value(QStringLiteral("query")).toString().trimmed();
        const SearchQuerySpec spec = m_engine ? m_engine->parseSearchQuery(q) : SearchQuerySpec{q, {q}};
        const QVector<SearchHit> hits = m_repo->searchNotesAdvanced(spec);
        QJsonArray arr;
        const int limit = qMin<int>(12, hits.size());
        for (int i = 0; i < limit; ++i) {
            QJsonObject item;
            item.insert(QStringLiteral("relPath"), hits.at(i).relPath);
            item.insert(QStringLiteral("title"), hits.at(i).title);
            item.insert(QStringLiteral("snippet"), hits.at(i).snippet);
            arr.append(item);
        }
        return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    }

    if (toolName == QLatin1String("read_note")) {
        const QString relPath = sanitizeRelativeNotePath(args.value(QStringLiteral("relPath")).toString());
        if (relPath.isEmpty()) {
            return QStringLiteral("{\"error\":\"无效的笔记路径\"}");
        }
        const auto doc = m_repo->readNote(relPath);
        if (!doc.has_value()) {
            return QStringLiteral("{\"error\":\"笔记不存在: %1\"}").arg(relPath);
        }
        return doc->content.left(6000);
    }

    if (toolName == QLatin1String("list_notes")) {
        const QString prefix = args.value(QStringLiteral("folderPrefix")).toString().trimmed();
        const QVector<NoteMeta> all = m_repo->listAllNotes();
        QJsonArray paths;
        for (const NoteMeta& meta : all) {
            if (!prefix.isEmpty() && !meta.relPath.startsWith(prefix, Qt::CaseInsensitive)) {
                continue;
            }
            paths.append(meta.relPath);
            if (paths.size() >= 60) {
                break;
            }
        }
        return QString::fromUtf8(QJsonDocument(paths).toJson(QJsonDocument::Compact));
    }

    if (toolName == QLatin1String("get_backlinks")) {
        const QString relPath = sanitizeRelativeNotePath(args.value(QStringLiteral("relPath")).toString());
        if (relPath.isEmpty()) {
            return QStringLiteral("{\"error\":\"无效的笔记路径\"}");
        }
        const QVector<NoteLink> incoming = m_repo->getBacklinks(relPath);
        QJsonArray backlinks;
        for (const NoteLink& link : incoming) {
            QJsonObject obj;
            obj.insert(QStringLiteral("sourcePath"), link.sourcePath);
            obj.insert(QStringLiteral("context"), link.contextSnippet);
            backlinks.append(obj);
            if (backlinks.size() >= 25) {
                break;
            }
        }
        return QString::fromUtf8(QJsonDocument(backlinks).toJson(QJsonDocument::Compact));
    }

    if (toolName == QLatin1String("list_properties")) {
        const QString key = args.value(QStringLiteral("key")).toString().trimmed();
        if (key.isEmpty()) {
            const QVector<QPair<QString, int>> stats = m_repo->listPropertyKeyStats();
            QJsonArray arr;
            const int limit = qMin<int>(40, stats.size());
            for (int i = 0; i < limit; ++i) {
                QJsonObject item;
                item.insert(QStringLiteral("key"), stats.at(i).first);
                item.insert(QStringLiteral("count"), stats.at(i).second);
                arr.append(item);
            }
            return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        }
        const QStringList vals = m_repo->listPropertyValues(key, 50);
        QJsonObject out;
        out.insert(QStringLiteral("key"), key);
        out.insert(QStringLiteral("values"), QJsonArray::fromStringList(vals));
        return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
    }

    if (toolName == QLatin1String("query_base")) {
        QString cleanBase = args.value(QStringLiteral("baseRelPath")).toString().trimmed();
        cleanBase.replace(u'\\', u'/');
        while (cleanBase.startsWith(QStringLiteral("./"))) {
            cleanBase = cleanBase.mid(2);
        }
        if (cleanBase.isEmpty() || cleanBase.startsWith(u'/') || cleanBase.contains(u':')
            || cleanBase.split(u'/').contains(QStringLiteral(".."))
            || !cleanBase.endsWith(QStringLiteral(".base"), Qt::CaseInsensitive)) {
            return QStringLiteral("{\"error\":\"无效的 .base 路径\"}");
        }
        const QString viewName = args.value(QStringLiteral("viewName")).toString().trimmed();
        const QString ctxPath = sanitizeRelativeNotePath(args.value(QStringLiteral("contextRelPath")).toString());
        const BaseTableResult res = BaseQueryEngine::evaluateFile(*m_repo, cleanBase, viewName, ctxPath);
        if (res.columns.isEmpty() && res.availableViews.isEmpty()) {
            return QStringLiteral("{\"error\":\"未找到或无法解析数据库文件: %1\"}").arg(cleanBase);
        }
        QJsonObject out;
        out.insert(QStringLiteral("basePath"), res.basePath);
        out.insert(QStringLiteral("viewName"), res.viewName);
        out.insert(QStringLiteral("availableViews"), QJsonArray::fromStringList(res.availableViews));
        out.insert(QStringLiteral("columns"), QJsonArray::fromStringList(res.columns));
        out.insert(QStringLiteral("totalRows"), res.rows.size());
        QJsonArray rowsArr;
        const int rowLimit = qMin<int>(30, res.rows.size());
        for (int r = 0; r < rowLimit; ++r) {
            QJsonObject rowObj;
            if (r < res.rowPaths.size() && !res.rowPaths.at(r).isEmpty()) {
                rowObj.insert(QStringLiteral("path"), res.rowPaths.at(r));
            }
            rowObj.insert(QStringLiteral("cells"), QJsonArray::fromStringList(res.rows.at(r)));
            rowsArr.append(rowObj);
        }
        out.insert(QStringLiteral("rows"), rowsArr);
        return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
    }

    if (toolName == QLatin1String("propose_file_action")) {
        const QString typeStr = args.value(QStringLiteral("type")).toString().trimmed().toLower();
        const QString target = sanitizeRelativeNotePath(args.value(QStringLiteral("targetRelPath")).toString());
        const QString content = args.value(QStringLiteral("content")).toString();
        const QString desc = args.value(QStringLiteral("description")).toString();
        if (target.isEmpty()) {
            return QStringLiteral("{\"error\":\"无效的 targetRelPath\"}");
        }
        AiFileAction act;
        act.targetRelPath = target;
        act.content = content;
        act.description = desc.isEmpty() ? QStringLiteral("AI 建议修改 %1").arg(target) : desc;
        if (typeStr == QLatin1String("replace")) {
            act.type = AiActionType::ReplaceNote;
        } else if (typeStr == QLatin1String("append")) {
            act.type = AiActionType::AppendNote;
        } else if (typeStr == QLatin1String("insert_links")) {
            act.type = AiActionType::InsertLinks;
        } else {
            act.type = AiActionType::CreateNote;
        }
        if (proposedActions) {
            proposedActions->push_back(act);
        }
        return QStringLiteral("{\"status\":\"proposed\",\"target\":\"%1\"}").arg(target);
    }

    return QStringLiteral("{\"error\":\"未知工具: %1\"}").arg(toolName);
}

void AppController::onAiRegenerateRequested()
{
    if (m_lastAiPrompt.isEmpty()) {
        return;
    }
    AiConversation& conv = ensureActiveAiConversation();
    if (auto* cli = qobject_cast<LocalCliAiBackend*>(m_cliBackend.get())) {
        cli->invalidateSession(m_activeAiSessionId);
    }
    if (!conv.messages.isEmpty() && conv.messages.last().role == QLatin1String("assistant")) {
        conv.messages.removeLast();
    }
    if (!conv.messages.isEmpty() && conv.messages.last().role == QLatin1String("user")) {
        conv.messages.removeLast();
    }
    if (m_window) {
        m_window->loadAiConversationMessages(conv.messages);
        m_window->prepareAiResend(m_lastAiPrompt);
    }
    onAiSendWithContextRequested(m_lastAiPrompt, m_lastAiIncludeLinked, m_lastAiExtraPaths);
}

void AppController::onAiSendRequested(const QString& prompt, bool includeLinkedNotes)
{
    onAiSendWithContextRequested(prompt, includeLinkedNotes, {});
}

void AppController::onAiSendWithContextRequested(const QString& prompt,
                                                 bool includeLinkedNotes,
                                                 const QStringList& extraRelPaths)
{
    IAiBackend* backend = activeAiBackend();
    if (!backend) {
        const QString err = QStringLiteral("未找到可用的 AI 后端");
        if (m_window) {
            m_window->appendAiChunk(QStringLiteral("\n> **错误**：%1\n").arg(err));
            m_window->setAiStatus(QStringLiteral("请求失败"));
        }
        emit errorOccurred(err);
        return;
    }

    AiConversation& conv = ensureActiveAiConversation();

    AiRequest request;
    request.userPrompt = prompt;

    // Attach bounded multi-turn history (last 16 messages, <= 24000 chars).
    int historyChars = 0;
    const int minIdx = qMax(0, conv.messages.size() - 16);
    QVector<AiMessage> boundedHistory;
    for (int i = conv.messages.size() - 1; i >= minIdx; --i) {
        const AiMessage& msg = conv.messages.at(i);
        if (historyChars + msg.content.size() > 24000 && !boundedHistory.isEmpty()) {
            break;
        }
        historyChars += msg.content.size();
        boundedHistory.prepend(msg);
    }
    request.history = boundedHistory;

    if (m_repo && m_repo->isOpen()) {
        flushPendingSaves();
        request.vaultRootPath = m_repo->vaultRootPath();

        QSet<QString> seenPaths;
        if (!m_activeRelPath.isEmpty()) {
            const std::optional<NoteDocument> activeDoc = m_repo->readNote(m_activeRelPath);
            if (activeDoc.has_value()) {
                request.activeNote = *activeDoc;
                seenPaths.insert(m_activeRelPath);
            }
        }

        auto appendNeighbor = [&](const QString& neighborPath) {
            if (neighborPath.isEmpty() || seenPaths.contains(neighborPath)
                || request.linkedNotes.size() >= kMaxLinkedContextNotes) {
                return;
            }
            seenPaths.insert(neighborPath);
            const std::optional<NoteDocument> neighborDoc = m_repo->readNote(neighborPath);
            if (neighborDoc.has_value()) {
                request.linkedNotes.push_back(*neighborDoc);
            }
        };

        // Explicit @mentioned notes take priority in the linked context budget.
        for (const QString& extra : extraRelPaths) {
            const QString norm = sanitizeRelativeNotePath(extra);
            if (!norm.isEmpty()) {
                appendNeighbor(norm);
            }
        }

        if (includeLinkedNotes && !m_activeRelPath.isEmpty()) {
            const QVector<NoteLink> outgoing = m_repo->getOutgoingLinks(m_activeRelPath);
            for (const NoteLink& link : outgoing) {
                if (link.resolved && !link.targetPath.isEmpty()) {
                    appendNeighbor(link.targetPath);
                }
            }

            const QVector<NoteLink> incoming = m_repo->getBacklinks(m_activeRelPath);
            for (const NoteLink& link : incoming) {
                appendNeighbor(link.sourcePath);
            }
        }
    }

    if (conv.messages.isEmpty()) {
        QString title = prompt.simplified();
        if (title.size() > 22) {
            title = title.left(22) + QStringLiteral("…");
        }
        if (!title.isEmpty()) {
            conv.title = title;
        }
    }
    conv.messages.push_back(AiMessage{QStringLiteral("user"), prompt});
    conv.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    m_lastAiPrompt = prompt;
    m_lastAiIncludeLinked = includeLinkedNotes;
    m_lastAiExtraPaths = extraRelPaths;
    saveAiConversations();
    syncAiConversationsToWindow();

    if (backend == m_cliBackend.get()) {
        if (auto* cli = qobject_cast<LocalCliAiBackend*>(m_cliBackend.get())) {
            cli->setConversationSession(conv.id);
        }
    }
    backend->sendRequest(request, m_aiConfig);
}

void AppController::cancelAiConnectionTest()
{
    m_testTimeoutTimer.stop();
    if (!m_testBackend) {
        return;
    }
    IAiBackend* raw = m_testBackend.release();
    disconnect(raw, nullptr, this, nullptr);
    raw->cancel();
    raw->deleteLater();
}

void AppController::onAiTestConnectionRequested(const AiConfig& config)
{
    cancelAiConnectionTest();

    std::unique_ptr<IAiBackend> backend;
    if (config.backendType == AiBackendType::LocalCli) {
        backend = std::make_unique<LocalCliAiBackend>(this);
    } else {
        auto http = std::make_unique<HttpApiAiBackend>(nullptr, this);
        http->setTransferTimeoutMs(18000);
        backend = std::move(http);
    }

    IAiBackend* rawBackend = backend.get();
    m_testBackend = std::move(backend);

    connect(rawBackend, &IAiBackend::finished,
            this, [this, rawBackend](const QString& fullText) {
                if (m_testBackend.get() != rawBackend) {
                    return;
                }
                const qint64 elapsed = m_testElapsedTimer.isValid() ? m_testElapsedTimer.elapsed() : 0;
                cancelAiConnectionTest();
                QString preview = fullText.trimmed().simplified();
                if (preview.size() > 80) {
                    preview = preview.left(80) + QStringLiteral("…");
                }
                if (preview.isEmpty()) {
                    preview = QStringLiteral("（无文本内容）");
                }
                if (m_window) {
                    m_window->setAiTestResult(
                        true,
                        QStringLiteral("连接成功（%1 ms）：%2").arg(elapsed).arg(preview));
                }
            });

    connect(rawBackend, &IAiBackend::errorOccurred,
            this, [this, rawBackend](const QString& err) {
                if (m_testBackend.get() != rawBackend) {
                    return;
                }
                const qint64 elapsed = m_testElapsedTimer.isValid() ? m_testElapsedTimer.elapsed() : 0;
                cancelAiConnectionTest();
                if (m_window) {
                    m_window->setAiTestResult(
                        false,
                        QStringLiteral("连接失败（%1 ms）：%2").arg(elapsed).arg(err));
                }
            });

    AiRequest testReq;
    testReq.userPrompt = QStringLiteral("Reply with OK only.");
    m_testElapsedTimer.restart();
    m_testTimeoutTimer.start(config.backendType == AiBackendType::LocalCli ? 25000 : 20000);
    rawBackend->sendRequest(testReq, config);
}

void AppController::onAiActionApplyRequested(const AiFileAction& action)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }

    const QString normPath = sanitizeRelativeNotePath(action.targetRelPath);
    if (normPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("拒绝写入越界或非法路径: ") + action.targetRelPath);
        return;
    }

    const std::optional<NoteDocument> existing = m_repo->readNote(normPath);
    UndoSnapshot snapshot;
    snapshot.relPath = normPath;
    snapshot.existed = existing.has_value();
    if (existing.has_value()) {
        snapshot.previousContent = existing->content;
    }

    QString targetContent = action.content;
    if ((action.type == AiActionType::AppendNote || action.type == AiActionType::InsertLinks)
        && existing.has_value()) {
        targetContent = existing->content;
        if (!targetContent.isEmpty() && !targetContent.endsWith(QLatin1Char('\n'))) {
            targetContent.append(QLatin1Char('\n'));
        }
        targetContent.append(action.content);
    }

    suppressWatcherTemporarily();
    QString err;
    const ParsedNote parsed = m_engine->parseNote(normPath, targetContent);
    const bool ok = existing.has_value()
        ? m_repo->saveNote(normPath, targetContent, parsed, &err)
        : m_repo->createNote(normPath, targetContent, parsed, &err);

    if (!ok) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("应用 AI 修改失败: ") + normPath : err);
        return;
    }

    m_undoSnapshots.push_back(snapshot);
    if (m_window) {
        m_window->setAiUndoDepth(m_undoSnapshots.size());
        m_window->appendAiAppliedFileChip(normPath, action.description);
    }
    const qint64 diskMtime = m_repo->getDiskMtimeMs(normPath);
    if (diskMtime > 0) {
        m_loadedMtimeMs.insert(normPath, diskMtime);
    }
    m_dirtyNotes.remove(normPath);
    m_pendingSaves.remove(normPath);

    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
    if (normPath == m_activeRelPath) {
        openAndRenderNote(normPath);
    }
}

bool AppController::undoLastAiAction()
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || m_undoSnapshots.isEmpty()) {
        return false;
    }

    suppressWatcherTemporarily();
    const UndoSnapshot snapshot = m_undoSnapshots.takeLast();
    QString err;
    bool ok = false;

    if (!snapshot.existed) {
        ok = m_repo->deleteNote(snapshot.relPath, &err);
        m_loadedMtimeMs.remove(snapshot.relPath);
        if (m_activeRelPath == snapshot.relPath) {
            m_activeRelPath.clear();
        }
    } else {
        const ParsedNote parsed = m_engine->parseNote(snapshot.relPath, snapshot.previousContent);
        if (m_repo->readNote(snapshot.relPath).has_value()) {
            ok = m_repo->saveNote(snapshot.relPath, snapshot.previousContent, parsed, &err);
        } else {
            ok = m_repo->createNote(snapshot.relPath, snapshot.previousContent, parsed, &err);
        }
        if (ok) {
            const qint64 mtime = m_repo->getDiskMtimeMs(snapshot.relPath);
            if (mtime > 0) {
                m_loadedMtimeMs.insert(snapshot.relPath, mtime);
            }
        }
    }

    if (!ok) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("撤销 AI 修改失败") : err);
        return false;
    }

    if (m_window) {
        m_window->setAiUndoDepth(m_undoSnapshots.size());
    }

    invalidateVaultRenderCache(m_repo->vaultRootPath());
    refreshVaultViews(true, false);
    rebuildFileWatcher();
    if (!m_activeRelPath.isEmpty() && m_activeRelPath == snapshot.relPath) {
        openAndRenderNote(m_activeRelPath);
    }
    return true;
}

void AppController::onRenameTagRequested(const QString& oldTag, const QString& newTag)
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }

    flushPendingSaves();
    suppressWatcherTemporarily();

    QString err;
    const int updated = m_repo->renameTagAcrossVault(oldTag, newTag, &err);
    if (!err.isEmpty()) {
        emit errorOccurred(err);
        return;
    }

    if (updated > 0) {
        const QStringList trackedKeys = m_loadedMtimeMs.keys();
        for (const QString& key : trackedKeys) {
            if (!m_dirtyNotes.contains(key)) {
                const qint64 mtime = m_repo->getDiskMtimeMs(key);
                if (mtime > 0) {
                    m_loadedMtimeMs.insert(key, mtime);
                }
            }
        }
    }

    refreshVaultViews(true, false);
    if (!m_activeRelPath.isEmpty()) {
        openAndRenderNote(m_activeRelPath);
    }
}

void AppController::onBaseTableRequested(const QString& baseRelPath, const QString& viewName)
{
    if (!m_repo || !m_repo->isOpen() || !m_window || baseRelPath.trimmed().isEmpty()) {
        return;
    }
    const BaseTableResult result =
        BaseQueryEngine::evaluateFile(*m_repo, baseRelPath, viewName, m_activeRelPath);
    m_window->openBaseTableTab(result);
}

QString AppController::expandBaseEmbeds(const QString& markdown,
                                        const QString& contextRelPath) const
{
    if (!m_repo || !m_repo->isOpen()
        || !markdown.contains(QStringLiteral(".base"), Qt::CaseInsensitive)) {
        return markdown;
    }
    static const QRegularExpression embedRe(
        QStringLiteral(R"(!\[\[([^\]|#\r\n]+\.base)(?:#([^\]|\r\n]+))?(?:\|[^\]\r\n]+)?\]\])"),
        QRegularExpression::CaseInsensitiveOption);

    auto matches = embedRe.globalMatch(markdown);
    if (!matches.hasNext()) {
        return markdown;
    }

    const QStringList attachments = m_repo->listAttachments();
    auto resolveBasePath = [&](const QString& target) -> QString {
        QString clean = target.trimmed();
        clean.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (clean.startsWith(QLatin1Char('/'))) {
            clean.remove(0, 1);
        }
        for (const QString& att : attachments) {
            if (att.compare(clean, Qt::CaseInsensitive) == 0) {
                return att;
            }
        }
        const QString baseName = QFileInfo(clean).fileName();
        for (const QString& att : attachments) {
            if (QFileInfo(att).fileName().compare(baseName, Qt::CaseInsensitive) == 0) {
                return att;
            }
        }
        return {};
    };

    QString out;
    out.reserve(markdown.size() + 256);
    int cursor = 0;
    while (matches.hasNext()) {
        const QRegularExpressionMatch m = matches.next();
        const QString target = m.captured(1);
        const QString viewName = m.captured(2);
        const QString baseRelPath = resolveBasePath(target);
        out += QStringView(markdown).mid(cursor, m.capturedStart() - cursor);
        if (!baseRelPath.isEmpty()) {
            const BaseTableResult table =
                BaseQueryEngine::evaluateFile(*m_repo, baseRelPath, viewName, contextRelPath);
            const QString tableMd = BaseQueryEngine::toMarkdownTable(table, 100);
            if (!tableMd.isEmpty()) {
                out += QStringLiteral("\n\n") + tableMd + QStringLiteral("\n\n");
                cursor = m.capturedEnd();
                continue;
            }
        }
        out += m.captured(0);
        cursor = m.capturedEnd();
    }
    out += QStringView(markdown).mid(cursor);
    return out;
}

bool AppController::buildDisplayNote(const QString& relPath,
                                   NoteDocument* outDoc,
                                   QString* outPreviewMd) const
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || relPath.isEmpty() || !outDoc || !outPreviewMd) {
        return false;
    }
    const std::optional<NoteDocument> doc = m_repo->readNote(relPath);
    if (!doc.has_value()) {
        return false;
    }
    *outDoc = *doc;
    outDoc->content = normalizeLineEndingsToLf(outDoc->content);
    const QString expanded = expandBaseEmbeds(outDoc->content, relPath);
    *outPreviewMd = m_engine->toPreviewMarkdown(
        expanded,
        [this, &relPath](const QString& target) {
            return m_repo->resolveLinkTarget(target, relPath);
        });
    return true;
}

void AppController::openAndRenderNote(const QString& relPath)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || relPath.isEmpty()) {
        return;
    }

    QString err;
    const std::optional<NoteDocument> doc = m_repo->readNote(relPath, &err);
    if (!doc.has_value()) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("无法打开笔记: ") + relPath : err);
        return;
    }

    NoteDocument displayDoc = *doc;
    displayDoc.content = normalizeLineEndingsToLf(displayDoc.content);

    m_activeRelPath = relPath;
    m_loadedMtimeMs.insert(relPath, displayDoc.meta.mtimeMs);
    m_dirtyNotes.remove(relPath);

    const QString expanded = expandBaseEmbeds(displayDoc.content, relPath);
    const QString previewMd = m_engine->toPreviewMarkdown(
        expanded,
        [this, &relPath](const QString& target) {
            return m_repo->resolveLinkTarget(target, relPath);
        });

    m_lastLivePreviewPath = relPath;
    m_lastLivePreviewRaw = displayDoc.content;

    if (m_window) {
        m_window->openNoteTab(displayDoc, previewMd);
        m_window->hideExternalChangedBanner(relPath);
    }
    refreshActiveBacklinks(relPath);
    emit noteOpened(relPath);
}

void AppController::suppressWatcherTemporarily(int ms)
{
    const qint64 until = QDateTime::currentMSecsSinceEpoch() + qMax(0, ms);
    if (until > m_suppressWatcherUntilMs) {
        m_suppressWatcherUntilMs = until;
    }
}

void AppController::rebuildFileWatcher()
{
    if (!m_repo || !m_repo->isOpen()) {
        const QStringList existing = m_fileWatcher.directories();
        if (!existing.isEmpty()) {
            m_fileWatcher.removePaths(existing);
        }
        return;
    }

    const QString rootPath = m_repo->vaultRootPath();
    if (rootPath.trimmed().isEmpty() || !QDir(rootPath).exists()) {
        return;
    }

    constexpr int kMaxWatchedDirs = 500;
    QStringList dirsToWatch{rootPath};
    QStringList queue{rootPath};
    while (!queue.isEmpty() && dirsToWatch.size() < kMaxWatchedDirs) {
        const QString cur = queue.takeFirst();
        const QFileInfoList entries = QDir(cur).entryInfoList(
            QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QFileInfo& info : entries) {
            const QString name = info.fileName();
            if (name.startsWith(QLatin1Char('.'))
                || name.compare(QStringLiteral("node_modules"), Qt::CaseInsensitive) == 0
                || name.compare(QStringLiteral("assets"), Qt::CaseInsensitive) == 0) {
                continue;
            }
            const QString absDir = info.absoluteFilePath();
            dirsToWatch.push_back(absDir);
            queue.push_back(absDir);
            if (dirsToWatch.size() >= kMaxWatchedDirs) {
                break;
            }
        }
    }

    const QSet<QString> desired(dirsToWatch.cbegin(), dirsToWatch.cend());
    const QStringList currentList = m_fileWatcher.directories();
    const QSet<QString> current(currentList.cbegin(), currentList.cend());

    QStringList toRemove;
    for (const QString& dir : currentList) {
        if (!desired.contains(dir)) {
            toRemove.push_back(dir);
        }
    }
    if (!toRemove.isEmpty()) {
        m_fileWatcher.removePaths(toRemove);
    }

    QStringList toAdd;
    for (const QString& dir : dirsToWatch) {
        if (!current.contains(dir)) {
            toAdd.push_back(dir);
        }
    }
    if (!toAdd.isEmpty()) {
        m_fileWatcher.addPaths(toAdd);
    }
}

void AppController::onWatcherTriggered()
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }
    invalidateVaultRenderCache(m_repo->vaultRootPath());
    syncVaultFromDisk(true);
    rebuildFileWatcher();
}

void AppController::refreshVaultViews(bool structureChanged, bool immediateGraph)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || !m_window) {
        return;
    }

    if (structureChanged) {
        const QVector<NoteMeta> notes = m_repo->listAllNotes();
        const QHash<QString, int> folderCounts = m_repo->folderNoteCounts();
        m_window->setNoteTree(notes, folderCounts);
        m_window->setAttachments(m_repo->listAttachments());
        m_window->setTemplates(m_repo->listTemplates());
    }

    const QVector<TagStat> tags = m_repo->listTagStats();
    m_window->setTagStats(tags);
    m_window->setPropertyKeyStats(m_repo->listPropertyKeyStats());
    m_window->setVaultSyncStatus(
        QStringLiteral("已同步 · %1")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))));
    refreshOpenBaseViews();

    scheduleAsyncGraphRecompute(immediateGraph ? 0 : m_graphDebounceMs);
}

void AppController::refreshOpenBaseViews()
{
    if (!m_repo || !m_repo->isOpen() || !m_window) {
        return;
    }
    const QVector<QPair<QString, QString>> openViews = m_window->openBaseViews();
    for (const auto& entry : openViews) {
        const BaseTableResult result =
            BaseQueryEngine::evaluateFile(*m_repo, entry.first, entry.second, m_activeRelPath);
        m_window->updateOpenBaseTableTab(result);
    }
    m_window->invalidateOpenNoteEmbeds(QStringLiteral(".base"));
}

void AppController::scheduleAsyncGraphRecompute(int delayMs)
{
    m_graphDirty = true;
    if (delayMs <= 0) {
        m_graphDebounceTimer.stop();
        dispatchAsyncGraphRecompute();
        return;
    }
    m_graphDebounceTimer.start(delayMs);
}

void AppController::dispatchAsyncGraphRecompute()
{
    m_graphDebounceTimer.stop();
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return;
    }

    // Snapshot SQLite data on the main thread; worker only touches pure-memory IKnowledgeEngine.
    const QVector<NoteMeta> notes = m_repo->listAllNotes();
    const QVector<NoteLink> allLinks = m_repo->getAllLinks();
    const GraphFilterOptions options = m_graphOptions;
    const quint64 generation = m_graphGeneration->fetch_add(1, std::memory_order_acq_rel) + 1;

    if (m_window) {
        m_window->setGraphLoading(true);
    }

    QPointer<AppController> self(this);
    auto engine = m_engine;
    auto genCounter = m_graphGeneration;

    m_graphPool.start([self, engine, notes, allLinks, options, generation, genCounter]() {
        if (genCounter->load(std::memory_order_acquire) != generation) {
            return;
        }
        const GraphData graph = engine->computeGraphLayoutEx(notes, allLinks, options);
        if (genCounter->load(std::memory_order_acquire) != generation) {
            return;
        }
        if (self) {
            QMetaObject::invokeMethod(
                self.data(),
                [self, generation, graph]() {
                    if (self) {
                        self->onAsyncGraphLayoutFinished(generation, graph);
                    }
                },
                Qt::QueuedConnection);
        }
    });
}

void AppController::onAsyncGraphLayoutFinished(quint64 generation, const GraphData& graph)
{
    if (!m_graphGeneration
        || generation != m_graphGeneration->load(std::memory_order_acquire)) {
        return;
    }

    m_graphDirty = false;
    if (m_window) {
        m_window->setGraphLoading(false);
        m_window->setGraphData(graph);
    }
    emit graphLayoutReady(graph);
}

void AppController::refreshActiveBacklinks(const QString& relPath)
{
    if (!m_repo || !m_repo->isOpen() || !m_window || relPath.isEmpty()) {
        return;
    }

    const QVector<NoteLink> outgoing = m_repo->getOutgoingLinks(relPath);
    const QVector<NoteLink> incoming = m_repo->getBacklinks(relPath);
    const QVector<UnlinkedMention> mentions = m_repo->findUnlinkedMentions(relPath, 50);

    m_window->setBacklinks(relPath, outgoing, incoming);
    m_window->setUnlinkedMentions(relPath, mentions);
    emit unlinkedMentionsReady(relPath, mentions);
}

int AppController::findHeadingLine(const QString& relPath,
                                   const QString& anchor,
                                   const QString& fallbackContent) const
{
    const QString targetKey = normalizeAnchorKey(anchor);
    if (targetKey.isEmpty()) {
        return -1;
    }

    QVector<QPair<int, QString>> headings = m_repo ? m_repo->getNoteHeadings(relPath)
                                                   : QVector<QPair<int, QString>>{};
    if (headings.isEmpty()) {
        QString text = fallbackContent;
        if (text.isEmpty() && m_repo) {
            const std::optional<NoteDocument> doc = m_repo->readNote(relPath);
            if (doc.has_value()) {
                text = doc->content;
            }
        }
        if (!text.isEmpty()) {
            headings = extractHeadingsFromMarkdown(text);
        }
    }

    for (const auto& entry : headings) {
        if (normalizeAnchorKey(entry.second) == targetKey) {
            return entry.first;
        }
    }
    QString dashedKey = targetKey;
    dashedKey.replace(QLatin1Char(' '), QLatin1Char('-'));
    for (const auto& entry : headings) {
        QString hKey = normalizeAnchorKey(entry.second);
        hKey.replace(QLatin1Char(' '), QLatin1Char('-'));
        if (hKey == dashedKey) {
            return entry.first;
        }
    }
    return -1;
}

QStringList AppController::collectHeadingTexts(const QString& relPath) const
{
    QStringList result;
    QVector<QPair<int, QString>> headings = m_repo ? m_repo->getNoteHeadings(relPath)
                                                   : QVector<QPair<int, QString>>{};
    if (headings.isEmpty() && m_repo) {
        const std::optional<NoteDocument> doc = m_repo->readNote(relPath);
        if (doc.has_value()) {
            headings = extractHeadingsFromMarkdown(doc->content);
        }
    }
    result.reserve(headings.size());
    for (const auto& entry : headings) {
        result.push_back(entry.second);
    }
    return result;
}

} // namespace miniobsidian
