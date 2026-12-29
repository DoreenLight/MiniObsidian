#include "app/AiConfigStore.h"
#include "app/AppController.h"
#include "app/HttpApiAiBackend.h"
#include "app/LocalCliAiBackend.h"
#include "ui/MainWindow.h"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSizeF>

namespace miniobsidian {

namespace {

constexpr int kMaxLinkedContextNotes = 12;

QString normalizeLineEndingsToLf(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

QString cleanWikilinkTarget(const QString& rawTarget)
{
    QString target = rawTarget.trimmed();
    const int pipeIdx = target.indexOf(QLatin1Char('|'));
    if (pipeIdx >= 0) {
        target = target.left(pipeIdx);
    }
    const int hashIdx = target.indexOf(QLatin1Char('#'));
    if (hashIdx >= 0) {
        target = target.left(hashIdx);
    }
    return target.trimmed();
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
{
    m_saveDebounceTimer.setSingleShot(true);
    m_saveDebounceTimer.setInterval(m_saveDebounceMs);
    connect(&m_saveDebounceTimer, &QTimer::timeout,
            this, &AppController::flushPendingSaves);

    m_searchDebounceTimer.setSingleShot(true);
    m_searchDebounceTimer.setInterval(m_searchDebounceMs);
    connect(&m_searchDebounceTimer, &QTimer::timeout,
            this, &AppController::executePendingSearch);

    connectWindowSignals();
    connectAiBackendSignals(m_httpBackend.get());
    connectAiBackendSignals(m_cliBackend.get());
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
    connect(m_window, &MainWindow::wikilinkClicked,
            this, &AppController::onWikilinkClicked);
    connect(m_window, &MainWindow::searchRequested,
            this, &AppController::onSearchRequested);
    connect(m_window, &MainWindow::refactorRequested,
            this, &AppController::onRefactorRequested);
    connect(m_window, &MainWindow::reloadExternalRequested,
            this, &AppController::onReloadExternalRequested);
    connect(m_window, &MainWindow::aiSendRequested,
            this, &AppController::onAiSendRequested);
    connect(m_window, &MainWindow::aiActionApplyRequested,
            this, &AppController::onAiActionApplyRequested);
    connect(m_window, &MainWindow::aiConfigChanged,
            this, [this](const AiConfig& config) {
                setAiConfig(config, true);
            });
    connect(m_window, &MainWindow::aiCancelRequested,
            this, &AppController::cancelAiRequest);
    connect(m_window, &MainWindow::aiUndoRequested,
            this, [this]() {
                undoLastAiAction();
            });
    connect(m_window, &MainWindow::renameTagRequested,
            this, &AppController::onRenameTagRequested);
}

void AppController::connectAiBackendSignals(IAiBackend* backend)
{
    if (!backend) {
        return;
    }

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
                    m_window->setAiStatus(err);
                }
                emit errorOccurred(err);
            });

    connect(backend, &IAiBackend::finished,
            this, [this, backend](const QString& fullText) {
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
                            m_window->showAiActions(actions);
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
    if (!folder.isEmpty() && !path.contains(QLatin1Char('/'))) {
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

    if (m_window) {
        m_window->setVaultPath(vaultRootPath);
    }

    syncVaultFromDisk(false);
    refreshVaultViews();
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

    if (anyIndexChanged) {
        refreshVaultViews();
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
        }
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

    for (auto it = toSave.cbegin(); it != toSave.cend(); ++it) {
        if (saveNoteImmediate(it.key(), it.value())) {
            savedAny = true;
            if (it.key() == m_activeRelPath) {
                activeSaved = true;
            }
        }
    }

    if (savedAny) {
        refreshVaultViews();
    }
    if (activeSaved && !m_activeRelPath.isEmpty()) {
        openAndRenderNote(m_activeRelPath);
    }
}

bool AppController::saveNoteImmediate(const QString& relPath, const QString& content)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine) {
        return false;
    }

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

    const QString normPath = sanitizeRelativeNotePath(relPath);
    if (normPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("无效的笔记路径: ") + relPath);
        return;
    }

    const QString title = QFileInfo(normPath).completeBaseName();
    QString initialContent = QStringLiteral("# %1\n\n").arg(title);

    if (!templateRelPath.isEmpty()) {
        const std::optional<QString> tpl = m_repo->readTemplate(templateRelPath);
        if (tpl.has_value()) {
            initialContent = m_engine->renderTemplate(*tpl, title);
        }
    }

    const ParsedNote parsed = m_engine->parseNote(normPath, initialContent);
    QString err;
    if (!m_repo->createNote(normPath, initialContent, parsed, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("创建笔记失败: ") + normPath : err);
        return;
    }

    refreshVaultViews();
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

    refreshVaultViews();
    if (m_activeRelPath == oldRelPath) {
        openAndRenderNote(newRelPath);
    } else if (!m_activeRelPath.isEmpty()) {
        openAndRenderNote(m_activeRelPath);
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

    QString err;
    if (!m_repo->deleteNote(relPath, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("删除笔记失败: ") + relPath : err);
        return;
    }

    if (m_activeRelPath == relPath) {
        m_activeRelPath.clear();
    }
    refreshVaultViews();
}

void AppController::onWikilinkClicked(const QString& targetTitle)
{
    if (!m_repo || !m_repo->isOpen()) {
        return;
    }

    flushPendingSaves();

    const QString cleanTarget = cleanWikilinkTarget(targetTitle);
    if (cleanTarget.isEmpty()) {
        return;
    }

    const QString resolved = m_repo->resolveLinkTarget(cleanTarget, m_activeRelPath);
    if (!resolved.isEmpty()) {
        openAndRenderNote(resolved);
        return;
    }

    const QString newRelPath = sanitizeRelativeNotePath(cleanTarget);
    if (newRelPath.isEmpty()) {
        emit errorOccurred(QStringLiteral("无法从双链创建笔记: ") + targetTitle);
        return;
    }
    onCreateNoteRequested(newRelPath, {});
}

void AppController::onSearchRequested(const QString& query, const QString& tagFilter)
{
    m_pendingSearchQuery = query;
    m_pendingSearchTag = tagFilter;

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
        return;
    }

    const QVector<SearchHit> hits = m_repo->searchNotes(q, tag);
    m_window->setSearchHits(hits);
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

    const ParsedNote newParsed = m_engine->parseNote(newRelPath, res.newNoteContent);
    if (!m_repo->createNote(newRelPath, res.newNoteContent, newParsed, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("创建抽离笔记失败: ") + newRelPath : err);
        return;
    }

    if (!saveNoteImmediate(relPath, res.updatedSourceContent)) {
        return;
    }

    refreshVaultViews();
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

    refreshVaultViews();
    openAndRenderNote(relPath);
}

void AppController::onAiSendRequested(const QString& prompt, bool includeLinkedNotes)
{
    IAiBackend* backend = activeAiBackend();
    if (!m_repo || !m_repo->isOpen() || !backend) {
        return;
    }

    flushPendingSaves();

    AiRequest request;
    request.userPrompt = prompt;
    request.vaultRootPath = m_repo->vaultRootPath();

    if (!m_activeRelPath.isEmpty()) {
        const std::optional<NoteDocument> activeDoc = m_repo->readNote(m_activeRelPath);
        if (activeDoc.has_value()) {
            request.activeNote = *activeDoc;
        }

        if (includeLinkedNotes) {
            QSet<QString> seenPaths;
            seenPaths.insert(m_activeRelPath);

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

    backend->sendRequest(request, m_aiConfig);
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
    const qint64 diskMtime = m_repo->getDiskMtimeMs(normPath);
    if (diskMtime > 0) {
        m_loadedMtimeMs.insert(normPath, diskMtime);
    }
    m_dirtyNotes.remove(normPath);
    m_pendingSaves.remove(normPath);

    refreshVaultViews();
    if (normPath == m_activeRelPath) {
        openAndRenderNote(normPath);
    }
}

bool AppController::undoLastAiAction()
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || m_undoSnapshots.isEmpty()) {
        return false;
    }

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

    refreshVaultViews();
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

    refreshVaultViews();
    if (!m_activeRelPath.isEmpty()) {
        openAndRenderNote(m_activeRelPath);
    }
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

    const QString previewMd = m_engine->toPreviewMarkdown(
        displayDoc.content,
        [this, &relPath](const QString& target) {
            return m_repo->resolveLinkTarget(target, relPath);
        });

    if (m_window) {
        m_window->openNoteTab(displayDoc, previewMd);
        m_window->hideExternalChangedBanner(relPath);
    }
    refreshActiveBacklinks(relPath);
    emit noteOpened(relPath);
}

void AppController::refreshVaultViews()
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || !m_window) {
        return;
    }

    const QVector<NoteMeta> notes = m_repo->listAllNotes();
    const QHash<QString, int> folderCounts = m_repo->folderNoteCounts();
    const QVector<TagStat> tags = m_repo->listTagStats();
    const QVector<NoteLink> allLinks = m_repo->getAllLinks();
    const GraphData graph = m_engine->computeGraphLayout(
        notes, allLinks, {}, 0, QSizeF(1000.0, 700.0));

    m_window->setNoteTree(notes, folderCounts);
    m_window->setTagStats(tags);
    m_window->setGraphData(graph);
    m_window->setTemplates(m_repo->listTemplates());
}

void AppController::refreshActiveBacklinks(const QString& relPath)
{
    if (!m_repo || !m_repo->isOpen() || !m_window || relPath.isEmpty()) {
        return;
    }

    const QVector<NoteLink> outgoing = m_repo->getOutgoingLinks(relPath);
    const QVector<NoteLink> incoming = m_repo->getBacklinks(relPath);
    m_window->setBacklinks(relPath, outgoing, incoming);
}

} // namespace miniobsidian
