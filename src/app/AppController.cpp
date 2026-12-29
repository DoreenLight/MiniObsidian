#include "app/AiConfigStore.h"
#include "app/AppController.h"
#include "app/HttpApiAiBackend.h"
#include "app/LocalCliAiBackend.h"
#include "ui/MainWindow.h"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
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

bool connectIfSignalExists(QObject* sender,
                           const char* signalSig,
                           QObject* receiver,
                           const char* slotSig)
{
    if (!sender || !receiver || !signalSig || !slotSig) {
        return false;
    }
    const QByteArray normSignal = QMetaObject::normalizedSignature(signalSig + 1);
    if (sender->metaObject()->indexOfSignal(normSignal.constData()) < 0) {
        return false;
    }
    return static_cast<bool>(QObject::connect(sender, signalSig, receiver, slotSig));
}

bool hasWindowSlot(MainWindow* win, const char* sig)
{
    if (!win || !sig) {
        return false;
    }
    const QByteArray norm = QMetaObject::normalizedSignature(sig);
    return win->metaObject()->indexOfMethod(norm.constData()) >= 0;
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

    connectWindowSignals();
    connectAiBackendSignals(m_httpBackend.get());
    connectAiBackendSignals(m_cliBackend.get());
}

AppController::~AppController()
{
    m_saveDebounceTimer.stop();
    m_searchDebounceTimer.stop();
    m_graphDebounceTimer.stop();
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

    connectOptionalWindowSignals();
}

void AppController::connectOptionalWindowSignals()
{
    if (!m_window) {
        return;
    }

    connectIfSignalExists(m_window,
                          SIGNAL(noteLineSelected(QString,int,QString)),
                          this,
                          SLOT(onNoteLineSelected(QString,int,QString)));
    connectIfSignalExists(m_window,
                          SIGNAL(wikilinkClickedWithAnchor(QString,QString)),
                          this,
                          SLOT(onWikilinkClickedWithAnchor(QString,QString)));
    connectIfSignalExists(m_window,
                          SIGNAL(hoverPreviewRequested(QString,QString)),
                          this,
                          SLOT(onHoverPreviewRequested(QString,QString)));
    connectIfSignalExists(m_window,
                          SIGNAL(livePreviewRequested(QString,QString)),
                          this,
                          SLOT(onLivePreviewRequested(QString,QString)));
    connectIfSignalExists(m_window,
                          SIGNAL(graphOptionsChanged(miniobsidian::GraphFilterOptions)),
                          this,
                          SLOT(onGraphOptionsChanged(miniobsidian::GraphFilterOptions)));
    connectIfSignalExists(m_window,
                          SIGNAL(linkUnlinkedMentionRequested(miniobsidian::UnlinkedMention,QString)),
                          this,
                          SLOT(onLinkUnlinkedMentionRequested(miniobsidian::UnlinkedMention,QString)));
    connectIfSignalExists(m_window,
                          SIGNAL(noteHeadingsRequested(QString)),
                          this,
                          SLOT(onNoteHeadingsRequested(QString)));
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
    m_graphOptions = GraphFilterOptions{};
    m_graphDirty = false;
    m_graphDebounceTimer.stop();
    if (m_graphGeneration) {
        m_graphGeneration->fetch_add(1, std::memory_order_acq_rel);
    }

    if (m_window) {
        m_window->setVaultPath(vaultRootPath);
    }

    syncVaultFromDisk(false);
    refreshVaultViews(true, true);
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
            if (hasWindowSlot(m_window, "setUnlinkedMentions(QString,QVector<miniobsidian::UnlinkedMention>)")) {
                const QVector<UnlinkedMention> emptyMentions;
                QMetaObject::invokeMethod(
                    m_window,
                    "setUnlinkedMentions",
                    Qt::DirectConnection,
                    Q_ARG(QString, QString()),
                    Q_ARG(QVector<miniobsidian::UnlinkedMention>, emptyMentions));
            }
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
        onLivePreviewRequested(m_activeRelPath, savedActiveContent);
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

    refreshVaultViews(true, false);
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

    refreshVaultViews(true, false);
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
    refreshVaultViews(true, false);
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
                if (m_window && hasWindowSlot(m_window, "openNoteAtLine(QString,int,QString)")) {
                    QMetaObject::invokeMethod(
                        m_window,
                        "openNoteAtLine",
                        Qt::DirectConnection,
                        Q_ARG(QString, resolved),
                        Q_ARG(int, line),
                        Q_ARG(QString, finalAnchor));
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

    if (m_window && hasWindowSlot(m_window, "openNoteAtLine(QString,int,QString)")) {
        QMetaObject::invokeMethod(
            m_window,
            "openNoteAtLine",
            Qt::DirectConnection,
            Q_ARG(QString, relPath),
            Q_ARG(int, lineNumber),
            Q_ARG(QString, highlightTerm));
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

    if (m_window && hasWindowSlot(m_window, "setHoverPreviewData(miniobsidian::HoverPreviewData)")) {
        QMetaObject::invokeMethod(
            m_window,
            "setHoverPreviewData",
            Qt::DirectConnection,
            Q_ARG(miniobsidian::HoverPreviewData, data));
    }
    emit hoverPreviewReady(data);
}

void AppController::onLivePreviewRequested(const QString& relPath, const QString& rawContent)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || relPath.trimmed().isEmpty()) {
        return;
    }

    const QString lfContent = normalizeLineEndingsToLf(rawContent);
    const QString previewMd = m_engine->toPreviewMarkdown(
        lfContent,
        [this, relPath](const QString& target) {
            return m_repo->resolveLinkTarget(target, relPath);
        });

    if (m_window && hasWindowSlot(m_window, "setLivePreviewMarkdown(QString,QString)")) {
        QMetaObject::invokeMethod(
            m_window,
            "setLivePreviewMarkdown",
            Qt::DirectConnection,
            Q_ARG(QString, relPath),
            Q_ARG(QString, previewMd));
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

    if (m_window && hasWindowSlot(m_window, "setNoteHeadings(QString,QStringList)")) {
        QMetaObject::invokeMethod(
            m_window,
            "setNoteHeadings",
            Qt::DirectConnection,
            Q_ARG(QString, targetTitle),
            Q_ARG(QStringList, headings));
    }
    emit noteHeadingsReady(targetTitle, headings);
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

    const SearchQuerySpec spec = m_engine
        ? m_engine->parseSearchQuery(q, tag)
        : SearchQuerySpec{q, {q}, {}, tag.isEmpty() ? QStringList{} : QStringList{tag}};
    const QVector<SearchHit> hits = m_repo->searchNotesAdvanced(spec);
    m_window->setSearchHits(hits);
    emit searchHitsReady(hits);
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

    refreshVaultViews(true, false);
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

    refreshVaultViews(true, false);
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

    refreshVaultViews(true, false);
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

    refreshVaultViews(true, false);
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

void AppController::refreshVaultViews(bool structureChanged, bool immediateGraph)
{
    if (!m_repo || !m_repo->isOpen() || !m_engine || !m_window) {
        return;
    }

    if (structureChanged) {
        const QVector<NoteMeta> notes = m_repo->listAllNotes();
        const QHash<QString, int> folderCounts = m_repo->folderNoteCounts();
        m_window->setNoteTree(notes, folderCounts);
        m_window->setTemplates(m_repo->listTemplates());
    }

    const QVector<TagStat> tags = m_repo->listTagStats();
    m_window->setTagStats(tags);

    scheduleAsyncGraphRecompute(immediateGraph ? 0 : m_graphDebounceMs);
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

    if (m_window && hasWindowSlot(m_window, "setGraphLoading(bool)")) {
        QMetaObject::invokeMethod(
            m_window,
            "setGraphLoading",
            Qt::DirectConnection,
            Q_ARG(bool, true));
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
        if (hasWindowSlot(m_window, "setGraphLoading(bool)")) {
            QMetaObject::invokeMethod(
                m_window,
                "setGraphLoading",
                Qt::DirectConnection,
                Q_ARG(bool, false));
        }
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
    if (hasWindowSlot(m_window, "setUnlinkedMentions(QString,QVector<miniobsidian::UnlinkedMention>)")) {
        QMetaObject::invokeMethod(
            m_window,
            "setUnlinkedMentions",
            Qt::DirectConnection,
            Q_ARG(QString, relPath),
            Q_ARG(QVector<miniobsidian::UnlinkedMention>, mentions));
    }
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
