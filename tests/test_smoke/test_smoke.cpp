#include "app/AiConfigStore.h"
#include "app/AppController.h"
#include "app/HttpApiAiBackend.h"
#include "app/LocalCliAiBackend.h"
#include "contracts/IAiBackend.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/AiSessionsPanel.h"
#include "ui/BaseViewWidget.h"
#include "ui/GraphView.h"
#include "ui/HotkeyManager.h"
#include "ui/JournalCalendarWidget.h"
#include "ui/MainWindow.h"
#include "ui/MarkdownRenderer.h"
#include "ui/NoteTab.h"
#include "ui/OutlinePanel.h"
#include "ui/ThemeManager.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolButton>
#include <QTreeWidget>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QUrl>
#include <atomic>
#include <memory>

namespace {

bool copyDirRecursive(const QString& srcDirPath, const QString& dstDirPath)
{
    QDir srcDir(srcDirPath);
    if (!srcDir.exists()) {
        return false;
    }
    QDir dstDir(dstDirPath);
    if (!dstDir.exists() && !QDir().mkpath(dstDirPath)) {
        return false;
    }
    for (const QFileInfo& info : srcDir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot)) {
        const QString dstPath = dstDir.filePath(info.fileName());
        if (info.isDir()) {
            if (!copyDirRecursive(info.absoluteFilePath(), dstPath)) {
                return false;
            }
        } else {
            if (!QFile::copy(info.absoluteFilePath(), dstPath)) {
                return false;
            }
        }
    }
    return true;
}

class InMemoryVaultRepo final : public miniobsidian::INoteRepository {
public:
    struct DiskEntry {
        QString content;
        qint64 mtimeMs = 1000;
    };

    void seedDiskNote(const QString& relPath, const QString& content, qint64 mtimeMs = 1000)
    {
        m_diskNotes.insert(relPath, DiskEntry{content, mtimeMs});
    }

    bool openVault(const QString& vaultRootPath, QString* errorMsg = nullptr) override
    {
        Q_UNUSED(errorMsg);
        m_root = vaultRootPath;
        m_open = !vaultRootPath.isEmpty();
        return m_open;
    }

    void closeVault() override
    {
        m_open = false;
        m_root.clear();
    }

    bool isOpen() const override { return m_open; }
    QString vaultRootPath() const override { return m_root; }

    QVector<miniobsidian::VaultFileEntry> scanDiskChanges() const override
    {
        QVector<miniobsidian::VaultFileEntry> changes;
        for (auto it = m_diskNotes.cbegin(); it != m_diskNotes.cend(); ++it) {
            const qint64 indexedMtime = m_indexed.contains(it.key())
                ? m_indexed.value(it.key()).meta.mtimeMs
                : -1;
            if (indexedMtime != it.value().mtimeMs) {
                changes.push_back(miniobsidian::VaultFileEntry{it.key(), it.value().mtimeMs, false});
            }
        }
        for (auto it = m_indexed.cbegin(); it != m_indexed.cend(); ++it) {
            if (!m_diskNotes.contains(it.key())) {
                changes.push_back(miniobsidian::VaultFileEntry{it.key(), 0, true});
            }
        }
        return changes;
    }

    bool upsertNoteIndex(const miniobsidian::NoteDocument& doc,
                         const miniobsidian::ParsedNote& parsed,
                         QString* errorMsg = nullptr) override
    {
        Q_UNUSED(errorMsg);
        miniobsidian::NoteDocument stored = doc;
        stored.meta.title = parsed.title;
        stored.meta.summary = parsed.summary;
        stored.meta.tags = parsed.tags;
        m_indexed.insert(doc.meta.relPath, stored);
        return true;
    }

    bool removeNoteIndex(const QString& relPath, QString* errorMsg = nullptr) override
    {
        Q_UNUSED(errorMsg);
        m_indexed.remove(relPath);
        return true;
    }

    QVector<miniobsidian::NoteMeta> listAllNotes() const override
    {
        QVector<miniobsidian::NoteMeta> out;
        for (const auto& doc : m_indexed) {
            out.push_back(doc.meta);
        }
        return out;
    }

    QHash<QString, int> folderNoteCounts() const override
    {
        QHash<QString, int> counts;
        for (const auto& doc : m_indexed) {
            counts[doc.meta.folderPath] += 1;
        }
        return counts;
    }

    std::optional<miniobsidian::NoteDocument> readNote(const QString& relPath,
                                                       QString* errorMsg = nullptr) const override
    {
        if (!m_diskNotes.contains(relPath)) {
            if (errorMsg) {
                *errorMsg = QStringLiteral("Missing note: ") + relPath;
            }
            return std::nullopt;
        }
        miniobsidian::NoteDocument doc;
        const DiskEntry& entry = m_diskNotes.value(relPath);
        const QFileInfo fi(relPath);
        doc.meta.relPath = relPath;
        doc.meta.title = fi.completeBaseName();
        doc.meta.folderPath = fi.path() == QLatin1String(".") ? QString() : fi.path();
        doc.meta.mtimeMs = entry.mtimeMs;
        doc.content = entry.content;
        return doc;
    }

    bool saveNote(const QString& relPath,
                  const QString& content,
                  const miniobsidian::ParsedNote& parsed,
                  QString* errorMsg = nullptr) override
    {
        if (!m_diskNotes.contains(relPath)) {
            if (errorMsg) {
                *errorMsg = QStringLiteral("Note does not exist: ") + relPath;
            }
            return false;
        }
        const qint64 nextMtime = m_diskNotes[relPath].mtimeMs + 10;
        m_diskNotes[relPath] = DiskEntry{content, nextMtime};
        miniobsidian::NoteDocument doc = *readNote(relPath);
        return upsertNoteIndex(doc, parsed, errorMsg);
    }

    bool createNote(const QString& relPath,
                    const QString& initialContent,
                    const miniobsidian::ParsedNote& parsed,
                    QString* errorMsg = nullptr) override
    {
        if (m_diskNotes.contains(relPath)) {
            if (errorMsg) {
                *errorMsg = QStringLiteral("Note already exists: ") + relPath;
            }
            return false;
        }
        m_diskNotes.insert(relPath, DiskEntry{initialContent, 2000});
        miniobsidian::NoteDocument doc = *readNote(relPath);
        return upsertNoteIndex(doc, parsed, errorMsg);
    }

    bool renameNote(const QString& oldRelPath,
                    const QString& newRelPath,
                    const miniobsidian::ParsedNote& parsed,
                    QString* errorMsg = nullptr) override
    {
        if (!m_diskNotes.contains(oldRelPath)) {
            return false;
        }
        const DiskEntry old = m_diskNotes.take(oldRelPath);
        m_indexed.remove(oldRelPath);
        m_diskNotes.insert(newRelPath, DiskEntry{old.content, old.mtimeMs + 10});
        miniobsidian::NoteDocument doc = *readNote(newRelPath);
        return upsertNoteIndex(doc, parsed, errorMsg);
    }

    bool deleteNote(const QString& relPath, QString* errorMsg = nullptr) override
    {
        Q_UNUSED(errorMsg);
        m_diskNotes.remove(relPath);
        m_indexed.remove(relPath);
        return true;
    }

    qint64 getDiskMtimeMs(const QString& relPath) const override
    {
        return m_diskNotes.contains(relPath) ? m_diskNotes.value(relPath).mtimeMs : 0;
    }

    QString resolveLinkTarget(const QString& targetTitle,
                              const QString& fromRelPath = {}) const override
    {
        Q_UNUSED(fromRelPath);
        for (auto it = m_indexed.cbegin(); it != m_indexed.cend(); ++it) {
            if (it.value().meta.title == targetTitle || it.key() == targetTitle + QStringLiteral(".md")) {
                return it.key();
            }
        }
        return {};
    }

    QVector<miniobsidian::NoteLink> getOutgoingLinks(const QString& relPath) const override
    {
        Q_UNUSED(relPath);
        return {};
    }

    QVector<miniobsidian::NoteLink> getBacklinks(const QString& relPath) const override
    {
        Q_UNUSED(relPath);
        return {};
    }

    QVector<miniobsidian::NoteLink> getAllLinks() const override { return {}; }
    QVector<miniobsidian::TagStat> listTagStats() const override { return {}; }
    QVector<miniobsidian::NoteMeta> getNotesByTag(const QString& tagName) const override
    {
        Q_UNUSED(tagName);
        return {};
    }

    int renameTagAcrossVault(const QString& oldTag,
                             const QString& newTag,
                             QString* errorMsg = nullptr) override
    {
        Q_UNUSED(oldTag);
        Q_UNUSED(newTag);
        Q_UNUSED(errorMsg);
        return 0;
    }

    QStringList listTemplates() const override { return {}; }
    std::optional<QString> readTemplate(const QString& templateRelPath) const override
    {
        Q_UNUSED(templateRelPath);
        return std::nullopt;
    }

    QVector<miniobsidian::SearchHit> searchNotes(const QString& query,
                                                 const QString& tagFilter = {}) const override
    {
        Q_UNUSED(tagFilter);
        QVector<miniobsidian::SearchHit> hits;
        for (const auto& doc : m_indexed) {
            if (doc.content.contains(query) || doc.meta.title.contains(query)) {
                hits.push_back(miniobsidian::SearchHit{doc.meta.relPath, doc.meta.title, doc.meta.summary, doc.meta.tags, 1.0});
            }
        }
        return hits;
    }

    QVector<miniobsidian::SearchHit> searchNotesAdvanced(
        const miniobsidian::SearchQuerySpec& spec) const override
    {
        QVector<miniobsidian::SearchHit> hits;
        for (const auto& doc : m_indexed) {
            bool matched = true;
            for (const QString& term : spec.includeTerms) {
                if (!doc.content.contains(term, Qt::CaseInsensitive)
                    && !doc.meta.title.contains(term, Qt::CaseInsensitive)) {
                    matched = false;
                    break;
                }
            }
            if (!matched) {
                continue;
            }
            miniobsidian::SearchHit hit;
            hit.relPath = doc.meta.relPath;
            hit.title = doc.meta.title;
            hit.snippet = doc.meta.summary;
            hit.tags = doc.meta.tags;
            hit.score = 10.0;
            hit.totalMatches = 1;
            const QStringList lines = doc.content.split(QLatin1Char('\n'));
            for (int i = 0; i < lines.size(); ++i) {
                if (!spec.includeTerms.isEmpty()
                    && lines.at(i).contains(spec.includeTerms.first(), Qt::CaseInsensitive)) {
                    hit.matches.push_back(miniobsidian::SearchMatchLine{
                        i, 0, static_cast<int>(spec.includeTerms.first().size()), lines.at(i)});
                    break;
                }
            }
            hits.push_back(hit);
        }
        return hits;
    }

    QVector<miniobsidian::UnlinkedMention> findUnlinkedMentions(const QString& relPath,
                                                                int maxResults = 50) const override
    {
        Q_UNUSED(maxResults);
        QVector<miniobsidian::UnlinkedMention> out;
        if (!m_indexed.contains(relPath)) {
            return out;
        }
        const QString title = m_indexed.value(relPath).meta.title;
        for (auto it = m_indexed.cbegin(); it != m_indexed.cend(); ++it) {
            if (it.key() == relPath) {
                continue;
            }
            const QStringList lines = it.value().content.split(QLatin1Char('\n'));
            for (int i = 0; i < lines.size(); ++i) {
                const int idx = lines.at(i).indexOf(title);
                if (idx >= 0 && !lines.at(i).contains(QStringLiteral("[[") + title)) {
                    out.push_back(miniobsidian::UnlinkedMention{
                        it.key(),
                        it.value().meta.title,
                        i,
                        idx,
                        static_cast<int>(title.size()),
                        title,
                        lines.at(i)});
                }
            }
        }
        return out;
    }

private:
    QString m_root;
    bool m_open = false;
    QHash<QString, DiskEntry> m_diskNotes;
    QHash<QString, miniobsidian::NoteDocument> m_indexed;
};

class V2MockEngine final : public miniobsidian::IKnowledgeEngine {
public:
    mutable std::atomic<Qt::HANDLE> lastLayoutThreadId{nullptr};
    mutable std::atomic<int> lastRequestedHops{0};

    miniobsidian::ParsedNote parseNote(const QString& relPath,
                                       const QString& rawMarkdown) const override
    {
        return m_inner.parseNote(relPath, rawMarkdown);
    }

    QString toPreviewMarkdown(
        const QString& rawMarkdown,
        const std::function<QString(const QString&)>& resolveTarget) const override
    {
        return m_inner.toPreviewMarkdown(rawMarkdown, resolveTarget);
    }

    miniobsidian::RefactorResult refactorSelection(const QString& sourceContent,
                                                   int selStart,
                                                   int selLength,
                                                   const QString& newTitle) const override
    {
        return m_inner.refactorSelection(sourceContent, selStart, selLength, newTitle);
    }

    QString renderTemplate(
        const QString& templateContent,
        const QString& title,
        const QDateTime& now = QDateTime::currentDateTime()) const override
    {
        return m_inner.renderTemplate(templateContent, title, now);
    }

    miniobsidian::GraphData computeGraphLayout(
        const QVector<miniobsidian::NoteMeta>& notes,
        const QVector<miniobsidian::NoteLink>& links,
        const QString& centerRelPath = {},
        int maxHops = 0,
        const QSizeF& canvasSize = QSizeF(1000.0, 700.0)) const override
    {
        return m_inner.computeGraphLayout(notes, links, centerRelPath, maxHops, canvasSize);
    }

    QString buildApiSystemPrompt(const miniobsidian::AiRequest& request) const override
    {
        return m_inner.buildApiSystemPrompt(request);
    }

    QVector<miniobsidian::AiFileAction> parseAiFileActions(
        const QString& aiResponseText) const override
    {
        return m_inner.parseAiFileActions(aiResponseText);
    }

    miniobsidian::SearchQuerySpec parseSearchQuery(const QString& rawQuery,
                                                   const QString& extraTagFilter = {}) const override
    {
        miniobsidian::SearchQuerySpec spec;
        spec.rawQuery = rawQuery.trimmed();
        spec.includeTerms = spec.rawQuery.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (!extraTagFilter.trimmed().isEmpty()) {
            spec.tagFilters.push_back(extraTagFilter.trimmed());
        }
        return spec;
    }

    miniobsidian::GraphData computeGraphLayoutEx(
        const QVector<miniobsidian::NoteMeta>& notes,
        const QVector<miniobsidian::NoteLink>& links,
        const miniobsidian::GraphFilterOptions& options) const override
    {
        lastLayoutThreadId.store(QThread::currentThreadId(), std::memory_order_release);
        lastRequestedHops.store(options.maxHops, std::memory_order_release);
        return m_inner.computeGraphLayout(notes, links, options.centerRelPath, options.maxHops);
    }

    QString linkMentionInMarkdown(const QString& rawMarkdown,
                                  const miniobsidian::UnlinkedMention& mention,
                                  const QString& targetTitle) const override
    {
        QStringList lines = rawMarkdown.split(QLatin1Char('\n'));
        if (mention.lineNumber >= 0 && mention.lineNumber < lines.size()) {
            QString line = lines.at(mention.lineNumber);
            if (mention.matchStart >= 0 && mention.matchStart + mention.matchLength <= line.size()) {
                line.replace(mention.matchStart,
                             mention.matchLength,
                             QStringLiteral("[[%1]]").arg(targetTitle));
                lines[mention.lineNumber] = line;
                return lines.join(QLatin1Char('\n'));
            }
        }
        return rawMarkdown;
    }

private:
    miniobsidian::DefaultKnowledgeEngine m_inner;
};

} // namespace

class TestSmoke : public QObject {
    Q_OBJECT
private slots:
    void testSqliteFts5TrigramChineseSearch()
    {
        const QString connName = QStringLiteral("smoke_fts5_conn");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
            db.setDatabaseName(QStringLiteral(":memory:"));
            QVERIFY2(db.open(), qPrintable(db.lastError().text()));

            QSqlQuery query(db);
            QVERIFY2(query.exec(QStringLiteral(
                         "CREATE VIRTUAL TABLE notes_fts USING fts5(title, body, tokenize='trigram')")),
                     qPrintable(query.lastError().text()));

            QVERIFY2(query.prepare(QStringLiteral(
                         "INSERT INTO notes_fts(title, body) VALUES (:title, :body)")),
                     qPrintable(query.lastError().text()));
            query.bindValue(QStringLiteral(":title"), QStringLiteral("知识图谱算法设计"));
            query.bindValue(QStringLiteral(":body"),
                            QStringLiteral("通过力导向布局和双链构建本地单机知识网络。"));
            QVERIFY2(query.exec(), qPrintable(query.lastError().text()));

            QVERIFY2(query.exec(QStringLiteral(
                         "SELECT title FROM notes_fts WHERE notes_fts MATCH '图谱算'")),
                     qPrintable(query.lastError().text()));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toString(), QStringLiteral("知识图谱算法设计"));

            QVERIFY2(query.exec(QStringLiteral(
                         "SELECT title FROM notes_fts WHERE notes_fts MATCH '双链构'")),
                     qPrintable(query.lastError().text()));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toString(), QStringLiteral("知识图谱算法设计"));
        }
        QSqlDatabase::removeDatabase(connName);
    }

    void testContractsAndStubsLinkCleanly()
    {
        miniobsidian::SqliteNoteRepository repo;
        QVERIFY(!repo.isOpen());

        miniobsidian::DefaultKnowledgeEngine engine;
        const auto parsed = engine.parseNote(QStringLiteral("test/hello.md"),
                                             QStringLiteral("# 标题\n正文内容"));
        QCOMPARE(parsed.title, QStringLiteral("hello"));
    }

    void testAppControllerM1Flow()
    {
        // 1. Path sanitization & Vault sandbox checks
        QCOMPARE(miniobsidian::AppController::sanitizeRelativeNotePath(QStringLiteral("算法\\二分查找")),
                 QStringLiteral("算法/二分查找.md"));
        QCOMPARE(miniobsidian::AppController::sanitizeRelativeNotePath(QStringLiteral("../escape.md")),
                 QString());
        QCOMPARE(miniobsidian::AppController::sanitizeRelativeNotePath(QStringLiteral("C:/abs.md")),
                 QString());

        auto repoPtr = std::make_unique<InMemoryVaultRepo>();
        auto* rawRepo = repoPtr.get();
        rawRepo->seedDiskNote(QStringLiteral("欢迎使用.md"),
                              QStringLiteral("第一行内容 核心段落 结尾"),
                              1000);

        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        controller.setSaveDebounceMs(20);

        QSignalSpy openedSpy(&controller, &miniobsidian::AppController::noteOpened);
        QSignalSpy savedSpy(&controller, &miniobsidian::AppController::noteSaved);
        QSignalSpy autoReloadSpy(&controller, &miniobsidian::AppController::externalAutoReloaded);
        QSignalSpy conflictSpy(&controller, &miniobsidian::AppController::externalConflictDetected);
        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        // 2. Open vault -> initial disk sync
        emit window.openVaultRequested(QStringLiteral("D:/fake_vault"));
        QCOMPARE(rawRepo->listAllNotes().size(), 1);

        // 3. Select note & debounced save
        emit window.noteSelected(QStringLiteral("欢迎使用.md"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("欢迎使用.md"));
        QCOMPARE(openedSpy.count(), 1);

        emit window.noteSaveRequested(QStringLiteral("欢迎使用.md"),
                                      QStringLiteral("第一行内容 待抽离内容 结尾"));
        QVERIFY(controller.isNoteDirty(QStringLiteral("欢迎使用.md")));
        QTRY_COMPARE_WITH_TIMEOUT(savedSpy.count(), 1, 1000);
        QVERIFY(!controller.isNoteDirty(QStringLiteral("欢迎使用.md")));
        QCOMPARE(rawRepo->readNote(QStringLiteral("欢迎使用.md"))->content,
                 QStringLiteral("第一行内容 待抽离内容 结尾"));

        // 4. Click dangling wikilink -> auto-create note & switch to it
        emit window.wikilinkClicked(QStringLiteral("新概念|别名"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("新概念.md"));
        QVERIFY(rawRepo->readNote(QStringLiteral("新概念.md")).has_value());

        // 5. Note Refactor on 欢迎使用.md
        emit window.noteSelected(QStringLiteral("欢迎使用.md"));
        emit window.refactorRequested(QStringLiteral("欢迎使用.md"), 6, 5, QStringLiteral("抽离笔记"));
        QVERIFY(rawRepo->readNote(QStringLiteral("抽离笔记.md")).has_value());
        QCOMPARE(rawRepo->readNote(QStringLiteral("抽离笔记.md"))->content, QStringLiteral("待抽离内容"));
        QCOMPARE(rawRepo->readNote(QStringLiteral("欢迎使用.md"))->content,
                 QStringLiteral("第一行内容 [[抽离笔记]] 结尾"));

        // 6. External modification on CLEAN active note -> silent auto-reload
        const qint64 cleanMtime = rawRepo->getDiskMtimeMs(QStringLiteral("欢迎使用.md"));
        rawRepo->seedDiskNote(QStringLiteral("欢迎使用.md"),
                              QStringLiteral("CLI 外部更新内容"),
                              cleanMtime + 50);
        const QStringList synced = controller.syncVaultFromDisk(true);
        QVERIFY(synced.contains(QStringLiteral("欢迎使用.md")));
        QCOMPARE(autoReloadSpy.count(), 1);
        QCOMPARE(conflictSpy.count(), 0);

        // 7. External modification on DIRTY active note -> conflict banner + reload
        controller.setSaveDebounceMs(5000);
        emit window.noteSaveRequested(QStringLiteral("欢迎使用.md"), QStringLiteral("本地未保存草稿"));
        QVERIFY(controller.isNoteDirty(QStringLiteral("欢迎使用.md")));

        const qint64 dirtyMtime = rawRepo->getDiskMtimeMs(QStringLiteral("欢迎使用.md"));
        rawRepo->seedDiskNote(QStringLiteral("欢迎使用.md"),
                              QStringLiteral("硬盘外部新版本"),
                              dirtyMtime + 50);
        controller.syncVaultFromDisk(true);
        QCOMPARE(conflictSpy.count(), 1);

        emit window.reloadExternalRequested(QStringLiteral("欢迎使用.md"));
        QVERIFY(!controller.isNoteDirty(QStringLiteral("欢迎使用.md")));
        QCOMPARE(rawRepo->readNote(QStringLiteral("欢迎使用.md"))->content,
                 QStringLiteral("硬盘外部新版本"));

        // 8. AI action sandbox rejection & valid apply + undo
        miniobsidian::AiFileAction badAction;
        badAction.type = miniobsidian::AiActionType::CreateNote;
        badAction.targetRelPath = QStringLiteral("../hack.md");
        badAction.content = QStringLiteral("bad");
        emit window.aiActionApplyRequested(badAction);
        QCOMPARE(errorSpy.count(), 1);

        miniobsidian::AiFileAction goodAction;
        goodAction.type = miniobsidian::AiActionType::CreateNote;
        goodAction.targetRelPath = QStringLiteral("AI总结.md");
        goodAction.content = QStringLiteral("# AI 总结");
        emit window.aiActionApplyRequested(goodAction);
        QVERIFY(rawRepo->readNote(QStringLiteral("AI总结.md")).has_value());
        QVERIFY(controller.undoLastAiAction());
        QVERIFY(!rawRepo->readNote(QStringLiteral("AI总结.md")).has_value());

        // 9. WindowActivate triggers automatic external sync on clean active note
        const qint64 mtimeBeforeActivate = rawRepo->getDiskMtimeMs(QStringLiteral("欢迎使用.md"));
        rawRepo->seedDiskNote(QStringLiteral("欢迎使用.md"),
                              QStringLiteral("切回窗口自动同步内容"),
                              mtimeBeforeActivate + 50);
        QEvent activateEvent(QEvent::WindowActivate);
        QCoreApplication::sendEvent(&window, &activateEvent);
        QCOMPARE(autoReloadSpy.count(), 2);

        // 10. Closing last tab emits noteSelected("") -> clears active note without error
        const int errCountBeforeClear = errorSpy.count();
        emit window.noteSelected(QString());
        QVERIFY(controller.activeRelPath().isEmpty());
        QCOMPARE(errorSpy.count(), errCountBeforeClear);
    }

    void testFullFourModuleIntegrationWithSampleVault()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString vaultPath = tempDir.filePath(QStringLiteral("sample_vault"));
        QVERIFY2(copyDirRecursive(QStringLiteral(SAMPLE_VAULT_DIR), vaultPath),
                 "Failed to copy SAMPLE_VAULT_DIR");

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        auto* rawEngine = enginePtr.get();

        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        controller.setSaveDebounceMs(20);
        controller.setSearchDebounceMs(20);

        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        // 1. Open copied sample_vault -> real SQLite + Core parsing
        emit window.openVaultRequested(vaultPath);
        QVERIFY(rawRepo->isOpen());
        QVERIFY(QFileInfo::exists(vaultPath + QStringLiteral("/.miniobsidian/index.db")));
        QVERIFY2(rawRepo->listAllNotes().size() >= 19,
                 qPrintable(QString::number(rawRepo->listAllNotes().size())));

        // 2. Select 欢迎使用.md -> verify outgoing links & preview wikilinks
        emit window.noteSelected(QStringLiteral("欢迎使用.md"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("欢迎使用.md"));
        const auto welcomeDoc = rawRepo->readNote(QStringLiteral("欢迎使用.md"));
        QVERIFY(welcomeDoc.has_value());
        const QString preview = rawEngine->toPreviewMarkdown(
            welcomeDoc->content,
            [rawRepo](const QString& t) {
                return rawRepo->resolveLinkTarget(t, QStringLiteral("欢迎使用.md"));
            });
        QVERIFY(preview.contains(QStringLiteral("wikilink://")));
        QVERIFY(preview.contains(QStringLiteral("?dangling=1")));

        // 3. Follow existing wikilinks (title + nested path)
        emit window.wikilinkClicked(QStringLiteral("知识图谱说明"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("知识图谱说明.md"));

        emit window.wikilinkClicked(QStringLiteral("课程/算法/二分查找"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("课程/算法/二分查找.md"));

        // 4. Follow dangling wikilink -> auto-create file + upgrade backlink automatically
        emit window.noteSelected(QStringLiteral("欢迎使用.md"));
        emit window.wikilinkClicked(QStringLiteral("待创建的节点"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("待创建的节点.md"));
        QVERIFY(QFileInfo::exists(vaultPath + QStringLiteral("/待创建的节点.md")));
        QVERIFY(!rawRepo->getBacklinks(QStringLiteral("待创建的节点.md")).isEmpty());

        // 5. Real search: 3-char FTS5, 2-char LIKE, and empty-query tag filter
        emit window.searchRequested(QStringLiteral("图谱"), QString());
        QTest::qWait(60);
        emit window.searchRequested(QStringLiteral("图谱算"), QString());
        QTest::qWait(60);
        const auto tagStats = rawRepo->listTagStats();
        QVERIFY(!tagStats.isEmpty());
        emit window.searchRequested(QString(), tagStats.first().tagName);
        QVERIFY(!rawRepo->getNotesByTag(tagStats.first().tagName).isEmpty());

        // 6. M2 ancestor folder note counts & renameNoteRequested with alwaysUpdateLinks
        const QHash<QString, int> counts = rawRepo->folderNoteCounts();
        QVERIFY(counts.value(QStringLiteral("课程"))
                >= counts.value(QStringLiteral("课程/算法")) + counts.value(QStringLiteral("课程/数据库")));

        emit window.noteSelected(QStringLiteral("知识图谱说明.md"));
        emit window.renameNoteRequested(QStringLiteral("知识图谱说明.md"),
                                        QStringLiteral("知识图谱总览"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("知识图谱总览.md"));
        QVERIFY(QFileInfo::exists(vaultPath + QStringLiteral("/知识图谱总览.md")));
        QVERIFY(!QFileInfo::exists(vaultPath + QStringLiteral("/知识图谱说明.md")));

        const auto rewrittenWelcome = rawRepo->readNote(QStringLiteral("欢迎使用.md"));
        QVERIFY(rewrittenWelcome.has_value());
        QVERIFY(rewrittenWelcome->content.contains(QStringLiteral("[[知识图谱总览]]")));
        QVERIFY(!rawRepo->getBacklinks(QStringLiteral("知识图谱总览.md")).isEmpty());

        QCOMPARE(errorSpy.count(), 0);
    }

    void testHttpApiBackendHelpersAndConfigStore()
    {
        QCOMPARE(miniobsidian::HttpApiAiBackend::buildEndpointUrl(QStringLiteral("https://api.deepseek.com/v1")),
                 QUrl(QStringLiteral("https://api.deepseek.com/v1/chat/completions")));
        QCOMPARE(miniobsidian::HttpApiAiBackend::buildEndpointUrl(QStringLiteral("https://api.deepseek.com/v1/")),
                 QUrl(QStringLiteral("https://api.deepseek.com/v1/chat/completions")));
        QCOMPARE(miniobsidian::HttpApiAiBackend::buildEndpointUrl(QStringLiteral("https://host/v1/chat/completions")),
                 QUrl(QStringLiteral("https://host/v1/chat/completions")));

        bool done = false;
        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseLine(
                     QByteArray("data: {\"choices\":[{\"delta\":{\"content\":\"你好\"}}]}"), &done),
                 QStringLiteral("你好"));
        QVERIFY(!done);

        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseLine(QByteArray("data: [DONE]"), &done),
                 QString());
        QVERIFY(done);

        QCOMPARE(miniobsidian::HttpApiAiBackend::parseNonStreamResponse(
                     QByteArray("{\"choices\":[{\"message\":{\"content\":\"非流式回复\"}}]}")),
                 QStringLiteral("非流式回复"));

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QSettings testSettings(tempDir.filePath(QStringLiteral("ai.ini")), QSettings::IniFormat);
        miniobsidian::AiConfig cfg;
        cfg.backendType = miniobsidian::AiBackendType::LocalCli;
        cfg.apiBaseUrl = QStringLiteral("https://example.com/v1");
        cfg.apiKey = QStringLiteral("sk-test-123");
        cfg.apiModel = QStringLiteral("deepseek-chat");
        cfg.cliExecutable = QStringLiteral("codex");
        cfg.cliArgsTemplate = QStringLiteral("exec {prompt}");
        cfg.autoApply = true;
        miniobsidian::AiConfigStore::save(testSettings, cfg);

        const miniobsidian::AiConfig loaded = miniobsidian::AiConfigStore::load(testSettings);
        QCOMPARE(loaded.backendType, miniobsidian::AiBackendType::LocalCli);
        QCOMPARE(loaded.apiBaseUrl, cfg.apiBaseUrl);
        QCOMPARE(loaded.apiKey, cfg.apiKey);
        QCOMPARE(loaded.apiModel, cfg.apiModel);
        QCOMPARE(loaded.cliExecutable, cfg.cliExecutable);
        QCOMPARE(loaded.cliArgsTemplate, cfg.cliArgsTemplate);
        QCOMPARE(loaded.autoApply, true);
    }

    void testLocalCliBackendAndLiveVaultRefresh()
    {
        // 1. Launch spec wrapping checks (.cmd, .ps1, .exe)
        miniobsidian::AiConfig cmdCfg;
        cmdCfg.cliExecutable = QStringLiteral("C:/tools/agent.cmd");
        cmdCfg.cliArgsTemplate = QStringLiteral("exec {prompt}");
        const auto cmdSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(cmdCfg, QStringLiteral("分析双链"));
        QCOMPARE(cmdSpec.program, QStringLiteral("cmd.exe"));
        QCOMPARE(cmdSpec.arguments, QStringList({QStringLiteral("/c"), QStringLiteral("C:/tools/agent.cmd"), QStringLiteral("exec"), QStringLiteral("分析双链")}));

        miniobsidian::AiConfig exeCfg;
        exeCfg.cliExecutable = QStringLiteral("C:/tools/claude.exe");
        exeCfg.cliArgsTemplate = QStringLiteral("-p {prompt}");
        const auto exeSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(exeCfg, QStringLiteral("总结笔记"));
        QCOMPARE(exeSpec.program, QStringLiteral("C:/tools/claude.exe"));
        QCOMPARE(exeSpec.arguments, QStringList({QStringLiteral("-p"), QStringLiteral("总结笔记")}));

        // 2. Real LocalCliAiBackend running a .ps1 helper in a temp Vault -> live SQLite refresh
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString vaultPath = tempDir.filePath(QStringLiteral("vault"));
        QVERIFY(QDir().mkpath(vaultPath));
        QVERIFY(QDir().mkpath(vaultPath + QStringLiteral("/_templates")));

        {
            QFile f(vaultPath + QStringLiteral("/_templates/日记.md"));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("# {{title}}\n\n日期: {{date}}\n");
            f.close();
        }
        {
            QFile f(vaultPath + QStringLiteral("/_templates/LF.md"));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("# {{title}}\n\n自定义模板LF正文\n");
            f.close();
        }

        const QString scriptPath = tempDir.filePath(QStringLiteral("mock_cli.ps1"));
        {
            QFile f(scriptPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("\xEF\xBB\xBF"
                    "param([string]$p)\n"
                    "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8\n"
                    "Set-Content -LiteralPath 'CLI新建笔记.md' -Value \"# CLI 新建笔记`n`n已根据请求生成。\" -Encoding UTF8\n"
                    "Write-Output 'CLI_DONE'\n");
            f.close();
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);

        miniobsidian::AiConfig cliCfg;
        cliCfg.backendType = miniobsidian::AiBackendType::LocalCli;
        cliCfg.cliExecutable = scriptPath;
        cliCfg.cliArgsTemplate = QStringLiteral("{prompt}");
        controller.setAiConfig(cliCfg, false);

        QSignalSpy syncedSpy(&controller, &miniobsidian::AppController::vaultSynced);
        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        emit window.openVaultRequested(vaultPath);
        QVERIFY(rawRepo->isOpen());

        emit window.aiSendRequested(QStringLiteral("生成一篇测试笔记"), false);
        QTRY_VERIFY_WITH_TIMEOUT(rawRepo->readNote(QStringLiteral("CLI新建笔记.md")).has_value(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(syncedSpy.count() >= 1, 5000);
        QCOMPARE(errorSpy.count(), 0);

        bool foundInIndex = false;
        for (const auto& meta : rawRepo->listAllNotes()) {
            if (meta.relPath == QStringLiteral("CLI新建笔记.md")) {
                foundInIndex = true;
                break;
            }
        }
        QVERIFY(foundInIndex);
    }

    void testM3DefectsAndWiringRegression()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString vaultPath = tempDir.filePath(QStringLiteral("vault"));
        QVERIFY(QDir().mkpath(vaultPath));
        QVERIFY(QDir().mkpath(vaultPath + QStringLiteral("/_templates")));

        {
            QFile f(vaultPath + QStringLiteral("/_templates/日记.md"));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("# {{title}}\n\n日期: {{date}}\n");
            f.close();
        }
        {
            QFile f(vaultPath + QStringLiteral("/_templates/LF.md"));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("# {{title}}\n\n自定义模板LF正文\n");
            f.close();
        }

        // Seed a CRLF note reproducing M3-01 & M3-02 from docs/DEFECTS.md
        const QString dailyPath = vaultPath + QStringLiteral("/2026-12-29.md");
        {
            QFile f(dailyPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            const QByteArray crlfBytes =
                QByteArray("- [ ] [[复习清单]]\r\n\r\n## 回顾\r\n正文记录\r\n#旧标签\r\n");
            QCOMPARE(f.write(crlfBytes), crlfBytes.size());
            f.close();
        }

        const QString previewTestPath = vaultPath + QStringLiteral("/预览对照.md");
        {
            QFile f(previewTestPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            const QByteArray crlfBytes =
                QByteArray("# 预览对照\r\n参考 [[验收回顾]] 和 [[未建目标]]\r\n");
            QCOMPARE(f.write(crlfBytes), crlfBytes.size());
            f.close();
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        auto* rawEngine = enginePtr.get();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        emit window.openVaultRequested(vaultPath);
        QVERIFY(rawRepo->isOpen());

        // 1. M3-01: CRLF refactor uses LF coordinates matching QPlainTextEdit::toPlainText()
        emit window.noteSelected(QStringLiteral("2026-12-29.md"));
        const QString lfReference = QStringLiteral("- [ ] [[复习清单]]\n\n## 回顾\n正文记录\n#旧标签\n");
        const int selStart = lfReference.indexOf(QStringLiteral("## 回顾"));
        const int selLength = QStringLiteral("## 回顾").size();
        QVERIFY(selStart > 0);

        emit window.refactorRequested(QStringLiteral("2026-12-29.md"),
                                      selStart,
                                      selLength,
                                      QStringLiteral("验收回顾"));
        const auto extracted = rawRepo->readNote(QStringLiteral("验收回顾.md"));
        QVERIFY(extracted.has_value());
        QVERIFY(extracted->content.contains(QStringLiteral("## 回顾")));
        QVERIFY(!extracted->content.contains(QStringLiteral("复习清单")));

        const auto updatedDaily = rawRepo->readNote(QStringLiteral("2026-12-29.md"));
        QVERIFY(updatedDaily.has_value());
        QVERIFY(updatedDaily->content.contains(QStringLiteral("- [ ] [[复习清单]]")));
        QVERIFY(updatedDaily->content.contains(QStringLiteral("[[验收回顾]]")));

        // 2. M3-02: CRLF note opens cleanly and renders wikilink:// & ?dangling=1
        emit window.noteSelected(QStringLiteral("预览对照.md"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("预览对照.md"));
        const auto previewDoc = rawRepo->readNote(QStringLiteral("预览对照.md"));
        QVERIFY(previewDoc.has_value());
        QString lfContent = previewDoc->content;
        lfContent.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        const QString renderedPreview = rawEngine->toPreviewMarkdown(
            lfContent,
            [rawRepo](const QString& t) {
                return rawRepo->resolveLinkTarget(t, QStringLiteral("预览对照.md"));
            });
        QVERIFY(renderedPreview.contains(QStringLiteral("wikilink://")));
        QVERIFY(renderedPreview.contains(QStringLiteral("?dangling=1")));

        // 3. M3 Tag Rename + Claudian cancel/undo signals
        QVERIFY(!rawRepo->getNotesByTag(QStringLiteral("旧标签")).isEmpty());
        emit window.renameTagRequested(QStringLiteral("旧标签"), QStringLiteral("新标签"));
        QVERIFY(rawRepo->getNotesByTag(QStringLiteral("旧标签")).isEmpty());
        QVERIFY(!rawRepo->getNotesByTag(QStringLiteral("新标签")).isEmpty());

        emit window.aiCancelRequested();
        emit window.aiUndoRequested();

        // 4. M3-04: custom templates loaded & rendered via createNoteRequested
        const QStringList templates = rawRepo->listTemplates();
        QVERIFY(templates.contains(QStringLiteral("_templates/日记.md")));
        QVERIFY(templates.contains(QStringLiteral("_templates/LF.md")));
        emit window.createNoteRequested(QStringLiteral("模板实测.md"),
                                        QStringLiteral("_templates/LF.md"));
        const auto tplNote = rawRepo->readNote(QStringLiteral("模板实测.md"));
        QVERIFY(tplNote.has_value());
        QVERIFY(tplNote->content.contains(QStringLiteral("自定义模板LF正文")));

        // 5. M3-03: rename active note while multiple tabs are open
        emit window.noteSelected(QStringLiteral("预览对照.md"));
        emit window.renameNoteRequested(QStringLiteral("预览对照.md"),
                                        QStringLiteral("预览对照新版"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("预览对照新版.md"));
        QVERIFY(rawRepo->readNote(QStringLiteral("预览对照新版.md")).has_value());
        QVERIFY(!rawRepo->readNote(QStringLiteral("预览对照.md")).has_value());

        QCOMPARE(errorSpy.count(), 0);
    }

    void testAppControllerV2Flows()
    {
        auto repoPtr = std::make_unique<InMemoryVaultRepo>();
        auto* rawRepo = repoPtr.get();
        rawRepo->seedDiskNote(
            QStringLiteral("源笔记.md"),
            QStringLiteral("# 源笔记\n\n## 本地小节\n这里提到了 目标笔记 但还没加双链。\n"),
            1000);
        rawRepo->seedDiskNote(
            QStringLiteral("目标笔记.md"),
            QStringLiteral("---\ntags: [图谱, 检索]\n---\n# 目标笔记\n\n## 引言\n背景介绍。\n\n## 核心小节\n详细推导。\n"),
            1000);

        auto enginePtr = std::make_unique<V2MockEngine>();
        auto* rawEngine = enginePtr.get();

        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        controller.setSaveDebounceMs(20);
        controller.setSearchDebounceMs(0);
        controller.setGraphDebounceMs(20);

        QSignalSpy openedSpy(&controller, &miniobsidian::AppController::noteOpened);
        QSignalSpy savedSpy(&controller, &miniobsidian::AppController::noteSaved);
        QSignalSpy graphSpy(&controller, &miniobsidian::AppController::graphLayoutReady);
        QSignalSpy livePreviewSpy(&controller, &miniobsidian::AppController::livePreviewReady);
        QSignalSpy hoverSpy(&controller, &miniobsidian::AppController::hoverPreviewReady);
        QSignalSpy headingsSpy(&controller, &miniobsidian::AppController::noteHeadingsReady);
        QSignalSpy lineNavSpy(&controller, &miniobsidian::AppController::noteLineNavigationRequested);
        QSignalSpy searchSpy(&controller, &miniobsidian::AppController::searchHitsReady);
        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        // 1. Open vault -> async graph runs off the main thread
        emit window.openVaultRequested(QStringLiteral("D:/fake_v2_vault"));
        QTRY_COMPARE_WITH_TIMEOUT(graphSpy.count(), 1, 2000);
        QVERIFY(rawEngine->lastLayoutThreadId.load(std::memory_order_acquire) != nullptr);
        QVERIFY(rawEngine->lastLayoutThreadId.load(std::memory_order_acquire) != QThread::currentThreadId());
        QVERIFY(!controller.isGraphDirty());

        // 2. Rapid graph option updates -> latest options win asynchronously
        miniobsidian::GraphFilterOptions opts1;
        opts1.centerRelPath = QStringLiteral("源笔记.md");
        opts1.maxHops = 1;
        miniobsidian::GraphFilterOptions opts2;
        opts2.centerRelPath = QStringLiteral("源笔记.md");
        opts2.maxHops = 3;
        controller.onGraphOptionsChanged(opts1);
        controller.onGraphOptionsChanged(opts2);
        QTRY_VERIFY_WITH_TIMEOUT(rawEngine->lastRequestedHops.load(std::memory_order_acquire) == 3, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(graphSpy.count() >= 2, 2000);

        // 3. Non-disruptive save: openedSpy must NOT increment on debounced save
        emit window.noteSelected(QStringLiteral("源笔记.md"));
        QCOMPARE(openedSpy.count(), 1);
        emit window.noteSaveRequested(
            QStringLiteral("源笔记.md"),
            QStringLiteral("# 源笔记\n\n## 本地小节\n这里提到了 目标笔记 与 [[目标笔记]]。\n"));
        QTRY_COMPARE_WITH_TIMEOUT(savedSpy.count(), 1, 2000);
        QCOMPARE(openedSpy.count(), 1);
        QCOMPARE(livePreviewSpy.count(), 1);
        QVERIFY(livePreviewSpy.takeFirst().at(1).toString().contains(QStringLiteral("wikilink://")));

        // 4. Cross-note and same-note #anchor navigation
        controller.onWikilinkClickedWithAnchor(QStringLiteral("目标笔记"), QStringLiteral("核心小节"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("目标笔记.md"));
        QCOMPARE(lineNavSpy.count(), 1);
        QCOMPARE(lineNavSpy.at(0).at(0).toString(), QStringLiteral("目标笔记.md"));
        QCOMPARE(lineNavSpy.at(0).at(1).toInt(), 8);

        emit window.noteSelected(QStringLiteral("源笔记.md"));
        controller.onWikilinkClickedWithAnchor(QString(), QStringLiteral("本地小节"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("源笔记.md"));
        QCOMPARE(lineNavSpy.count(), 2);
        QCOMPARE(lineNavSpy.at(1).at(0).toString(), QStringLiteral("源笔记.md"));
        QCOMPARE(lineNavSpy.at(1).at(1).toInt(), 2);

        // 5. Hover preview (existing & dangling) + headings lookup
        controller.onHoverPreviewRequested(QStringLiteral("目标笔记"), QStringLiteral("源笔记.md"));
        QCOMPARE(hoverSpy.count(), 1);
        const auto existingHover =
            hoverSpy.at(0).at(0).value<miniobsidian::HoverPreviewData>();
        QVERIFY(existingHover.exists);
        QCOMPARE(existingHover.relPath, QStringLiteral("目标笔记.md"));
        QVERIFY(existingHover.previewMarkdown.contains(QStringLiteral("核心小节")));

        controller.onHoverPreviewRequested(QStringLiteral("不存在的笔记"), QStringLiteral("源笔记.md"));
        QCOMPARE(hoverSpy.count(), 2);
        const auto danglingHover =
            hoverSpy.at(1).at(0).value<miniobsidian::HoverPreviewData>();
        QVERIFY(!danglingHover.exists);

        controller.onNoteHeadingsRequested(QStringLiteral("目标笔记"));
        QCOMPARE(headingsSpy.count(), 1);
        const QStringList headings = headingsSpy.at(0).at(1).toStringList();
        QVERIFY(headings.contains(QStringLiteral("引言")));
        QVERIFY(headings.contains(QStringLiteral("核心小节")));

        // 6. Unlinked mention -> safe conversion to [[目标笔记]]
        rawRepo->saveNote(
            QStringLiteral("源笔记.md"),
            QStringLiteral("# 源笔记\n\n## 本地小节\n这里提到了 目标笔记 但还没加双链。\n"),
            rawEngine->parseNote(
                QStringLiteral("源笔记.md"),
                QStringLiteral("# 源笔记\n\n## 本地小节\n这里提到了 目标笔记 但还没加双链。\n")));
        const auto mentions = rawRepo->findUnlinkedMentions(QStringLiteral("目标笔记.md"));
        QVERIFY(!mentions.isEmpty());
        controller.onLinkUnlinkedMentionRequested(mentions.first(), QStringLiteral("目标笔记"));
        QVERIFY(rawRepo->readNote(QStringLiteral("源笔记.md"))->content.contains(QStringLiteral("[[目标笔记]]")));

        // 7. Advanced multi-term search + line navigation
        emit window.searchRequested(QStringLiteral("目标笔记 详细推导"), QString());
        QCOMPARE(searchSpy.count(), 1);
        const auto hits =
            searchSpy.at(0).at(0).value<QVector<miniobsidian::SearchHit>>();
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().relPath, QStringLiteral("目标笔记.md"));

        controller.onNoteLineSelected(QStringLiteral("目标笔记.md"), 9, QStringLiteral("详细推导"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("目标笔记.md"));
        QCOMPARE(lineNavSpy.last().at(1).toInt(), 9);
        QCOMPARE(lineNavSpy.last().at(2).toString(), QStringLiteral("详细推导"));

        QCOMPARE(errorSpy.count(), 0);
    }

    void testFullFourModuleV2IntegrationWithSampleVault()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString vaultPath = tempDir.filePath(QStringLiteral("sample_vault"));
        QVERIFY2(copyDirRecursive(QStringLiteral(SAMPLE_VAULT_DIR), vaultPath),
                 "Failed to copy SAMPLE_VAULT_DIR");

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();

        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        controller.setSaveDebounceMs(20);
        controller.setGraphDebounceMs(20);

        QSignalSpy graphSpy(&controller, &miniobsidian::AppController::graphLayoutReady);
        QSignalSpy lineNavSpy(&controller, &miniobsidian::AppController::noteLineNavigationRequested);
        QSignalSpy hoverSpy(&controller, &miniobsidian::AppController::hoverPreviewReady);
        QSignalSpy mentionsSpy(&controller, &miniobsidian::AppController::unlinkedMentionsReady);
        QSignalSpy searchSpy(&controller, &miniobsidian::AppController::searchHitsReady);
        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        // 1. Open vault -> async graph completes with >= 21 sample notes
        emit window.openVaultRequested(vaultPath);
        QTRY_COMPARE_WITH_TIMEOUT(graphSpy.count(), 1, 3000);
        const auto initialGraph = graphSpy.takeFirst().at(0).value<miniobsidian::GraphData>();
        QVERIFY2(initialGraph.nodes.size() >= 21,
                 qPrintable(QString::number(initialGraph.nodes.size())));

        // 2. Real YAML alias + #anchor resolution via MainWindow signal
        emit window.wikilinkClickedWithAnchor(QStringLiteral("倒排表"), QStringLiteral("从词查文档"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("检索实验/倒排索引.md"));
        QCOMPARE(lineNavSpy.count(), 1);
        QCOMPARE(lineNavSpy.at(0).at(0).toString(), QStringLiteral("检索实验/倒排索引.md"));
        QCOMPARE(lineNavSpy.at(0).at(1).toInt(), 6);

        emit window.wikilinkClickedWithAnchor(QStringLiteral("搜索对照实验"), QStringLiteral("比较结果"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("检索实验/搜索对照实验.md"));
        QCOMPARE(lineNavSpy.count(), 2);
        QCOMPARE(lineNavSpy.at(1).at(0).toString(), QStringLiteral("检索实验/搜索对照实验.md"));
        QCOMPARE(lineNavSpy.at(1).at(1).toInt(), 11);

        // 3. Multi-word + operator search & 2-char Chinese search via Core + Data
        emit window.searchRequested(QStringLiteral("标题 tag:检索 path:检索实验/"), QString());
        QCOMPARE(searchSpy.count(), 1);
        const auto opHits = searchSpy.takeFirst().at(0).value<QVector<miniobsidian::SearchHit>>();
        QVERIFY(!opHits.isEmpty());
        QCOMPARE(opHits.first().relPath, QStringLiteral("检索实验/倒排索引.md"));
        QVERIFY(!opHits.first().matches.isEmpty());

        emit window.searchRequested(QStringLiteral("检索"), QString());
        QCOMPARE(searchSpy.count(), 1);
        const auto shortHits = searchSpy.takeFirst().at(0).value<QVector<miniobsidian::SearchHit>>();
        QVERIFY(!shortHits.isEmpty());

        // 4. Unlinked mentions -> convert prose mention while preserving ~~~text code block
        mentionsSpy.clear();
        emit window.noteSelected(QStringLiteral("检索实验/倒排索引.md"));
        QCOMPARE(mentionsSpy.count(), 1);
        const auto mentions =
            mentionsSpy.takeFirst().at(1).value<QVector<miniobsidian::UnlinkedMention>>();
        bool foundTargetMention = false;
        miniobsidian::UnlinkedMention chosen;
        for (const auto& m : mentions) {
            QVERIFY2(m.sourcePath != QStringLiteral("检索实验/搜索对照实验.md") || m.lineNumber < 20,
                     "Code block mention in 搜索对照实验.md must be ignored");
            if (m.sourcePath == QStringLiteral("检索实验/搜索对照实验.md")
                && m.matchedTerm == QStringLiteral("反向索引")) {
                foundTargetMention = true;
                chosen = m;
                break;
            }
        }
        QVERIFY(foundTargetMention);

        emit window.linkUnlinkedMentionRequested(chosen, QStringLiteral("倒排索引"));
        const auto updatedDoc = rawRepo->readNote(QStringLiteral("检索实验/搜索对照实验.md"));
        QVERIFY(updatedDoc.has_value());
        QVERIFY(updatedDoc->content.contains(QStringLiteral("[[倒排索引|反向索引]]")));
        QVERIFY(updatedDoc->content.contains(QStringLiteral("倒排表 = 词 -> 文档列表")));

        // 5. Real hover preview via MainWindow signal (alias -> preprocessed markdown)
        emit window.hoverPreviewRequested(QStringLiteral("倒排表"), QStringLiteral("检索实验/搜索对照实验.md"));
        QCOMPARE(hoverSpy.count(), 1);
        const auto hover = hoverSpy.takeFirst().at(0).value<miniobsidian::HoverPreviewData>();
        QVERIFY(hover.exists);
        QCOMPARE(hover.relPath, QStringLiteral("检索实验/倒排索引.md"));
        QVERIFY(hover.previewMarkdown.contains(QStringLiteral("wikilink://")));

        // 6. Local 2-hop graph centered at 检索实验/倒排索引.md -> center pinned at (0, 0)
        miniobsidian::GraphFilterOptions localOpts;
        localOpts.centerRelPath = QStringLiteral("检索实验/倒排索引.md");
        localOpts.maxHops = 2;
        emit window.graphOptionsChanged(localOpts);
        QTRY_COMPARE_WITH_TIMEOUT(graphSpy.count(), 1, 3000);
        const auto localGraph = graphSpy.takeFirst().at(0).value<miniobsidian::GraphData>();
        bool foundCenterAtOrigin = false;
        for (const auto& node : localGraph.nodes) {
            if (node.relPath == QStringLiteral("检索实验/倒排索引.md")) {
                foundCenterAtOrigin = qFuzzyIsNull(node.x) && qFuzzyIsNull(node.y);
                break;
            }
        }
        QVERIFY(foundCenterAtOrigin);

        QCOMPARE(errorSpy.count(), 0);
    }

    void testClaudianErrorGuardsAndStdinMode()
    {
        // 1. CLI launch spec: codex auto-injects --skip-git-repo-check and uses stdin;
        // claude -p {prompt} does not
        miniobsidian::AiConfig codexCfg;
        codexCfg.cliExecutable = QStringLiteral("C:/tools/codex.exe");
        codexCfg.cliArgsTemplate = QStringLiteral("exec -");
        const auto codexSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(
            codexCfg, QStringLiteral("第一行\n第二行"));
        QVERIFY(codexSpec.useStdin);
        QCOMPARE(codexSpec.arguments,
                 QStringList({QStringLiteral("exec"),
                              QStringLiteral("--skip-git-repo-check"),
                              QStringLiteral("-")}));

        miniobsidian::AiConfig codexEmptyCfg;
        codexEmptyCfg.cliExecutable = QStringLiteral("codex");
        const auto codexDefaultSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(
            codexEmptyCfg, QStringLiteral("检查"));
        QVERIFY(codexDefaultSpec.useStdin);
        QVERIFY(codexDefaultSpec.arguments.contains(QStringLiteral("--skip-git-repo-check")));

        miniobsidian::AiConfig claudeCfg;
        claudeCfg.cliExecutable = QStringLiteral("C:/tools/claude.exe");
        claudeCfg.cliArgsTemplate = QStringLiteral("-p {prompt}");
        const auto claudeSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(
            claudeCfg, QStringLiteral("总结"));
        QVERIFY(!claudeSpec.useStdin);
        QCOMPARE(claudeSpec.arguments, QStringList({QStringLiteral("-p"), QStringLiteral("总结")}));

        // 2. HttpApiAiBackend session ID + SSE reasoning/content parsing + URL-in-key guard
        miniobsidian::DefaultKnowledgeEngine engine;
        miniobsidian::HttpApiAiBackend httpBackend(&engine);
        QVERIFY(!httpBackend.sessionId().isEmpty());

        bool sseDone = false;
        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseLine(
                     "data: {\"choices\":[{\"index\":0,\"delta\":{\"reasoning_content\":\"thinking\"}}]}",
                     &sseDone),
                 QString());
        QVERIFY(!sseDone);
        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseLine(
                     "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"OK\"}}]}",
                     &sseDone),
                 QStringLiteral("OK"));
        QVERIFY(!sseDone);
        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseLine("data: [DONE]", &sseDone), QString());
        QVERIFY(sseDone);

        QSignalSpy httpStatusSpy(&httpBackend, &miniobsidian::HttpApiAiBackend::statusChanged);
        QSignalSpy httpErrorSpy(&httpBackend, &miniobsidian::HttpApiAiBackend::errorOccurred);

        miniobsidian::AiRequest req;
        req.userPrompt = QStringLiteral("你好");
        miniobsidian::AiConfig badKeyCfg;
        badKeyCfg.apiBaseUrl = QStringLiteral("https://api.commandcode.ai/provider/v1");
        badKeyCfg.apiKey = QStringLiteral("https://api.commandcode.ai/provider/v1");
        badKeyCfg.apiModel = QStringLiteral("gpt-4o-mini");
        httpBackend.sendRequest(req, badKeyCfg);
        QCOMPARE(httpStatusSpy.count(), 1);
        QCOMPARE(httpErrorSpy.count(), 1);
        QVERIFY(httpErrorSpy.at(0).at(0).toString().contains(QStringLiteral("API Key")));

        // 3. AppController still dispatches AI request even when no vault is open
        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        controller.setAiConfig(badKeyCfg, false);

        QSignalSpy ctrlErrorSpy(&controller, &miniobsidian::AppController::errorOccurred);
        emit window.aiSendRequested(QStringLiteral("测试无库提问"), false);
        QCOMPARE(ctrlErrorSpy.count(), 1);
        QVERIFY(ctrlErrorSpy.at(0).at(0).toString().contains(QStringLiteral("API Key")));

        // 4. Connection test signal triggers clean result feedback without crashing or polluting errors
        emit window.aiTestConnectionRequested(badKeyCfg);
        QCOMPARE(ctrlErrorSpy.count(), 1);
        emit window.aiTestCancelRequested();
    }

    void testObsidianMarkdownRenderer()
    {
        const QString md = QStringLiteral(
            "---\n"
            "tags: [路线图, 算法]\n"
            "aliases: [v0.6计划]\n"
            "---\n"
            "核心思路：**对齐主线**与 `v0.5.1` 和 `research-metrics-v0.6.0`。\n\n"
            "---\n\n"
            "### 第一步：转正进主线\n\n"
            "1. **冻结** `research-metrics-v0.6.0`\n"
            "   - 把 [proto.py](file:///d:/code/proto.py) 和 [存在笔记](wikilink://存在笔记) 以及 [未建目标](wikilink://未建目标?dangling=1) 合入。\n"
            "   - [x] 已完成校准 ==重点参数==\n\n"
            "> [!warning] 注意\n"
            "> 需要先确认周期。\n\n"
            "| 日期 | 科目 |\n"
            "| :--- | :---: |\n"
            "| 1月13日 | 线代 |\n");

        const miniobsidian::ThemeColors light = miniobsidian::ThemeColors::lightTheme();
        const QString html = miniobsidian::renderMarkdownToHtml(md, QStringLiteral("未命名 2"), light);

        QVERIFY(html.contains(QStringLiteral("未命名 2")));
        QVERIFY(html.contains(QStringLiteral("#路线图")));
        QVERIFY(html.contains(QStringLiteral("v0.6计划")));
        QVERIFY(!html.contains(QStringLiteral("aliases:")));
        QVERIFY(html.contains(QStringLiteral("#eee8d5")));
        QVERIFY(html.contains(QStringLiteral("#5c89ab")));
        QVERIFY(html.contains(QStringLiteral("v0.5.1")));
        QVERIFY(html.contains(QStringLiteral("line-height:172%")));
        QVERIFY(html.contains(QStringLiteral("<ol start=\"1\"")));
        QVERIFY(html.contains(QStringLiteral("<ul ")));
        QVERIFY(html.contains(QStringLiteral("↗")));
        QVERIFY(html.contains(QStringLiteral("wikilink://存在笔记")));
        QVERIFY(html.contains(QStringLiteral("dangling=1")));
        QVERIFY(html.contains(QStringLiteral("☑")));
        QVERIFY(html.contains(light.highlightBg.name()));
        QVERIFY(html.contains(QStringLiteral("注意")));
        QVERIFY(html.contains(QStringLiteral("#e87d3e")));
        QVERIFY(html.contains(QStringLiteral("<th align=\"left\"")));
        QVERIFY(html.contains(QStringLiteral("height=\"1\"")));
    }

    void testThemeManagerAndObsidianCssImport()
    {
        auto& tm = miniobsidian::ThemeManager::instance();
        QVERIFY(tm.themes().size() >= 14);
        const auto twLight = tm.themeById(QStringLiteral("typewriter-light"));
        QVERIFY(!twLight.dark);
        const auto twDark = tm.counterpartTheme(twLight);
        QCOMPARE(twDark.id, QStringLiteral("typewriter-dark"));
        QVERIFY(twDark.dark);

        const auto nordLight = tm.themeById(QStringLiteral("nord-light"));
        const auto nordDark = tm.counterpartTheme(nordLight);
        QCOMPARE(nordDark.id, QStringLiteral("nord-dark"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cssPath = dir.filePath(QStringLiteral("CustomObsTheme.css"));
        {
            QFile f(cssPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(
                ":root { --accent-hex: #3b82f6; }\n"
                ".theme-light {\n"
                "  --background-primary: #faf8f5;\n"
                "  --background-secondary: #ece8e1;\n"
                "  --text-normal: #1f2328;\n"
                "  --interactive-accent: var(--accent-hex);\n"
                "  --code-background: #efece6;\n"
                "}\n"
                ".theme-dark {\n"
                "  --background-primary: hsl(220, 15%, 14%);\n"
                "  --background-secondary: #1b1e24;\n"
                "  --text-normal: rgb(220, 224, 232);\n"
                "  --interactive-accent: #60a5fa;\n"
                "}\n");
            f.close();
        }

        QString err;
        const auto imported = tm.importObsidianCssTheme(cssPath, QStringLiteral("CustomObs"), &err);
        QVERIFY2(imported.size() == 2, qPrintable(err));
        QCOMPARE(imported.at(0).editorBg, QColor(0xfa, 0xf8, 0xf5));
        QCOMPARE(imported.at(0).accent, QColor(0x3b, 0x82, 0xf6));
        QVERIFY(imported.at(1).dark);
        QCOMPARE(imported.at(1).text, QColor(220, 224, 232));
        QCOMPARE(tm.counterpartTheme(imported.at(0)).id, imported.at(1).id);

        const QString jsonPath = dir.filePath(QStringLiteral("custom.json"));
        {
            QFile jf(jsonPath);
            QVERIFY(jf.open(QIODevice::WriteOnly | QIODevice::Truncate));
            jf.write(
                "{\"id\":\"smoke-json-light\",\"displayName\":\"Smoke JSON\","
                "\"dark\":false,\"editorBg\":\"#fffdf9\",\"text\":\"#222222\","
                "\"accent\":\"#10b981\"}");
            jf.close();
        }
        QVERIFY2(tm.loadJsonThemeFile(jsonPath, &err), qPrintable(err));
        QCOMPARE(tm.themeById(QStringLiteral("smoke-json-light")).accent, QColor(0x10, 0xb9, 0x81));

        // Compound hsl(var(...)) + calc(...) + rgba(var(--accent-rgb), a) + appearance.json
        const QString compoundCss = dir.filePath(QStringLiteral("CompoundObs.css"));
        {
            QFile f(compoundCss);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(
                ":root { --accent-h: 210; --accent-s: 80%; --accent-l: 50%; --accent-rgb: 25, 128, 230; }\n"
                ".theme-dark {\n"
                "  --background-primary: #181a1f;\n"
                "  --interactive-accent: hsl(var(--accent-h), var(--accent-s), calc(var(--accent-l) + 10%));\n"
                "  --link-color: rgba(var(--accent-rgb), 0.9);\n"
                "  --text-normal: hsl(210 15% 88% / 1);\n"
                "}\n");
            f.close();
        }
        const auto compoundImported = tm.importObsidianCssTheme(compoundCss, QStringLiteral("Compound"), &err);
        QVERIFY2(!compoundImported.isEmpty(), qPrintable(err));
        const miniobsidian::ThemeColors& darkComp = compoundImported.last();
        QVERIFY(darkComp.dark);
        QVERIFY(darkComp.accent.isValid());
        QVERIFY(darkComp.accent != miniobsidian::ThemeColors::darkTheme().accent);
        QCOMPARE(darkComp.link, QColor(25, 128, 230));

        const QString obsVault = dir.filePath(QStringLiteral("obs_vault"));
        QVERIFY(QDir().mkpath(obsVault + QStringLiteral("/.obsidian/snippets")));
        {
            QFile af(obsVault + QStringLiteral("/.obsidian/appearance.json"));
            QVERIFY(af.open(QIODevice::WriteOnly | QIODevice::Truncate));
            af.write("{\"cssTheme\":\"Blue Topaz\",\"theme\":\"obsidian\","
                     "\"enabledCssSnippets\":[\"cards\"]}");
            af.close();
        }
        {
            QFile sf(obsVault + QStringLiteral("/.obsidian/snippets/cards.css"));
            QVERIFY(sf.open(QIODevice::WriteOnly | QIODevice::Truncate));
            sf.write(".cards { display: grid; }");
            sf.close();
        }
        QCOMPARE(tm.preferredVaultThemeId(obsVault), QStringLiteral("blue-topaz-dark"));
        const QString customCss = tm.loadVaultCustomCss(obsVault);
        QVERIFY(customCss.contains(QStringLiteral(".cards { display: grid; }")));

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
        Q_INIT_RESOURCE(editor);
        QVERIFY(QFile::exists(QStringLiteral(":/editor/index.html")));
        QVERIFY(QFile::exists(QStringLiteral(":/editor/editor.bundle.js")));
#endif
    }

    void testClaudianMultiTurnAndThinking()
    {
        // 1. Parse reasoning_content without polluting answer content
        const QByteArray thinkLine =
            "data: {\"choices\":[{\"index\":0,\"delta\":{\"reasoning_content\":\"step1\"}}]}";
        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseThinkingLine(thinkLine),
                 QStringLiteral("step1"));
        QCOMPARE(miniobsidian::HttpApiAiBackend::parseSseLine(thinkLine), QString());

        // 2. Multi-turn history + @mention extraRelPaths attached into AiRequest
        struct CaptureBackend final : public miniobsidian::IAiBackend {
            QVector<miniobsidian::AiRequest> captured;
            miniobsidian::AiBackendType backendType() const override
            {
                return miniobsidian::AiBackendType::HttpApi;
            }
            void sendRequest(const miniobsidian::AiRequest& request,
                             const miniobsidian::AiConfig&) override
            {
                captured.push_back(request);
                const QString reply = QStringLiteral("Reply #%1").arg(captured.size());
                emit chunkReceived(reply);
                emit finished(reply);
            }
            void cancel() override {}
        };

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);

        auto capture = std::make_unique<CaptureBackend>();
        auto* rawCap = capture.get();
        controller.setAiBackend(std::move(capture));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.filePath(QStringLiteral("v"));
        QVERIFY(QDir().mkpath(vault));
        {
            QFile f1(vault + QStringLiteral("/主笔记.md"));
            QVERIFY(f1.open(QIODevice::WriteOnly));
            f1.write("# 主笔记\n\n核心段落\n");
        }
        {
            QFile f2(vault + QStringLiteral("/引用笔记.md"));
            QVERIFY(f2.open(QIODevice::WriteOnly));
            f2.write("# 引用笔记\n\n附带参考内容\n");
        }

        emit window.openVaultRequested(vault);
        QVERIFY(rawRepo->isOpen());
        emit window.noteSelected(QStringLiteral("主笔记.md"));
        emit window.aiNewConversationRequested();

        emit window.aiSendWithContextRequested(
            QStringLiteral("第一轮提问"),
            false,
            {QStringLiteral("引用笔记.md")});
        QCOMPARE(rawCap->captured.size(), 1);
        QCOMPARE(rawCap->captured.at(0).history.size(), 0);
        QCOMPARE(rawCap->captured.at(0).linkedNotes.size(), 1);
        QCOMPARE(rawCap->captured.at(0).linkedNotes.first().meta.relPath,
                 QStringLiteral("引用笔记.md"));

        emit window.aiSendRequested(QStringLiteral("第二轮追问"), false);
        QCOMPARE(rawCap->captured.size(), 2);
        QCOMPARE(rawCap->captured.at(1).history.size(), 2);
        QCOMPARE(rawCap->captured.at(1).history.at(0).role, QStringLiteral("user"));
        QCOMPARE(rawCap->captured.at(1).history.at(0).content, QStringLiteral("第一轮提问"));
        QCOMPARE(rawCap->captured.at(1).history.at(1).role, QStringLiteral("assistant"));
        QCOMPARE(rawCap->captured.at(1).history.at(1).content, QStringLiteral("Reply #1"));

        emit window.aiNewConversationRequested();
        emit window.aiSendRequested(QStringLiteral("新对话首轮"), false);
        QCOMPARE(rawCap->captured.size(), 3);
        QCOMPARE(rawCap->captured.at(2).history.size(), 0);
    }

    void testEmbedImageRenderingAndClaudianActionMaskRegenerate()
    {
        // 1. MarkdownRenderer resolves ![[img.png|300]], clamps oversized images, and handles missing files
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.filePath(QStringLiteral("vault"));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/assets")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/notes")));

        QImage img(1200, 400, QImage::Format_RGB32);
        img.fill(Qt::darkCyan);
        QVERIFY(img.save(vault + QStringLiteral("/assets/diagram.png")));

        const QString md = QStringLiteral(
            "---\ntags: [视觉]\n---\n"
            "![[diagram.png|300]]\n\n"
            "![大图](assets/diagram.png)\n\n"
            "![[missing_pic.png]]\n");
        const QString html = miniobsidian::renderMarkdownToHtml(
            md, QStringLiteral("测试图"), miniobsidian::ThemeColors::lightTheme(),
            vault, QStringLiteral("notes/测试图.md"), 600);
        QVERIFY(html.contains(QStringLiteral("file:///")));
        QVERIFY(html.contains(QStringLiteral("width=\"300\"")));
        QVERIFY(html.contains(QStringLiteral("width=\"600\"")));
        QVERIFY(html.contains(QStringLiteral("附件未找到: missing_pic.png")));

        // 2. Claudian masks ```vault-action blocks in chat bubbles and supports regenerate
        struct ActionBackend final : public miniobsidian::IAiBackend {
            int calls = 0;
            miniobsidian::AiBackendType backendType() const override
            {
                return miniobsidian::AiBackendType::HttpApi;
            }
            void sendRequest(const miniobsidian::AiRequest&,
                             const miniobsidian::AiConfig&) override
            {
                ++calls;
                const QString reply = QStringLiteral(
                    "已整理完毕。\n"
                    "```vault-action\n"
                    "{\"type\":\"create_note\",\"targetRelPath\":\"新笔记.md\",\"description\":\"生成\",\"content\":\"# 新笔记\"}\n"
                    "```\n");
                emit chunkReceived(reply);
                emit finished(reply);
            }
            void cancel() override {}
        };

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        auto backend = std::make_unique<ActionBackend>();
        auto* rawBackend = backend.get();
        controller.setAiBackend(std::move(backend));

        QSignalSpy actionsSpy(&controller, &miniobsidian::AppController::aiActionsReady);
        emit window.openVaultRequested(vault);
        emit window.aiNewConversationRequested();
        emit window.aiSendRequested(QStringLiteral("帮我新建一篇笔记"), false);
        QCOMPARE(rawBackend->calls, 1);
        QCOMPARE(actionsSpy.count(), 1);

        const auto browsers = window.findChildren<QTextBrowser*>(QStringLiteral("AiBubbleBrowser"));
        QVERIFY(!browsers.isEmpty());
        const QString bubbleText = browsers.last()->toPlainText();
        QVERIFY(bubbleText.contains(QStringLiteral("已整理完毕")));
        QVERIFY(!bubbleText.contains(QStringLiteral("\"targetRelPath\"")));

        emit window.aiRegenerateRequested();
        QCOMPARE(rawBackend->calls, 2);
        QCOMPARE(actionsSpy.count(), 2);
    }

    void testP1WorkflowInteractiveTasksEditorShortcutsMoveAndPaste()
    {
        // 1. Heading anchors & interactive task:// links in rendered HTML
        const QString md = QStringLiteral("# 标题一\n\n- [ ] 待办事项\n- [x] 已完成\n");
        const QString html = miniobsidian::renderMarkdownToHtml(
            md, QStringLiteral("P1"), miniobsidian::ThemeColors::lightTheme());
        QVERIFY(html.contains(QStringLiteral("<a name=\"heading-line-0\"></a>")));
        QVERIFY(html.contains(QStringLiteral("href=\"task://line/2\"")));
        QVERIFY(html.contains(QStringLiteral("href=\"task://line/3\"")));

        // 2. Root move via ./ prefix & full backlink rewrite
        QCOMPARE(miniobsidian::AppController::sanitizeRelativeNotePath(
                     QStringLiteral("./目标.md"), QStringLiteral("子目录")),
                 QStringLiteral("目标.md"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.filePath(QStringLiteral("vault"));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/子目录")));
        {
            QFile f(vault + QStringLiteral("/子目录/目标.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("# 目标\n\n- [ ] 第一步\n");
        }
        {
            QFile f(vault + QStringLiteral("/引用者.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("链接到 [[子目录/目标]]\n");
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        QSignalSpy errorSpy(&controller, &miniobsidian::AppController::errorOccurred);

        emit window.openVaultRequested(vault);
        emit window.noteSelected(QStringLiteral("子目录/目标.md"));
        emit window.renameNoteRequested(QStringLiteral("子目录/目标.md"),
                                        QStringLiteral("./目标.md"));
        QCOMPARE(controller.activeRelPath(), QStringLiteral("目标.md"));
        QVERIFY(rawRepo->readNote(QStringLiteral("目标.md")).has_value());
        QVERIFY(!rawRepo->readNote(QStringLiteral("子目录/目标.md")).has_value());
        QVERIFY(rawRepo->readNote(QStringLiteral("引用者.md"))->content.contains(QStringLiteral("[[目标]]")));

        // 3. NoteTab: paste image into ./assets, task click toggle, Ctrl+B wrap, list auto-continue
        QCoreApplication::processEvents();
        const auto tabs = window.findChildren<miniobsidian::NoteTab*>();
        QVERIFY(!tabs.isEmpty());
        miniobsidian::NoteTab* tab = tabs.last();
        QCOMPARE(tab->relPath(), QStringLiteral("目标.md"));
        auto* editor = tab->findChild<QPlainTextEdit*>(QStringLiteral("NoteEditor"));
        auto* preview = tab->findChild<QTextBrowser*>(QStringLiteral("NotePreview"));
        QVERIFY(editor != nullptr && preview != nullptr);

        // Toggle task via preview anchorClicked(task://line/2)
        emit preview->anchorClicked(QUrl(QStringLiteral("task://line/2")));
        QVERIFY(tab->content().contains(QStringLiteral("- [x] 第一步")));

        // Switch to edit mode & test Ctrl+B + list Return continuation + empty exit
        tab->togglePreviewEditMode();
        editor->setPlainText(QStringLiteral("hello\n- item"));
        QTextCursor cur = editor->textCursor();
        cur.setPosition(0);
        cur.setPosition(5, QTextCursor::KeepAnchor);
        editor->setTextCursor(cur);
        QTest::keyClick(editor, Qt::Key_B, Qt::ControlModifier);
        QVERIFY(editor->toPlainText().startsWith(QStringLiteral("**hello**")));

        cur = editor->textCursor();
        cur.movePosition(QTextCursor::End);
        editor->setTextCursor(cur);
        QTest::keyClick(editor, Qt::Key_Return);
        QVERIFY(editor->toPlainText().endsWith(QStringLiteral("- item\n- ")));
        QTest::keyClick(editor, Qt::Key_Return);
        QVERIFY(!editor->toPlainText().endsWith(QStringLiteral("- ")));

        // Paste QImage -> writes PNG into ./assets and inserts ![[Pasted image ...png]]
        QImage pasted(64, 48, QImage::Format_RGB32);
        pasted.fill(Qt::blue);
        QVERIFY(tab->handlePasteImage(pasted));
        QVERIFY(tab->content().contains(QStringLiteral("![[Pasted image ")));
        QDir assetsDir(vault + QStringLiteral("/assets"));
        QVERIFY(assetsDir.exists());
        QVERIFY(!assetsDir.entryList({QStringLiteral("Pasted image *.png")}, QDir::Files).isEmpty());

        QCOMPARE(errorSpy.count(), 0);
    }

    void testP2CliAnsiSessionAppJsonAndNoteEmbeds()
    {
        // 1. Streaming ANSI stripping across split chunks, OSC titles, and bare CR overwrites
        QString carry;
        const QString p1 = miniobsidian::LocalCliAiBackend::stripAnsiStreaming(
            QStringLiteral("Hello \x1b[32mGreen\x1b["), carry);
        const QString p2 = miniobsidian::LocalCliAiBackend::stripAnsiStreaming(
            QStringLiteral("0m\x1b]0;WinTitle\x07!\r\nspinner\rDone\n"), carry);
        QCOMPARE(p1 + p2, QStringLiteral("Hello Green!\nDone\n"));
        QVERIFY(carry.isEmpty());
        QCOMPARE(miniobsidian::LocalCliAiBackend::stripAnsi(
                     QStringLiteral("\x1b[1;31mERR\x1b[0m\r\nok")),
                 QStringLiteral("ERR\nok"));

        // 2. LocalCliAiBackend session launch spec & history continuity
        miniobsidian::AiConfig claudeCfg;
        claudeCfg.cliExecutable = QStringLiteral("claude.exe");
        claudeCfg.cliArgsTemplate = QStringLiteral("-p {prompt}");
        const auto firstSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(
            claudeCfg, QStringLiteral("hi"), QStringLiteral("sess-42"), false);
        QCOMPARE(firstSpec.arguments,
                 QStringList({QStringLiteral("--session-id"), QStringLiteral("sess-42"),
                              QStringLiteral("-p"), QStringLiteral("hi")}));
        const auto resumeSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(
            claudeCfg, QStringLiteral("next"), QStringLiteral("sess-42"), true);
        QCOMPARE(resumeSpec.arguments,
                 QStringList({QStringLiteral("--resume"), QStringLiteral("sess-42"),
                              QStringLiteral("-p"), QStringLiteral("next")}));

        miniobsidian::AiRequest histReq;
        histReq.userPrompt = QStringLiteral("继续");
        histReq.activeNote.meta.relPath = QStringLiteral("当前.md");
        histReq.history.push_back(miniobsidian::AiMessage{QStringLiteral("user"), QStringLiteral("上一问")});
        histReq.history.push_back(miniobsidian::AiMessage{QStringLiteral("assistant"), QStringLiteral("上一答")});
        const QString withHistory = miniobsidian::LocalCliAiBackend::buildVaultAwarePrompt(histReq, true);
        const QString withoutHistory = miniobsidian::LocalCliAiBackend::buildVaultAwarePrompt(histReq, false);
        QVERIFY(withHistory.contains(QStringLiteral("[对话历史]")));
        QVERIFY(withHistory.contains(QStringLiteral("用户: 上一问")));
        QVERIFY(!withoutHistory.contains(QStringLiteral("[对话历史]")));

        // 3. Live LocalCliAiBackend emits clean text from ANSI-colored stdout
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString scriptPath = dir.filePath(QStringLiteral("ansi_cli.ps1"));
        {
            QFile f(scriptPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("\xEF\xBB\xBF"
                    "param([string]$p)\n"
                    "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8\n"
                    "$e = [char]27\n"
                    "Write-Output (\"${e}[36mANSI_OK${e}[0m\")\n");
        }
        miniobsidian::LocalCliAiBackend cliBackend;
        QSignalSpy finishedSpy(&cliBackend, &miniobsidian::IAiBackend::finished);
        QSignalSpy errorSpy(&cliBackend, &miniobsidian::IAiBackend::errorOccurred);
        miniobsidian::AiConfig runCfg;
        runCfg.backendType = miniobsidian::AiBackendType::LocalCli;
        runCfg.cliExecutable = scriptPath;
        runCfg.cliArgsTemplate = QStringLiteral("-p {prompt}");
        miniobsidian::AiRequest runReq;
        runReq.userPrompt = QStringLiteral("ping");
        runReq.vaultRootPath = dir.path();
        cliBackend.sendRequest(runReq, runCfg);
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 10000);
        QCOMPARE(errorSpy.count(), 0);
        const QString finalOut = finishedSpy.first().first().toString().trimmed();
        QCOMPARE(finalOut, QStringLiteral("ANSI_OK"));
        QVERIFY(!finalOut.contains(QLatin1Char('\x1b')));

        // 4. .obsidian/app.json compatibility + note transclusion embeds
        const QString vault = dir.filePath(QStringLiteral("vault"));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/.obsidian")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/临时存放")));
        {
            QFile f(vault + QStringLiteral("/.obsidian/app.json"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{\"promptDelete\": false, \"newFileLocation\": \"folder\", "
                    "\"newFileFolderPath\": \"临时存放\", \"tabSize\": 2}");
        }
        {
            QFile f(vault + QStringLiteral("/目标.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("---\ntags: [ref]\n---\n## 第一节\n\n第一节内容\n\n## 第二节\n\n第二节亮点内容\n");
        }
        {
            QFile f(vault + QStringLiteral("/宿主.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("# 宿主\n\n![[目标#第二节]]\n\n![[宿主]]\n");
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        emit window.openVaultRequested(vault);
        emit window.noteSelected(QStringLiteral("宿主.md"));
        QCoreApplication::processEvents();

        auto* tab = window.findChild<miniobsidian::NoteTab*>();
        QVERIFY(tab != nullptr);
        auto* editor = tab->findChild<QPlainTextEdit*>(QStringLiteral("NoteEditor"));
        QVERIFY(editor != nullptr);
        const qreal expectedTabStop =
            editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 2;
        QVERIFY(qAbs(editor->tabStopDistance() - expectedTabStop) < 0.5);

        const QString rendered = miniobsidian::renderMarkdownToHtml(
            QStringLiteral("# 宿主\n\n![[目标#第二节]]\n\n![[宿主]]\n"),
            QStringLiteral("宿主"),
            miniobsidian::ThemeColors::lightTheme(),
            vault,
            QStringLiteral("宿主.md"));
        QVERIFY(rendered.contains(QStringLiteral("第二节亮点内容")));
        QVERIFY(!rendered.contains(QStringLiteral("第一节内容")));
        // Self-embed ![[宿主]] falls back to wikilink rather than recursing infinitely.
        QVERIFY(rendered.contains(QStringLiteral("href=\"wikilink:%E5%AE%BF%E4%B8%BB\""))
                || rendered.contains(QStringLiteral("href=\"wikilink:宿主\"")));

        // Tab shortcuts Ctrl+W close & Ctrl+Shift+T reopen
        QShortcut* closeShortcut = nullptr;
        QShortcut* reopenShortcut = nullptr;
        for (QShortcut* sc : window.findChildren<QShortcut*>()) {
            if (sc->key() == QKeySequence(Qt::CTRL | Qt::Key_W)) {
                closeShortcut = sc;
            } else if (sc->key() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T)) {
                reopenShortcut = sc;
            }
        }
        QVERIFY(closeShortcut != nullptr);
        QVERIFY(reopenShortcut != nullptr);
        emit closeShortcut->activated();
        QCoreApplication::processEvents();
        QVERIFY(window.openNoteRelPaths().isEmpty());
        emit reopenShortcut->activated();
        QCoreApplication::processEvents();
        QCOMPARE(window.openNoteRelPaths(), QStringList({QStringLiteral("宿主.md")}));
    }

    void testPhase1StabilityAndTemplater()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/.obsidian/plugins/templater-obsidian")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/资料库/模版")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/归档/采集")));

        {
            QFile f(vault + QStringLiteral("/.obsidian/plugins/templater-obsidian/data.json"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{\"templates_folder\":\"资料库/模版\"}");
        }
        {
            QFile f(vault + QStringLiteral("/资料库/模版/采集.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("---\n时间: <% tp.date.now(\"YYYY-MM-DD\") %>\n---\n"
                    "<% await tp.file.move(\"/归档/采集/\" + tp.file.title) %>\n"
                    "# {{title}}\n");
        }
        {
            QFile f(vault + QStringLiteral("/甲.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("# 甲\n");
        }
        {
            QFile f(vault + QStringLiteral("/任务对齐.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("---\ntags: [test]\n---\n---\n- [ ] 第4行任务\n");
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        auto* rawEngine = enginePtr.get();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        QSignalSpy syncedSpy(&controller, &miniobsidian::AppController::vaultSynced);

        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        // 1. Templater tp.file.move redirects created note to archive folder
        emit window.createNoteRequested(QStringLiteral("新采集.md"),
                                        QStringLiteral("资料库/模版/采集.md"));
        QCoreApplication::processEvents();
        const auto archived = rawRepo->readNote(QStringLiteral("归档/采集/新采集.md"));
        QVERIFY(archived.has_value());
        QVERIFY(!archived->content.contains(QStringLiteral("<%")));
        QVERIFY(archived->content.contains(QStringLiteral("# 新采集")));

        // 2. Re-activating existing tab records history so Ctrl+[ navigates back
        emit window.noteSelected(QStringLiteral("甲.md"));
        QCoreApplication::processEvents();
        emit window.noteSelected(QStringLiteral("归档/采集/新采集.md"));
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeRelPath(), QStringLiteral("归档/采集/新采集.md"));

        QShortcut* backShortcut = nullptr;
        for (QShortcut* sc : window.findChildren<QShortcut*>()) {
            if (sc->key() == QKeySequence(Qt::CTRL | Qt::Key_BracketLeft)) {
                backShortcut = sc;
                break;
            }
        }
        QVERIFY(backShortcut != nullptr);
        emit backShortcut->activated();
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeRelPath(), QStringLiteral("甲.md"));

        // 3. Task line number stays exact even when body begins with a horizontal rule "---"
        const auto taskDoc = rawRepo->readNote(QStringLiteral("任务对齐.md"));
        QVERIFY(taskDoc.has_value());
        const QString previewMd = rawEngine->toPreviewMarkdown(
            taskDoc->content,
            [rawRepo](const QString& t) {
                return rawRepo->resolveLinkTarget(t, QStringLiteral("任务对齐.md"));
            });
        // Line 0: ---, Line 1: tags: [test], Line 2: ---, Line 3: ---, Line 4: - [ ] 第4行任务
        const QString fullWithFm =
            QStringLiteral("---\ntags: [test]\n---\n") + previewMd;
        const QString html = miniobsidian::renderMarkdownToHtml(
            fullWithFm, QStringLiteral("任务对齐"),
            miniobsidian::ThemeColors::lightTheme(), vault, QStringLiteral("任务对齐.md"));
        QVERIFY(html.contains(QStringLiteral("href=\"task://line/4\"")));

        // 4. QFileSystemWatcher detects external disk changes without WindowActivate
        syncedSpy.clear();
        {
            QFile ext(vault + QStringLiteral("/外部新增.md"));
            QVERIFY(ext.open(QIODevice::WriteOnly));
            ext.write("# 外部写入\n");
        }
        QTRY_VERIFY_WITH_TIMEOUT(syncedSpy.count() >= 1, 5000);
        QVERIFY(rawRepo->readNote(QStringLiteral("外部新增.md")).has_value());
    }

    void testPhase3WorkspaceAndFolderOps()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/.obsidian")));
        {
            QFile af(vault + QStringLiteral("/.obsidian/app.json"));
            QVERIFY(af.open(QIODevice::WriteOnly));
            af.write("{\"showUnsupportedFiles\": true, \"promptDelete\": false}");
        }
        {
            QFile f(vault + QStringLiteral("/笔记A.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("# 笔记A\n");
        }
        {
            QFile f(vault + QStringLiteral("/笔记B.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("# 笔记B\n");
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        // 1. Folder create / rename / delete via MainWindow signals
        emit window.createFolderRequested(QStringLiteral("资料夹"));
        QCoreApplication::processEvents();
        QVERIFY(QFileInfo(vault + QStringLiteral("/资料夹")).isDir());

        emit window.createNoteRequested(QStringLiteral("资料夹/子笔记.md"), QString());
        QCoreApplication::processEvents();
        QVERIFY(rawRepo->readNote(QStringLiteral("资料夹/子笔记.md")).has_value());

        emit window.renameFolderRequested(QStringLiteral("资料夹"), QStringLiteral("归档夹"));
        QCoreApplication::processEvents();
        QVERIFY(rawRepo->readNote(QStringLiteral("归档夹/子笔记.md")).has_value());

        emit window.deleteFolderRequested(QStringLiteral("归档夹"));
        QCoreApplication::processEvents();
        QVERIFY(!rawRepo->readNote(QStringLiteral("归档夹/子笔记.md")).has_value());

        // 2. Pinned tab immune to Ctrl+W + split pane moves tab to SecondaryTabs
        emit window.noteSelected(QStringLiteral("笔记A.md"));
        emit window.noteSelected(QStringLiteral("笔记B.md"));
        QCoreApplication::processEvents();

        window.togglePinCurrentTab(); // Pin 笔记B.md
        QShortcut* closeShortcut = nullptr;
        for (QShortcut* sc : window.findChildren<QShortcut*>()) {
            if (sc->key() == QKeySequence(Qt::CTRL | Qt::Key_W)) {
                closeShortcut = sc;
                break;
            }
        }
        QVERIFY(closeShortcut != nullptr);
        emit closeShortcut->activated();
        QCoreApplication::processEvents();
        QVERIFY(window.openNoteRelPaths().contains(QStringLiteral("笔记B.md")));

        window.splitCurrentTabRight();
        QCoreApplication::processEvents();
        auto* primary = window.findChild<QTabWidget*>(QStringLiteral("CenterTabs"));
        auto* secondary = window.findChild<QTabWidget*>(QStringLiteral("SecondaryTabs"));
        QVERIFY(primary != nullptr);
        QVERIFY(secondary != nullptr);
        QCOMPARE(primary->count(), 1);
        QCOMPARE(secondary->count(), 1);
        QCOMPARE(window.openNoteRelPaths().size(), 2);
    }

    void testPhase3BPropertiesBookmarksAndBase()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/.obsidian")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/项目")));
        {
            QFile tf(vault + QStringLiteral("/.obsidian/types.json"));
            QVERIFY(tf.open(QIODevice::WriteOnly));
            tf.write("{\"types\":{\"状态\":\"text\",\"已归档\":\"checkbox\",\"标签\":\"multitext\"}}");
        }
        {
            QFile n1(vault + QStringLiteral("/项目/设计文档.md"));
            QVERIFY(n1.open(QIODevice::WriteOnly));
            n1.write("---\n状态: 进行中\n已归档: false\n---\n# 设计文档\n待办 TODO-123\n");
        }
        {
            QFile n2(vault + QStringLiteral("/每日汇报.md"));
            QVERIFY(n2.open(QIODevice::WriteOnly));
            n2.write("# 今日汇报\n![[清单.base#全部]]\n跟进 TODO-999\n");
        }
        {
            QFile bf(vault + QStringLiteral("/清单.base"));
            QVERIFY(bf.open(QIODevice::WriteOnly));
            bf.write("filters:\n  and:\n    - 'file.folder.startsWith(\"项目\")'\nviews:\n"
                     "  - type: table\n    name: 全部\n    order:\n      - file.name\n      - 状态\n");
        }

        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto* rawRepo = repoPtr.get();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        QSignalSpy liveSpy(&controller, &miniobsidian::AppController::livePreviewReady);

        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        // 1. Visual YAML Properties edit updates frontmatter and SQLite v3 note_properties
        emit window.noteSelected(QStringLiteral("项目/设计文档.md"));
        QCoreApplication::processEvents();
        auto* tab = window.findChild<miniobsidian::NoteTab*>();
        QVERIFY(tab != nullptr);
        tab->setPropertyValue(QStringLiteral("状态"), QStringLiteral("已完成"));
        controller.flushPendingSaves();
        QCOMPARE(rawRepo->getNoteProperties(QStringLiteral("项目/设计文档.md")).value(QStringLiteral("状态")),
                 QStringLiteral("已完成"));
        const auto updatedDoc = rawRepo->readNote(QStringLiteral("项目/设计文档.md"));
        QVERIFY(updatedDoc.has_value());
        QVERIFY(updatedDoc->content.contains(QStringLiteral("# 设计文档")));

        // 2. Bookmarks persist cleanly in .obsidian/bookmarks.json
        window.toggleBookmarkForNote(QStringLiteral("项目/设计文档.md"));
        QVERIFY(window.isNoteBookmarked(QStringLiteral("项目/设计文档.md")));
        QFile bmFile(vault + QStringLiteral("/.obsidian/bookmarks.json"));
        QVERIFY(bmFile.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(bmFile.readAll()).contains(QStringLiteral("项目/设计文档.md")));

        // 3. Inline .base embed renders table markdown + standalone .base tab displays rows
        emit window.noteSelected(QStringLiteral("每日汇报.md"));
        QCoreApplication::processEvents();
        emit controller.onLivePreviewRequested(QStringLiteral("每日汇报.md"),
                                              QStringLiteral("# 今日汇报\n![[清单.base#全部]]\n"));
        QVERIFY(liveSpy.count() >= 1);
        const QString renderedMd = liveSpy.last().at(1).toString();
        QVERIFY(renderedMd.contains(QStringLiteral("设计文档")));
        QVERIFY(renderedMd.contains(QStringLiteral("已完成")));

        emit window.baseTableRequested(QStringLiteral("清单.base"), QStringLiteral("全部"));
        QCoreApplication::processEvents();
        auto* baseTable = window.findChild<QTableWidget*>(QStringLiteral("BaseTableWidget"));
        QVERIFY(baseTable != nullptr);
        QCOMPARE(baseTable->rowCount(), 1);
        QCOMPARE(baseTable->item(0, 0)->text(), QStringLiteral("设计文档"));

        // 3b. .base cards view UI: responsive cards, cover color/image, inline filter, mode toggle
        {
            QImage coverImg(24, 24, QImage::Format_ARGB32);
            coverImg.fill(QColor(0x7c, 0x3a, 0xed));
            QDir(vault).mkpath(QStringLiteral("assets"));
            QVERIFY(coverImg.save(vault + QStringLiteral("/assets/book_cover.png")));

            miniobsidian::ParsedNote cardA;
            cardA.title = QStringLiteral("卡片笔记A");
            cardA.tags = {QStringLiteral("目录")};
            cardA.frontmatter.insert(QStringLiteral("封面色彩代码"), QStringLiteral("#91D6FF"));
            cardA.frontmatter.insert(QStringLiteral("排序"), QStringLiteral("1"));
            QVERIFY(rawRepo->createNote(QStringLiteral("卡片/卡片笔记A.md"),
                                        QStringLiteral("---\n封面色彩代码: \"#91D6FF\"\ntags:\n  - 目录\n排序: 1\n---\n# 卡片笔记A\n"),
                                        cardA));

            miniobsidian::ParsedNote cardB;
            cardB.title = QStringLiteral("卡片笔记B");
            cardB.tags = {QStringLiteral("目录")};
            cardB.frontmatter.insert(QStringLiteral("封面色彩代码"), QStringLiteral("assets/book_cover.png"));
            cardB.frontmatter.insert(QStringLiteral("排序"), QStringLiteral("2"));
            QVERIFY(rawRepo->createNote(QStringLiteral("卡片/卡片笔记B.md"),
                                        QStringLiteral("---\n封面色彩代码: \"assets/book_cover.png\"\ntags:\n  - 目录\n排序: 2\n---\n# 卡片笔记B\n"),
                                        cardB));

            QFile cardBase(vault + QStringLiteral("/卡片目录.base"));
            QVERIFY(cardBase.open(QIODevice::WriteOnly));
            cardBase.write(
                "views:\n"
                "  - type: cards\n"
                "    name: 卡片视图\n"
                "    filters:\n"
                "      and:\n"
                "        - file.folder == \"卡片\"\n"
                "    order:\n"
                "      - file.name\n"
                "      - 排序\n"
                "    image: note.封面色彩代码\n"
                "    imageAspectRatio: 0.4\n"
                "    cardSize: 180\n"
                "  - type: table\n"
                "    name: 表格视图\n"
                "    filters:\n"
                "      and:\n"
                "        - file.folder == \"卡片\"\n"
                "    order:\n"
                "      - file.name\n");
            cardBase.close();
            controller.syncVaultFromDisk(false);

            emit window.baseTableRequested(QStringLiteral("卡片目录.base"), QStringLiteral("卡片视图"));
            QCoreApplication::processEvents();
            miniobsidian::BaseViewWidget* baseView = nullptr;
            for (auto* candidate : window.findChildren<miniobsidian::BaseViewWidget*>()) {
                if (candidate->basePath() == QStringLiteral("卡片目录.base")) {
                    baseView = candidate;
                    break;
                }
            }
            QVERIFY(baseView != nullptr);
            QVERIFY(baseView->isCardsMode());
            const auto cards = baseView->findChildren<QFrame*>(QStringLiteral("BaseCardFrame"));
            QCOMPARE(cards.size(), 2);

            QSignalSpy cardClickSpy(&window, &miniobsidian::MainWindow::noteSelected);
            QTest::mouseClick(cards.first(), Qt::LeftButton);
            QCoreApplication::processEvents();
            QCOMPARE(cardClickSpy.count(), 1);
            QVERIFY(cardClickSpy.first().first().toString().startsWith(QStringLiteral("卡片/")));

            // Filter cards inline
            auto* filterEdit = baseView->findChild<QLineEdit*>(QStringLiteral("BaseFilterEdit"));
            QVERIFY(filterEdit != nullptr);
            filterEdit->setText(QStringLiteral("笔记B"));
            QCoreApplication::processEvents();
            QCOMPARE(baseView->findChildren<QFrame*>(QStringLiteral("BaseCardFrame")).size(), 1);
            filterEdit->clear();
            QCoreApplication::processEvents();
            QCOMPARE(baseView->findChildren<QFrame*>(QStringLiteral("BaseCardFrame")).size(), 2);

            // Toggle to Table mode via button
            auto* tableBtn = baseView->findChild<QToolButton*>(QStringLiteral("BaseTableModeBtn"));
            QVERIFY(tableBtn != nullptr);
            tableBtn->click();
            QCoreApplication::processEvents();
            QVERIFY(!baseView->isCardsMode());
        }

        // 4. Vault-wide find & replace updates multiple files and re-indexes them
        emit window.vaultReplaceRequested(QStringLiteral("TODO"),
                                          QStringLiteral("DONE"),
                                          {QStringLiteral("项目/设计文档.md"),
                                           QStringLiteral("每日汇报.md")},
                                          false,
                                          false);
        QCoreApplication::processEvents();
        const auto r1 = rawRepo->readNote(QStringLiteral("项目/设计文档.md"));
        const auto r2 = rawRepo->readNote(QStringLiteral("每日汇报.md"));
        QVERIFY(r1.has_value() && r1->content.contains(QStringLiteral("DONE-123")));
        QVERIFY(r2.has_value() && r2->content.contains(QStringLiteral("DONE-999")));

        // 5. Random note + Periodic weekly note creation
        window.openRandomNote();
        QCoreApplication::processEvents();
        QVERIFY(!controller.activeRelPath().isEmpty());

        window.openPeriodicNote(QStringLiteral("weekly"));
        QCoreApplication::processEvents();
        QVERIFY(controller.activeRelPath().contains(QStringLiteral("-W")));
    }

    void testPhase4ClaudianAndGraph()
    {
        // 1. LocalCliAiBackend stream-json parsing & launch flags
        miniobsidian::AiConfig cliCfg;
        cliCfg.cliExecutable = QStringLiteral("claude.exe");
        cliCfg.cliArgsTemplate = QStringLiteral("-p {prompt}");
        const auto sjSpec = miniobsidian::LocalCliAiBackend::buildLaunchSpec(
            cliCfg, QStringLiteral("查询全库"), QStringLiteral("s-1"), false, true);
        QVERIFY(sjSpec.streamJson);
        QVERIFY(sjSpec.arguments.contains(QStringLiteral("--output-format")));
        QVERIFY(sjSpec.arguments.contains(QStringLiteral("stream-json")));

        const auto thinkDelta = miniobsidian::LocalCliAiBackend::parseStreamJsonLine(
            R"({"type":"content_block_delta","delta":{"type":"thinking_delta","thinking":"先检索笔记"}})");
        QCOMPARE(thinkDelta.thinkingDelta, QStringLiteral("先检索笔记"));

        const auto toolStart = miniobsidian::LocalCliAiBackend::parseStreamJsonLine(
            R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"call_1","name":"Grep","input":{"pattern":"图谱"}}]}})");
        QCOMPARE(toolStart.toolEvents.size(), 1);
        QCOMPARE(toolStart.toolEvents.first().toolName, QStringLiteral("Grep"));
        QVERIFY(!toolStart.toolEvents.first().finished);

        const auto toolDone = miniobsidian::LocalCliAiBackend::parseStreamJsonLine(
            R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"call_1","content":"命中 3 处","is_error":false}]}})");
        QCOMPARE(toolDone.toolEvents.size(), 1);
        QVERIFY(toolDone.toolEvents.first().finished);
        QVERIFY(toolDone.toolEvents.first().ok);

        // 2. Per-vault Claudian session isolation & tool card rendering + GraphView .obsidian/graph.json
        QTemporaryDir dirA;
        QTemporaryDir dirB;
        QVERIFY(dirA.isValid() && dirB.isValid());
        {
            QDir(dirA.path()).mkpath(QStringLiteral(".obsidian"));
            QFile a1(dirA.path() + QStringLiteral("/笔记A.md"));
            QVERIFY(a1.open(QIODevice::WriteOnly));
            a1.write("# 笔记A\n#标签A\n");
            QFile gf(dirA.path() + QStringLiteral("/.obsidian/graph.json"));
            QVERIFY(gf.open(QIODevice::WriteOnly));
            gf.write("{\"showTags\":true,\"repelStrength\":1.5,\"colorGroups\":[{\"query\":\"#标签A\",\"colorHex\":\"#7c3aed\"}]}");
        }
        {
            QFile b1(dirB.path() + QStringLiteral("/笔记B.md"));
            QVERIFY(b1.open(QIODevice::WriteOnly));
            b1.write("# 笔记B\n");
        }

        qputenv("MINIOBSIDIAN_FORCE_SESSION_STORE", "1");
        auto repoPtr = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto enginePtr = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repoPtr), std::move(enginePtr), &window);
        auto stubBackend = std::make_unique<miniobsidian::HttpApiAiBackend>();
        Q_UNUSED(stubBackend);

        emit window.openVaultRequested(dirA.path());
        QCoreApplication::processEvents();

        // Append tool progress card event
        window.appendAiToolEvent(miniobsidian::AiToolEvent{
            QStringLiteral("t1"), QStringLiteral("search_notes"), QStringLiteral("笔记A"),
            QStringLiteral("[{\"relPath\":\"笔记A.md\"}]"), true, true});
        QVERIFY(window.findChild<QWidget*>(QStringLiteral("AiToolsContainer")) != nullptr);

        // Save conversation into Vault A's .miniobsidian/claudian_sessions.json
        emit window.aiNewConversationRequested();
        QCoreApplication::processEvents();
        QSignalSpy errSpy(&controller, &miniobsidian::AppController::errorOccurred);
        // Directly trigger rename on active empty/populated session via controller helper
        // Trigger a chat message through a quick stub backend
        class ReplyStub final : public miniobsidian::IAiBackend {
        public:
            miniobsidian::AiBackendType backendType() const override { return miniobsidian::AiBackendType::HttpApi; }
            void sendRequest(const miniobsidian::AiRequest&, const miniobsidian::AiConfig&) override {
                emit chunkReceived(QStringLiteral("来自 Vault A 的回复"));
                emit statusChanged(QStringLiteral("完成"));
                emit finished(QStringLiteral("来自 Vault A 的回复"));
            }
            void cancel() override {}
        };
        controller.setAiBackend(std::make_unique<ReplyStub>());
        emit window.aiSendRequested(QStringLiteral("你好 Vault A"), false);
        QCoreApplication::processEvents();
        QVERIFY(QFileInfo::exists(dirA.path() + QStringLiteral("/.miniobsidian/claudian_sessions.json")));

        // Export conversation to a Markdown note
        emit window.aiExportConversationRequested();
        QCoreApplication::processEvents();
        QVERIFY(controller.activeRelPath().startsWith(QStringLiteral("Claudian导出/")));

        // Switch to Vault B -> Vault A's sessions must not leak into Vault B
        emit window.openVaultRequested(dirB.path());
        QCoreApplication::processEvents();
        QVERIFY(!QFileInfo::exists(dirB.path() + QStringLiteral("/.miniobsidian/claudian_sessions.json")));

        // GraphView reads .obsidian/graph.json cleanly
        miniobsidian::GraphView graphView;
        graphView.setVaultRoot(dirA.path());
        QVERIFY(graphView.options().showTags);
        QCOMPARE(graphView.options().colorGroups.size(), 1);
        QCOMPARE(graphView.options().colorGroups.first().query, QStringLiteral("#标签A"));
        QVERIFY(qAbs(graphView.options().repelStrength - 1.5) < 0.01);

        // Native Obsidian graph.json scaling & read-only protection
        QTemporaryDir dirObs;
        QVERIFY(dirObs.isValid());
        QDir(dirObs.path()).mkpath(QStringLiteral(".obsidian"));
        const QByteArray nativeGraphBytes(
            "{\"showTags\":true,\"repelStrength\":10,\"linkDistance\":250,"
            "\"textFadeMultiplier\":0,\"colorGroups\":[{\"query\":\"#多标签\",\"color\":{\"a\":1,\"rgb\":8141549}}]}");
        {
            QFile ngf(dirObs.path() + QStringLiteral("/.obsidian/graph.json"));
            QVERIFY(ngf.open(QIODevice::WriteOnly));
            ngf.write(nativeGraphBytes);
        }
        miniobsidian::GraphView obsGraphView;
        obsGraphView.setVaultRoot(dirObs.path());
        QVERIFY(qAbs(obsGraphView.options().repelStrength - 1.0) < 0.01);
        QVERIFY(qAbs(obsGraphView.options().linkDistance - 1.0) < 0.01);
        QVERIFY(qAbs(obsGraphView.options().textFadeThreshold - 0.45) < 0.01);
        QCOMPARE(obsGraphView.options().colorGroups.size(), 1);
        QCOMPARE(obsGraphView.options().colorGroups.first().colorHex, QStringLiteral("#7c3aed"));

        obsGraphView.setLocalMode(false); // triggers update/save path safely
        if (auto* orphanCheck = obsGraphView.findChild<QCheckBox*>(QStringLiteral("GraphToggle"))) {
            orphanCheck->toggle();
        }
        QFile verifyNative(dirObs.path() + QStringLiteral("/.obsidian/graph.json"));
        QVERIFY(verifyNative.open(QIODevice::ReadOnly));
        QCOMPARE(verifyNative.readAll(), nativeGraphBytes);
        QVERIFY(QFileInfo::exists(dirObs.path() + QStringLiteral("/.miniobsidian/graph.json")));

        qunsetenv("MINIOBSIDIAN_FORCE_SESSION_STORE");
        Q_UNUSED(errSpy);
    }

    void testSvgRenderingSupport()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/assets")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/notes")));

        const QByteArray sampleSvg(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 240 120\">"
            "<rect width=\"240\" height=\"120\" fill=\"#4f46e5\"/>"
            "</svg>");
        {
            QFile f1(vault + QStringLiteral("/assets/diagram.svg"));
            QVERIFY(f1.open(QIODevice::WriteOnly));
            f1.write(sampleSvg);
        }
        {
            QFile f2(vault + QStringLiteral("/assets/my diagram.svg"));
            QVERIFY(f2.open(QIODevice::WriteOnly));
            f2.write(sampleSvg);
        }

        const QString md = QStringLiteral(
            "![[diagram.svg]]\n\n"
            "![[diagram.svg|320]]\n\n"
            "![架构图](assets/diagram.svg)\n\n"
            "![空格图](<assets/my diagram.svg> \"说明\")\n\n"
            "![编码图](assets/my%20diagram.svg)\n\n"
            "![数据URI](data:image/svg+xml;base64,%1)\n\n"
            "<svg viewBox=\"0 0 200 80\">\n"
            "  <rect width=\"200\" height=\"80\" fill=\"#10b981\"/>\n"
            "</svg>\n\n"
            "行内徽标 <svg width=\"16\" height=\"16\"><circle cx=\"8\" cy=\"8\" r=\"6\"/></svg> 文本。\n\n"
            "```svg\n"
            "<svg viewBox=\"0 0 100 40\"><rect width=\"100\" height=\"40\" fill=\"#f59e0b\"/></svg>\n"
            "```\n\n"
            "<svg onload=\"alert(1)\"><script>alert(2)</script><circle cx=\"10\" cy=\"10\" r=\"5\"/></svg>\n\n"
            "代码占位 `<svg><rect/></svg>` 保留原文。\n")
                               .arg(QString::fromLatin1(sampleSvg.toBase64()));

        const QString html = miniobsidian::renderMarkdownToHtml(
            md, QStringLiteral("SVG测试"), miniobsidian::ThemeColors::lightTheme(),
            vault, QStringLiteral("notes/SVG测试.md"), 600);

        QVERIFY(!html.contains(QStringLiteral("附件未找到")));
        QVERIFY(html.contains(QStringLiteral("diagram.svg")));
        QVERIFY(html.contains(QStringLiteral("width=\"320\"")));
        QVERIFY(html.contains(QStringLiteral("my diagram.svg"))
                || html.contains(QStringLiteral("my%20diagram.svg")));
        QVERIFY(html.contains(QStringLiteral("alt=\"架构图\"")));
        QVERIFY(html.contains(QStringLiteral("alt=\"空格图\"")));
        QVERIFY(html.contains(QStringLiteral("alt=\"编码图\"")));
        QVERIFY(html.contains(QStringLiteral("src=\"data:image/svg+xml;base64,")));
        QVERIFY(html.contains(QStringLiteral("&lt;svg&gt;&lt;rect/&gt;&lt;/svg&gt;")));

        static const QRegularExpression dataRe(QStringLiteral("data:image/svg\\+xml;base64,([A-Za-z0-9+/=]+)"));
        auto it = dataRe.globalMatch(html);
        int svgCount = 0;
        while (it.hasNext()) {
            const auto match = it.next();
            const QByteArray decoded = QByteArray::fromBase64(match.captured(1).toLatin1());
            QVERIFY(!decoded.contains("<script"));
            QVERIFY(!decoded.contains("onload="));
            QVERIFY(decoded.contains("xmlns=\"http://www.w3.org/2000/svg\""));
            const QImage renderedImg = QImage::fromData(decoded, "SVG");
            QVERIFY2(!renderedImg.isNull(), "Qt SVG image plugin failed to decode rendered inline SVG");
            ++svgCount;
        }
        QVERIFY2(svgCount >= 5, qPrintable(QString::number(svgCount)));

        QTextDocument doc;
        doc.setHtml(html);
        const auto matchFirst = dataRe.match(html);
        QVERIFY(matchFirst.hasMatch());
        const QVariant res = doc.resource(
            QTextDocument::ImageResource,
            QUrl(QStringLiteral("data:image/svg+xml;base64,") + matchFirst.captured(1)));
        QVERIFY2(res.isValid() && !qvariant_cast<QImage>(res).isNull(),
                 "QTextDocument did not resolve data:image/svg+xml;base64 resource");
    }

    void testObsidianHotkeysJsonMapping()
    {
        // 1. HotkeyManager parsing, [] unbinding, conflict resolution & CodeMirror keymap export
        miniobsidian::HotkeyManager hk;
        const QByteArray sampleJson = R"({
          "workspace:next-tab": [],
          "app:delete-file": [{ "modifiers": ["Mod", "Shift"], "key": "D" }],
          "theme:toggle-light-dark": [{ "modifiers": ["Mod", "Shift"], "key": "B" }],
          "editor:set-heading-1": [{ "modifiers": ["Mod"], "key": "1" }],
          "periodic-notes:open-daily-note": [{ "modifiers": ["Ctrl"], "key": "1" }],
          "editor:delete-paragraph": [{ "modifiers": ["Mod", "Shift"], "key": "K" }]
        })";
        QVERIFY(hk.loadFromJson(sampleJson));
        QVERIFY(hk.sequencesFor(QStringLiteral("workspace:next-tab")).isEmpty());
        QCOMPARE(hk.sequencesFor(QStringLiteral("app:delete-file")).first(),
                 QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
        QCOMPARE(hk.sequencesFor(QStringLiteral("editor:set-heading-1")).first(),
                 QKeySequence(Qt::CTRL | Qt::Key_1));
        // Conflicting Ctrl+1 global hotkey resolves to Alt+1 so editor:set-heading-1 keeps Ctrl+1
        QCOMPARE(hk.sequencesFor(QStringLiteral("periodic-notes:open-daily-note")).first(),
                 QKeySequence(Qt::ALT | Qt::Key_1));

        const QJsonObject cmMap = hk.toWebEditorKeymap();
        QCOMPARE(cmMap.value(QStringLiteral("editor:delete-paragraph")).toArray().first().toString(),
                 QStringLiteral("Ctrl-Shift-k"));

        // 2. When editor:set-heading-1 is unbound ([]), Ctrl+1 stays untouched on periodic-notes
        const QByteArray noConflictJson = R"({
          "editor:set-heading-1": [],
          "periodic-notes:open-daily-note": [{ "modifiers": ["Ctrl"], "key": "1" }]
        })";
        QVERIFY(hk.loadFromJson(noConflictJson));
        QVERIFY(hk.sequencesFor(QStringLiteral("editor:set-heading-1")).isEmpty());
        QCOMPARE(hk.sequencesFor(QStringLiteral("periodic-notes:open-daily-note")).first(),
                 QKeySequence(Qt::CTRL | Qt::Key_1));
        QVERIFY(hk.toWebEditorKeymap().value(QStringLiteral("editor:set-heading-1")).toArray().isEmpty());

        // 3. MainWindow dynamic QShortcut reload across vaults with/without .obsidian/hotkeys.json
        QTemporaryDir vaultWithHotkeys;
        QTemporaryDir vaultDefault;
        QVERIFY(vaultWithHotkeys.isValid() && vaultDefault.isValid());
        QVERIFY(QDir(vaultWithHotkeys.path()).mkpath(QStringLiteral(".obsidian")));
        {
            QFile hf(vaultWithHotkeys.path() + QStringLiteral("/.obsidian/hotkeys.json"));
            QVERIFY(hf.open(QIODevice::WriteOnly));
            hf.write(sampleJson);
        }

        miniobsidian::MainWindow window;
        auto hasShortcut = [&window](const QKeySequence& target) {
            for (QShortcut* sc : window.findChildren<QShortcut*>()) {
                if (sc->key() == target) {
                    return true;
                }
            }
            return false;
        };

        // Initially defaults include Ctrl+Tab and exclude Ctrl+Shift+D
        QVERIFY(hasShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab)));
        QVERIFY(!hasShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D)));

        window.setVaultPath(vaultWithHotkeys.path());
        QVERIFY(!hasShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab)));
        QVERIFY(hasShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D)));
        QVERIFY(hasShortcut(QKeySequence(Qt::ALT | Qt::Key_1)));

        // Switching to a vault without hotkeys.json restores built-in defaults
        window.setVaultPath(vaultDefault.path());
        QVERIFY(hasShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab)));
        QVERIFY(!hasShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D)));
    }

    void testP1WebEditorZoomAndVaultCssFusion()
    {
        // 1. ThemeManager::loadVaultCustomCss extracts theme variables cleanly & rejects unsafe rules/paths
        QTemporaryDir vaultDir;
        QVERIFY(vaultDir.isValid());
        const QString obs = vaultDir.path() + QStringLiteral("/.obsidian");
        QVERIFY(QDir().mkpath(obs + QStringLiteral("/themes/SampleTheme")));
        QVERIFY(QDir().mkpath(obs + QStringLiteral("/snippets")));
        {
            QFile af(obs + QStringLiteral("/appearance.json"));
            QVERIFY(af.open(QIODevice::WriteOnly));
            af.write("{\"cssTheme\":\"SampleTheme\",\"enabledCssSnippets\":[\"cards\",\"../escape\"]}");
        }
        {
            QFile tf(obs + QStringLiteral("/themes/SampleTheme/theme.css"));
            QVERIFY(tf.open(QIODevice::WriteOnly));
            tf.write(".theme-light { --h1-color: #123456; --tag-color: #654321; } body { display: none; --accent: #abcdef; }");
        }
        {
            QFile sf(obs + QStringLiteral("/snippets/cards.css"));
            QVERIFY(sf.open(QIODevice::WriteOnly));
            sf.write(".cards table { border-radius: 8px; }");
        }
        {
            QFile uf(obs + QStringLiteral("/snippets/unused.css"));
            QVERIFY(uf.open(QIODevice::WriteOnly));
            uf.write(".should-not-load { color: red; }");
        }
        {
            QFile ef(vaultDir.path() + QStringLiteral("/escape.css"));
            QVERIFY(ef.open(QIODevice::WriteOnly));
            ef.write(".escaped { color: red; }");
        }

        const QString customCss = miniobsidian::ThemeManager::instance().loadVaultCustomCss(vaultDir.path());
        QVERIFY(customCss.contains(QStringLiteral("--h1-color: #123456;")));
        QVERIFY(customCss.contains(QStringLiteral("--accent: #abcdef;")));
        QVERIFY(!customCss.contains(QStringLiteral("display: none")));
        QVERIFY(customCss.contains(QStringLiteral("border-radius: 8px")));
        QVERIFY(!customCss.contains(QStringLiteral("should-not-load")));
        QVERIFY(!customCss.contains(QStringLiteral("escaped")));

        // 2. Editor zoom persistence & NoteTab font scaling
        QSettings backup(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
        const QVariant prevZoom = backup.value(QStringLiteral("Workspace/editorZoom"));

        qputenv("MINIOBSIDIAN_FORCE_SESSION_STORE", "1");
        {
            miniobsidian::MainWindow win1;
            win1.setEditorZoom(1.4);
            QVERIFY(qAbs(win1.editorZoom() - 1.4) < 0.01);
            win1.setEditorZoom(5.0);
            QVERIFY(qAbs(win1.editorZoom() - 2.2) < 0.01);

            bool hasResetShortcut = false;
            for (QShortcut* sc : win1.findChildren<QShortcut*>()) {
                if (sc->key() == QKeySequence(Qt::CTRL | Qt::Key_0)) {
                    hasResetShortcut = true;
                    break;
                }
            }
            QVERIFY(hasResetShortcut);
        }
        {
            miniobsidian::MainWindow win2;
            win2.restoreWindowLayout();
            QVERIFY(qAbs(win2.editorZoom() - 2.2) < 0.01);

            miniobsidian::NoteDocument doc;
            doc.meta.relPath = QStringLiteral("zoom.md");
            doc.meta.title = QStringLiteral("Zoom");
            doc.content = QStringLiteral("# Zoom");
            miniobsidian::NoteTab tab(doc, QStringLiteral("# Zoom"));
            tab.setZoomScale(1.5);
            QVERIFY(qAbs(tab.zoomScale() - 1.5) < 0.01);
            auto* ed = tab.findChild<QPlainTextEdit*>(QStringLiteral("NoteEditor"));
            QVERIFY(ed != nullptr);
            QVERIFY(ed->font().pointSizeF() > 15.0);
        }
        if (prevZoom.isValid()) {
            backup.setValue(QStringLiteral("Workspace/editorZoom"), prevZoom);
        } else {
            backup.remove(QStringLiteral("Workspace/editorZoom"));
        }
        backup.sync();
        qunsetenv("MINIOBSIDIAN_FORCE_SESSION_STORE");
    }

    void testP1MultiPaneWorkspaceAndPersistence()
    {
        struct SessionRestoreGuard {
            QSettings backup{QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian")};
            QVariant prevVault = backup.value(QStringLiteral("Workspace/lastVaultPath"));
            QVariant prevTabs = backup.value(QStringLiteral("Workspace/openTabs"));
            QVariant prevActive = backup.value(QStringLiteral("Workspace/activeTab"));
            ~SessionRestoreGuard()
            {
                auto restoreKey = [this](const QString& key, const QVariant& val) {
                    if (val.isValid()) {
                        backup.setValue(key, val);
                    } else {
                        backup.remove(key);
                    }
                };
                restoreKey(QStringLiteral("Workspace/lastVaultPath"), prevVault);
                restoreKey(QStringLiteral("Workspace/openTabs"), prevTabs);
                restoreKey(QStringLiteral("Workspace/activeTab"), prevActive);
                backup.sync();
                qunsetenv("MINIOBSIDIAN_FORCE_SESSION_STORE");
            }
        } sessionGuard;

        QTemporaryDir vaultDir;
        QVERIFY(vaultDir.isValid());
        const QString vault = vaultDir.path();
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/.obsidian")));

        const QByteArray obsidianSentinel("{\"sentinel\":true}");
        {
            QFile of(vault + QStringLiteral("/.obsidian/workspace.json"));
            QVERIFY(of.open(QIODevice::WriteOnly));
            of.write(obsidianSentinel);
        }
        for (const QString& name : {QStringLiteral("a.md"), QStringLiteral("b.md"), QStringLiteral("c.md")}) {
            QFile f(vault + QLatin1Char('/') + name);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(("# " + name.left(1) + "\n").toUtf8());
        }

        qputenv("MINIOBSIDIAN_FORCE_SESSION_STORE", "1");

        {
            auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
            auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
            miniobsidian::MainWindow win1;
            miniobsidian::AppController ctrl1(std::move(repo), std::move(engine), &win1);
            emit win1.openVaultRequested(vault);
            QCoreApplication::processEvents();

            emit win1.noteSelected(QStringLiteral("a.md"));
            QCoreApplication::processEvents();
            win1.togglePinCurrentTab();

            emit win1.noteSelected(QStringLiteral("b.md"));
            emit win1.noteSelected(QStringLiteral("c.md"));
            QCoreApplication::processEvents();

            // Split b.md to the right -> SecondaryTabs, then split c.md down -> SplitTabs_3.
            emit win1.noteSelected(QStringLiteral("b.md"));
            QCoreApplication::processEvents();
            win1.splitCurrentTabRight();
            QCoreApplication::processEvents();
            QCOMPARE(win1.splitPaneCount(), 2);

            emit win1.noteSelected(QStringLiteral("c.md"));
            QCoreApplication::processEvents();
            win1.splitCurrentTabDown();
            QCoreApplication::processEvents();
            QCOMPARE(win1.splitPaneCount(), 3);

            auto* p1 = win1.findChild<QTabWidget*>(QStringLiteral("CenterTabs"));
            auto* p2 = win1.findChild<QTabWidget*>(QStringLiteral("SecondaryTabs"));
            auto* p3 = win1.findChild<QTabWidget*>(QStringLiteral("SplitTabs_3"));
            QVERIFY(p1 != nullptr);
            QVERIFY(p2 != nullptr);
            QVERIFY(p3 != nullptr);
            QCOMPARE(p1->count(), 1);
            QCOMPARE(p2->count(), 1);
            QCOMPARE(p3->count(), 1);

            ctrl1.saveWorkspaceState();
        }

        // Verify .obsidian/workspace.json was untouched and .miniobsidian/workspace.json was written.
        {
            QFile of(vault + QStringLiteral("/.obsidian/workspace.json"));
            QVERIFY(of.open(QIODevice::ReadOnly));
            QCOMPARE(of.readAll(), obsidianSentinel);

            QFile mf(vault + QStringLiteral("/.miniobsidian/workspace.json"));
            QVERIFY(mf.exists());
            QVERIFY(mf.open(QIODevice::ReadOnly));
            const QJsonDocument doc = QJsonDocument::fromJson(mf.readAll());
            QVERIFY(doc.isObject());
            QVERIFY(doc.object().value(QStringLiteral("layout")).isObject());
        }

        // Restore into a fresh MainWindow + AppController
        {
            auto repo2 = std::make_unique<miniobsidian::SqliteNoteRepository>();
            auto engine2 = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
            miniobsidian::MainWindow win2;
            miniobsidian::AppController ctrl2(std::move(repo2), std::move(engine2), &win2);
            ctrl2.restoreLastWorkspace();
            QCoreApplication::processEvents();

            QCOMPARE(win2.splitPaneCount(), 3);
            QCOMPARE(win2.openNoteRelPaths().size(), 3);
            QCOMPARE(win2.activeNoteRelPath(), QStringLiteral("c.md"));

            auto* p1 = win2.findChild<QTabWidget*>(QStringLiteral("CenterTabs"));
            auto* p2 = win2.findChild<QTabWidget*>(QStringLiteral("SecondaryTabs"));
            auto* p3 = win2.findChild<QTabWidget*>(QStringLiteral("SplitTabs_3"));
            QVERIFY(p1 != nullptr);
            QVERIFY(p2 != nullptr);
            QVERIFY(p3 != nullptr);
            QCOMPARE(p1->count(), 1);
            QCOMPARE(p2->count(), 1);
            QCOMPARE(p3->count(), 1);
            QVERIFY(p1->tabText(0).startsWith(QStringLiteral("📌 ")));

            // Closing last tab in non-primary panes collapses them back down automatically.
            emit p3->tabCloseRequested(0);
            QCoreApplication::processEvents();
            QCOMPARE(win2.splitPaneCount(), 2);

            emit p2->tabCloseRequested(0);
            QCoreApplication::processEvents();
            QCOMPARE(win2.splitPaneCount(), 1);
        }
    }

    void testPhaseAWorkbenchLayout()
    {
        miniobsidian::MainWindow window;

        miniobsidian::NoteDocument doc;
        doc.meta.relPath = QStringLiteral("2026-12-19.md");
        doc.meta.title = QStringLiteral("2026-12-19");
        doc.content = QStringLiteral(
            "---\n"
            "journal: 日记\n"
            "journal-date: 2026-12-19\n"
            "---\n\n"
            "# Fuzzy Task\n\n"
            "## Day Do\n\n"
            "### 复习区\n\n"
            "测试 中文 English words\n\n"
            "### 今天的笔记\n\n"
            "今日记录\n");

        window.openNoteTab(doc, doc.content);
        window.setVaultPath(QStringLiteral("C:/dummy/可以可以"));
        QCoreApplication::processEvents();

        auto* rightSplitter = window.findChild<QSplitter*>(QStringLiteral("RightSplitter"));
        QVERIFY(rightSplitter != nullptr);
        QCOMPARE(rightSplitter->count(), 2);
        QVERIFY(window.findChild<QWidget*>(QStringLiteral("RightTopPane")) != nullptr);
        QVERIFY(window.findChild<QWidget*>(QStringLiteral("RightBottomPane")) != nullptr);

        auto* outlinePanel = window.findChild<miniobsidian::OutlinePanel*>(QStringLiteral("OutlinePanel"));
        auto* outlineTree = window.findChild<QTreeWidget*>(QStringLiteral("OutlineTree"));
        auto* outlineSearch = window.findChild<QLineEdit*>(QStringLiteral("OutlineSearchInput"));
        QVERIFY(outlinePanel != nullptr);
        QVERIFY(outlineTree != nullptr);
        QVERIFY(outlineSearch != nullptr);
        QCOMPARE(outlineTree->topLevelItemCount(), 1);
        QTreeWidgetItem* h1 = outlineTree->topLevelItem(0);
        QCOMPARE(h1->text(0), QStringLiteral("Fuzzy Task"));
        QCOMPARE(h1->childCount(), 1);
        QTreeWidgetItem* h2 = h1->child(0);
        QCOMPARE(h2->text(0), QStringLiteral("Day Do"));
        QCOMPARE(h2->childCount(), 2);
        QTreeWidgetItem* h3Review = h2->child(0);
        QTreeWidgetItem* h3Today = h2->child(1);
        QCOMPARE(h3Review->text(0), QStringLiteral("复习区"));
        QCOMPARE(h3Today->text(0), QStringLiteral("今天的笔记"));

        outlineSearch->setText(QStringLiteral("复习"));
        QCoreApplication::processEvents();
        QVERIFY(!h1->isHidden());
        QVERIFY(!h2->isHidden());
        QVERIFY(!h3Review->isHidden());
        QVERIFY(h3Today->isHidden());

        auto* vaultFooter = window.findChild<QWidget*>(QStringLiteral("VaultFooter"));
        auto* vaultBtn = window.findChild<QToolButton*>(QStringLiteral("VaultButton"));
        QVERIFY(vaultFooter != nullptr);
        QVERIFY(vaultBtn != nullptr);
        QCOMPARE(vaultBtn->text(), QStringLiteral("可以可以"));

        auto* backlinksBtn = window.findChild<QToolButton*>(QStringLiteral("StatusBacklinksButton"));
        auto* propsLabel = window.findChild<QLabel*>(QStringLiteral("StatusPropsLabel"));
        auto* statusLabel = window.findChild<QLabel*>(QStringLiteral("StatusLabel"));
        auto* syncLabel = window.findChild<QLabel*>(QStringLiteral("StatusSyncLabel"));
        QVERIFY(backlinksBtn != nullptr);
        QVERIFY(propsLabel != nullptr);
        QVERIFY(statusLabel != nullptr);
        QVERIFY(syncLabel != nullptr);
        QVERIFY(propsLabel->text().contains(QStringLiteral("2 个笔记属性")));
        QVERIFY(statusLabel->text().contains(QStringLiteral("个词")));
        QVERIFY(statusLabel->text().contains(QStringLiteral("个字符")));
        QCOMPARE(syncLabel->text(), QStringLiteral("已同步"));

        auto* tab = window.findChild<miniobsidian::NoteTab*>();
        QVERIFY(tab != nullptr);
        QCOMPARE(tab->propertyCount(), 2);
        QSignalSpy backSpy(tab, &miniobsidian::NoteTab::navigateBackRequested);
        QSignalSpy fwdSpy(tab, &miniobsidian::NoteTab::navigateForwardRequested);
        QVERIFY(backSpy.isValid());
        QVERIFY(fwdSpy.isValid());
        const auto navBtns = tab->findChildren<QToolButton*>(QStringLiteral("ModeToggle"));
        for (QToolButton* btn : navBtns) {
            if (btn->toolTip().contains(QStringLiteral("后退"))) {
                btn->click();
            } else if (btn->toolTip().contains(QStringLiteral("前进"))) {
                btn->click();
            }
        }
        QCOMPARE(backSpy.count(), 1);
        QCOMPARE(fwdSpy.count(), 1);
    }

    void testPhaseBJournalCalendarAndDates()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString vault = tempDir.path();
        QDir root(vault);
        QVERIFY(root.mkpath(QStringLiteral(".obsidian")));
        QVERIFY(root.mkpath(QStringLiteral("_templates")));
        QVERIFY(root.mkpath(QStringLiteral("日记")));

        {
            QFile cfg(root.filePath(QStringLiteral(".obsidian/daily-notes.json")));
            QVERIFY(cfg.open(QIODevice::WriteOnly));
            cfg.write("{\"folder\":\"日记\",\"format\":\"YYYY-MM-DD\",\"template\":\"_templates/日记\"}");
        }
        {
            QFile tpl(root.filePath(QStringLiteral("_templates/日记.md")));
            QVERIFY(tpl.open(QIODevice::WriteOnly));
            tpl.write("---\njournal: 日记\njournal-date: <% tp.date.now(\"YYYY/MM/DD\") %>\n---\n\n# {{date}}\n");
        }
        {
            QFile day19(root.filePath(QStringLiteral("日记/2026-12-19.md")));
            QVERIFY(day19.open(QIODevice::WriteOnly));
            day19.write("---\njournal: 日记\njournal-date: 2026/12/19\n---\n\n# 2026-12-19\n");
        }

        auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);

        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        auto* cal = window.findChild<miniobsidian::JournalCalendarWidget*>(QStringLiteral("JournalCalendarWidget"));
        QVERIFY(cal != nullptr);
        QVERIFY(cal->hasJournalDate(QDate(2026, 12, 19)));
        QVERIFY(!cal->hasJournalDate(QDate(2026, 12, 20)));

        emit window.noteSelected(QStringLiteral("日记/2026-12-19.md"));
        QCoreApplication::processEvents();
        QCOMPARE(cal->selectedDate(), QDate(2026, 12, 19));
        QCOMPARE(cal->displayedMonth(), QDate(2026, 12, 1));

        // Clicking 2026-12-20 on the calendar creates it with target date 2026-12-20
        emit cal->dateActivated(QDate(2026, 12, 20));
        QCoreApplication::processEvents();

        QCOMPARE(window.activeNoteRelPath(), QStringLiteral("日记/2026-12-20.md"));
        QVERIFY(cal->hasJournalDate(QDate(2026, 12, 20)));

        QFile day20(root.filePath(QStringLiteral("日记/2026-12-20.md")));
        QVERIFY(day20.exists());
        QVERIFY(day20.open(QIODevice::ReadOnly));
        const QString day20Text = QString::fromUtf8(day20.readAll());
        QVERIFY(day20Text.contains(QStringLiteral("2026/12/20")));
        QVERIFY(day20Text.contains(QStringLiteral("# 2026-12-20")));

        // Navigating back from NoteTab's journalDateRequested opens 2026-12-19.md
        auto* activeTab = window.findChildren<miniobsidian::NoteTab*>().last();
        QVERIFY(activeTab != nullptr);
        emit activeTab->journalDateRequested(QDate(2026, 12, 19));
        QCoreApplication::processEvents();
        QCOMPARE(window.activeNoteRelPath(), QStringLiteral("日记/2026-12-19.md"));
        QCOMPARE(cal->selectedDate(), QDate(2026, 12, 19));
    }

    void testPhaseCClaudianProPanel()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString vault = tempDir.path();
        {
            QFile f(vault + QStringLiteral("/欢迎.md"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("# 欢迎\n\n测试内容\n");
        }

        const QByteArray prevEnv = qgetenv("MINIOBSIDIAN_FORCE_SESSION_STORE");
        qputenv("MINIOBSIDIAN_FORCE_SESSION_STORE", "1");

        auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::MainWindow window;
        miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);

        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        auto* rail = window.findChild<miniobsidian::AiSessionsPanel*>(QStringLiteral("AiSessionsRail"));
        auto* list = window.findChild<QListWidget*>(QStringLiteral("AiSessionList"));
        auto* ring = window.findChild<miniobsidian::AiContextRing*>(QStringLiteral("AiContextRing"));
        auto* approval = window.findChild<QComboBox*>(QStringLiteral("AiApprovalCombo"));
        QVERIFY(rail != nullptr);
        QVERIFY(list != nullptr);
        QVERIFY(ring != nullptr);
        QVERIFY(approval != nullptr);

        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        QVector<miniobsidian::AiSessionMeta> metas = {
            {QStringLiteral("s1"), QStringLiteral("今天会话"), nowMs, false},
            {QStringLiteral("s2"), QStringLiteral("五天前会话"), nowMs - 5LL * 86400LL * 1000LL, false},
            {QStringLiteral("s3"), QStringLiteral("更早会话"), nowMs - 45LL * 86400LL * 1000LL, false},
            {QStringLiteral("s4"), QStringLiteral("已归档会话"), nowMs - 2LL * 86400LL * 1000LL, true},
        };
        window.setAiSessionList(metas, QStringLiteral("s1"));
        QCoreApplication::processEvents();

        QStringList labels;
        for (int i = 0; i < list->count(); ++i) {
            labels.push_back(list->item(i)->text());
        }
        QVERIFY(labels.contains(QStringLiteral("Today")));
        QVERIFY(labels.contains(QStringLiteral("Past 2 weeks")));
        QVERIFY(labels.contains(QStringLiteral("Older")));
        QVERIFY(labels.contains(QStringLiteral("今天会话")));
        QVERIFY(!labels.contains(QStringLiteral("已归档会话")));

        // Toggle Search filter
        auto* searchEdit = rail->findChild<QLineEdit*>(QStringLiteral("AiSessionSearchInput"));
        QVERIFY(searchEdit != nullptr);
        searchEdit->setText(QStringLiteral("五天前"));
        QCoreApplication::processEvents();
        QStringList filtered;
        for (int i = 0; i < list->count(); ++i) {
            filtered.push_back(list->item(i)->text());
        }
        QVERIFY(filtered.contains(QStringLiteral("五天前会话")));
        QVERIFY(!filtered.contains(QStringLiteral("今天会话")));
        searchEdit->clear();

        // Toggle Archive view
        const auto railBtns = rail->findChildren<QToolButton*>(QStringLiteral("AiRailActionBtn"));
        QToolButton* archiveBtn = nullptr;
        for (QToolButton* btn : railBtns) {
            if (btn->text().contains(QStringLiteral("Archive"))) {
                archiveBtn = btn;
                break;
            }
        }
        QVERIFY(archiveBtn != nullptr);
        archiveBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(rail->showingArchived());
        QStringList archLabels;
        for (int i = 0; i < list->count(); ++i) {
            archLabels.push_back(list->item(i)->text());
        }
        QVERIFY(archLabels.contains(QStringLiteral("Archived")));
        QVERIFY(archLabels.contains(QStringLiteral("已归档会话")));
        QVERIFY(!archLabels.contains(QStringLiteral("今天会话")));

        // Approval combo updates AiConfig::autoApply deterministically regardless of saved user config
        QSignalSpy cfgSpy(&window, &miniobsidian::MainWindow::aiConfigChanged);
        const int nextIndex = (approval->currentIndex() == 0) ? 1 : 0;
        const bool expectedAutoApply = (nextIndex == 1);
        approval->setCurrentIndex(nextIndex);
        QCoreApplication::processEvents();
        QCOMPARE(cfgSpy.count(), 1);
        const auto cfgArg = cfgSpy.at(0).at(0).value<miniobsidian::AiConfig>();
        QCOMPARE(cfgArg.autoApply, expectedAutoApply);

        // Archive toggle round-trips via AppController and persists to claudian_sessions.json
        class StubReply final : public miniobsidian::IAiBackend {
        public:
            miniobsidian::AiBackendType backendType() const override { return miniobsidian::AiBackendType::HttpApi; }
            void sendRequest(const miniobsidian::AiRequest&, const miniobsidian::AiConfig&) override {
                emit chunkReceived(QStringLiteral("回复内容"));
                emit statusChanged(QStringLiteral("完成"));
                emit finished(QStringLiteral("回复内容"));
            }
            void cancel() override {}
        };
        controller.setAiBackend(std::make_unique<StubReply>());
        emit window.aiNewConversationRequested();
        QCoreApplication::processEvents();
        emit window.aiSendRequested(QStringLiteral("归档测试"), false);
        QCoreApplication::processEvents();

        QString activeId;
        for (int i = 0; i < list->count(); ++i) {
            const QString id = list->item(i)->data(Qt::UserRole).toString();
            if (!id.isEmpty()) {
                activeId = id;
                break;
            }
        }
        // Switch back from Archive view to find active session id
        archiveBtn->click();
        QCoreApplication::processEvents();
        for (int i = 0; i < list->count(); ++i) {
            const QString id = list->item(i)->data(Qt::UserRole).toString();
            if (!id.isEmpty() && list->item(i)->text() == QStringLiteral("归档测试")) {
                activeId = id;
                break;
            }
        }
        QVERIFY(!activeId.isEmpty());
        emit window.aiToggleArchiveConversationRequested(activeId);
        QCoreApplication::processEvents();

        QFile sf(vault + QStringLiteral("/.miniobsidian/claudian_sessions.json"));
        QVERIFY(sf.open(QIODevice::ReadOnly));
        const QJsonDocument sdoc = QJsonDocument::fromJson(sf.readAll());
        const QJsonArray sarr = sdoc.object().value(QStringLiteral("sessions")).toArray();
        bool foundArchived = false;
        for (const QJsonValue& v : sarr) {
            if (v.toObject().value(QStringLiteral("id")).toString() == activeId) {
                foundArchived = v.toObject().value(QStringLiteral("archived")).toBool(false);
            }
        }
        QVERIFY(foundArchived);

        if (prevEnv.isEmpty()) {
            qunsetenv("MINIOBSIDIAN_FORCE_SESSION_STORE");
        } else {
            qputenv("MINIOBSIDIAN_FORCE_SESSION_STORE", prevEnv);
        }
    }

    void testPhaseDPropertySearchAndBaseView()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();

        auto writeVaultFile = [&](const QString& relPath, const QByteArray& bytes) {
            const QString abs = vault + QLatin1Char('/') + relPath;
            QVERIFY(QDir().mkpath(QFileInfo(abs).absolutePath()));
            QFile f(abs);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(bytes);
        };

        writeVaultFile(QStringLiteral("高分笔记.md"),
                       QByteArray("---\n状态: 进行中\n评分: 5\n---\n\n# 高分笔记\n内容正文\n"));
        writeVaultFile(QStringLiteral("低分笔记.md"),
                       QByteArray("---\n状态: 进行中\n评分: 2\n---\n\n# 低分笔记\n内容正文\n"));
        writeVaultFile(QStringLiteral("归档笔记.md"),
                       QByteArray("---\n状态: 归档\n评分: 5\n---\n\n# 归档笔记\n内容正文\n"));
        writeVaultFile(QStringLiteral("汇总.base"),
                       QByteArray("views:\n"
                                  "  - type: table\n"
                                  "    name: 全部\n"
                                  "    rowHeight: medium\n"
                                  "    columnSize:\n"
                                  "      file.name: 175\n"
                                  "      状态: 110\n"
                                  "    order:\n"
                                  "      - file.name\n"
                                  "      - 状态\n"
                                  "      - 评分\n"
                                  "    sort:\n"
                                  "      - property: file.name\n"
                                  "        direction: ASC\n"));

        miniobsidian::MainWindow window;
        auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);
        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        // 1. SearchPropButton menu exposes indexed property keys and syntax templates
        auto* propBtn = window.findChild<QToolButton*>(QStringLiteral("SearchPropButton"));
        auto* searchEdit = window.findChild<QLineEdit*>(QStringLiteral("SearchInput"));
        auto* searchTree = window.findChild<QTreeWidget*>(QStringLiteral("SearchTree"));
        QVERIFY(propBtn != nullptr);
        QVERIFY(searchEdit != nullptr);
        QVERIFY(searchTree != nullptr);
        QVERIFY(propBtn->menu() != nullptr);

        QStringList menuLabels;
        QAction* ratingAction = nullptr;
        for (QAction* act : propBtn->menu()->actions()) {
            menuLabels << act->text();
            if (act->text().startsWith(QStringLiteral("[评分:]"))) {
                ratingAction = act;
            }
        }
        QVERIFY(ratingAction != nullptr);
        QVERIFY(menuLabels.contains(QStringLiteral("排除条件 -[属性:排除值]")));

        ratingAction->trigger();
        QCoreApplication::processEvents();
        QCOMPARE(searchEdit->text(), QStringLiteral("[评分:]"));

        // 2. End-to-end property comparison & exclusion search via AppController
        emit window.searchRequested(QStringLiteral("[评分:>=4] -[状态:归档]"), QString());
        QCoreApplication::processEvents();
        QCOMPARE(searchTree->topLevelItemCount(), 1);
        QCOMPARE(searchTree->topLevelItem(0)->data(0, Qt::UserRole).toString(),
                 QStringLiteral("高分笔记.md"));

        // 3. BaseViewWidget applies columnWidths, rowHeight (medium=38) and column filter
        emit window.baseTableRequested(QStringLiteral("汇总.base"), QStringLiteral("全部"));
        QCoreApplication::processEvents();

        auto* baseView = window.findChild<miniobsidian::BaseViewWidget*>(QStringLiteral("BaseTableTab"));
        QVERIFY(baseView != nullptr);
        auto* baseTable = baseView->findChild<QTableWidget*>(QStringLiteral("BaseTableWidget"));
        auto* colCombo = baseView->findChild<QComboBox*>(QStringLiteral("BaseColumnFilterCombo"));
        auto* filterEdit = baseView->findChild<QLineEdit*>(QStringLiteral("BaseFilterEdit"));
        QVERIFY(baseTable != nullptr);
        QVERIFY(colCombo != nullptr);
        QVERIFY(filterEdit != nullptr);

        QCOMPARE(baseTable->rowCount(), 3);
        QCOMPARE(baseTable->columnWidth(0), 175);
        QCOMPARE(baseTable->columnWidth(1), 110);
        QCOMPARE(baseTable->rowHeight(0), 38);

        // Selecting column "状态" and typing "归档" narrows table to only 归档笔记
        const int stateColIdx = colCombo->findText(QStringLiteral("状态"));
        QVERIFY(stateColIdx > 0);
        colCombo->setCurrentIndex(stateColIdx);
        filterEdit->setText(QStringLiteral("归档"));
        QCoreApplication::processEvents();
        QCOMPARE(baseTable->rowCount(), 1);
        QCOMPARE(baseTable->item(0, 0)->text(), QStringLiteral("归档笔记"));

        // Typing "5" while locked to "状态" matches 0 rows (评分=5 is not in 状态)
        filterEdit->setText(QStringLiteral("5"));
        QCoreApplication::processEvents();
        QCOMPARE(baseTable->rowCount(), 0);
    }

    void testPhaseELiveBaseRefreshAgentToolsAndBookmarks()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();

        auto writeVaultFile = [&](const QString& relPath, const QByteArray& bytes) {
            const QString abs = vault + QLatin1Char('/') + relPath;
            QVERIFY(QDir().mkpath(QFileInfo(abs).absolutePath()));
            QFile f(abs);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(bytes);
        };

        writeVaultFile(QStringLiteral("A.md"),
                       QByteArray("---\n状态: 进行中\n评分: 2\n---\n\n# A\n"));
        writeVaultFile(QStringLiteral("B.md"),
                       QByteArray("---\n状态: 完成\n评分: 5\n---\n\n# B\n"));
        writeVaultFile(QStringLiteral("任务.base"),
                       QByteArray("views:\n"
                                  "  - type: table\n"
                                  "    name: 总览\n"
                                  "    order:\n"
                                  "      - file.name\n"
                                  "      - 状态\n"
                                  "      - 评分\n"
                                  "    sort:\n"
                                  "      - property: file.name\n"
                                  "        direction: ASC\n"));
        writeVaultFile(QStringLiteral(".obsidian/bookmarks.json"),
                       QByteArray("{\"items\":[{\"type\":\"file\",\"path\":\"任务.base\"}]}"));

        miniobsidian::MainWindow window;
        auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);
        controller.setSaveDebounceMs(0);
        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        // 1. Claudian data tools: list_properties & query_base
        const QString keyStatsJson = controller.executeAiToolCall(
            QStringLiteral("list_properties"), QJsonObject(), nullptr);
        const QJsonArray keyStatsArr = QJsonDocument::fromJson(keyStatsJson.toUtf8()).array();
        bool foundRatingKey = false;
        for (const QJsonValue& v : keyStatsArr) {
            if (v.toObject().value(QStringLiteral("key")).toString() == QStringLiteral("评分")) {
                QCOMPARE(v.toObject().value(QStringLiteral("count")).toInt(), 2);
                foundRatingKey = true;
            }
        }
        QVERIFY(foundRatingKey);

        const QString valsJson = controller.executeAiToolCall(
            QStringLiteral("list_properties"),
            QJsonObject{{QStringLiteral("key"), QStringLiteral("状态")}}, nullptr);
        const QJsonArray valsArr =
            QJsonDocument::fromJson(valsJson.toUtf8()).object().value(QStringLiteral("values")).toArray();
        QVERIFY(valsArr.contains(QStringLiteral("进行中")));
        QVERIFY(valsArr.contains(QStringLiteral("完成")));

        const QString baseJson = controller.executeAiToolCall(
            QStringLiteral("query_base"),
            QJsonObject{{QStringLiteral("baseRelPath"), QStringLiteral("任务.base")}}, nullptr);
        const QJsonObject baseObj = QJsonDocument::fromJson(baseJson.toUtf8()).object();
        QCOMPARE(baseObj.value(QStringLiteral("totalRows")).toInt(), 2);
        QVERIFY(baseObj.value(QStringLiteral("columns")).toArray().contains(QStringLiteral("评分")));
        QCOMPARE(baseObj.value(QStringLiteral("rows")).toArray().first().toObject().value(QStringLiteral("path")).toString(),
                 QStringLiteral("A.md"));

        const QString badBaseJson = controller.executeAiToolCall(
            QStringLiteral("query_base"),
            QJsonObject{{QStringLiteral("baseRelPath"), QStringLiteral("../escape.base")}}, nullptr);
        QVERIFY(QJsonDocument::fromJson(badBaseJson.toUtf8()).object().contains(QStringLiteral("error")));

        // 2. Bookmark click opens .base view via baseTableRequested
        QTreeWidget* bookmarkTree = nullptr;
        QTreeWidgetItem* baseBookmarkItem = nullptr;
        for (QTreeWidget* tree : window.findChildren<QTreeWidget*>()) {
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                QTreeWidgetItem* it = tree->topLevelItem(i);
                if (it && it->data(0, Qt::UserRole).toString() == QStringLiteral("任务.base")
                    && it->text(0).contains(QStringLiteral("🔖"))) {
                    bookmarkTree = tree;
                    baseBookmarkItem = it;
                    break;
                }
            }
            if (baseBookmarkItem) {
                break;
            }
        }
        QVERIFY(bookmarkTree != nullptr);
        QVERIFY(baseBookmarkItem != nullptr);
        emit bookmarkTree->itemClicked(baseBookmarkItem, 0);
        QCoreApplication::processEvents();

        auto* baseView = window.findChild<miniobsidian::BaseViewWidget*>(QStringLiteral("BaseTableTab"));
        QVERIFY(baseView != nullptr);
        QCOMPARE(baseView->basePath(), QStringLiteral("任务.base"));
        auto* baseTable = baseView->findChild<QTableWidget*>(QStringLiteral("BaseTableWidget"));
        QVERIFY(baseTable != nullptr);
        QCOMPARE(baseTable->rowCount(), 2);

        // 3. Preserve cards mode + focus while live-refreshing .base on note save
        auto* cardsBtn = baseView->findChild<QToolButton*>(QStringLiteral("BaseCardsModeBtn"));
        QVERIFY(cardsBtn != nullptr);
        cardsBtn->click();
        QCoreApplication::processEvents();
        QVERIFY(baseView->isCardsMode());

        emit window.noteSelected(QStringLiteral("A.md"));
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeRelPath(), QStringLiteral("A.md"));

        emit window.noteSaveRequested(
            QStringLiteral("A.md"),
            QStringLiteral("---\n状态: 已完成\n评分: 5\n---\n\n# A\n"));
        controller.flushPendingSaves();
        QCoreApplication::processEvents();

        QCOMPARE(controller.activeRelPath(), QStringLiteral("A.md"));
        QVERIFY(baseView->isCardsMode());
        QCOMPARE(baseTable->rowCount(), 2);
        QCOMPARE(baseTable->item(0, 0)->text(), QStringLiteral("A"));
        QCOMPARE(baseTable->item(0, 1)->text(), QStringLiteral("已完成"));
        QCOMPARE(baseTable->item(0, 2)->text(), QStringLiteral("5"));

        // 4. Filtered Markdown table copy
        auto* filterEdit = baseView->findChild<QLineEdit*>(QStringLiteral("BaseFilterEdit"));
        auto* copyMdBtn = baseView->findChild<QToolButton*>(QStringLiteral("BaseCopyMdBtn"));
        QVERIFY(filterEdit != nullptr);
        QVERIFY(copyMdBtn != nullptr);
        filterEdit->setText(QStringLiteral("已完成"));
        QCoreApplication::processEvents();
        copyMdBtn->click();
        QCoreApplication::processEvents();

        const QString copied = QApplication::clipboard()->text();
        QVERIFY(copied.contains(QStringLiteral("| A | 已完成 | 5 |")));
        QVERIFY(!copied.contains(QStringLiteral("| B |")));
    }

    void testPhaseFInlineEmbedInvalidationAiJumpChipAndCalendarTooltips()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();

        auto writeVaultFile = [&](const QString& relPath, const QByteArray& bytes) {
            const QString abs = vault + QLatin1Char('/') + relPath;
            QVERIFY(QDir().mkpath(QFileInfo(abs).absolutePath()));
            QFile f(abs);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(bytes);
        };

        writeVaultFile(QStringLiteral("04. 日记周记/01. 日记/2026-12-19.md"),
                       QByteArray("---\njournal: 日记\njournal-date: 2026-12-19\n---\n\n# 2026-12-19\n"));
        writeVaultFile(QStringLiteral("目标.base"),
                       QByteArray("views:\n  - type: table\n    name: 全部\n    order:\n      - file.name\n"));

        miniobsidian::MainWindow window;
        auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);
        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        // 1. Journal calendar day tooltips
        auto* cal = window.findChild<miniobsidian::JournalCalendarWidget*>();
        QVERIFY(cal != nullptr);
        cal->setSelectedDate(QDate(2026, 12, 19));
        QCoreApplication::processEvents();

        bool foundDay19 = false;
        bool foundDay20 = false;
        for (auto* btn : cal->findChildren<QToolButton*>()) {
            const QString tip = btn->toolTip();
            if (tip.contains(QStringLiteral("2026-12-19")) && tip.contains(QStringLiteral("已有日记，点击打开"))) {
                foundDay19 = true;
            } else if (tip.contains(QStringLiteral("2026-12-20")) && tip.contains(QStringLiteral("点击创建日记"))) {
                foundDay20 = true;
            }
        }
        QVERIFY(foundDay19);
        QVERIFY(foundDay20);

        // 2. Claudian applied-file quick-jump chip
        miniobsidian::AiFileAction act;
        act.type = miniobsidian::AiActionType::CreateNote;
        act.targetRelPath = QStringLiteral("AI新建.md");
        act.content = QStringLiteral("# AI新建\n正文\n![[目标.base]]\n");
        act.description = QStringLiteral("创建测试");
        emit window.aiActionApplyRequested(act);
        QCoreApplication::processEvents();

        QToolButton* jumpChip = nullptr;
        for (auto* btn : window.findChildren<QToolButton*>(QStringLiteral("AiAppliedFileChip"))) {
            if (btn->property("targetRelPath").toString() == QStringLiteral("AI新建.md")) {
                jumpChip = btn;
                break;
            }
        }
        QVERIFY(jumpChip != nullptr);
        jumpChip->click();
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeRelPath(), QStringLiteral("AI新建.md"));

        // 3. Inline .base embed invalidation across open NoteTabs runs cleanly
        window.invalidateOpenNoteEmbeds(QStringLiteral(".base"));
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeRelPath(), QStringLiteral("AI新建.md"));
    }

    void testPhaseGGraphResetColorQueryAndStatusSync()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vault = dir.path();

        auto writeVaultFile = [&](const QString& relPath, const QByteArray& bytes) {
            const QString abs = vault + QLatin1Char('/') + relPath;
            QVERIFY(QDir().mkpath(QFileInfo(abs).absolutePath()));
            QFile f(abs);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(bytes);
        };

        writeVaultFile(QStringLiteral("docs/指南.md"),
                       QByteArray("# 指南\n#核心\n正文词一 词二 词三\n"));
        writeVaultFile(QStringLiteral(".obsidian/graph.json"),
                       QByteArray("{\"showTags\":true,\"repelStrength\":2.2,"
                                  "\"colorGroups\":[{\"query\":\"tag:#核心\",\"color\":{\"rgb\":16711680}},"
                                  "{\"query\":\"path:\\\"docs/\\\"\",\"color\":{\"rgb\":255}}]}"));

        miniobsidian::MainWindow window;
        auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
        auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
        miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);
        emit window.openVaultRequested(vault);
        QCoreApplication::processEvents();

        auto* syncLabel = window.findChild<QLabel*>(QStringLiteral("StatusSyncLabel"));
        auto* statusLabel = window.findChild<QLabel*>(QStringLiteral("StatusLabel"));
        QVERIFY(syncLabel != nullptr);
        QVERIFY(statusLabel != nullptr);
        QVERIFY(syncLabel->text().startsWith(QStringLiteral("已同步 · ")));

        emit window.noteSelected(QStringLiteral("docs/指南.md"));
        QCoreApplication::processEvents();
        QVERIFY(statusLabel->toolTip().contains(QStringLiteral("分钟阅读")));

        miniobsidian::GraphView graphView;
        graphView.setVaultRoot(vault);
        QCOMPARE(graphView.options().colorGroups.size(), 2);
        QVERIFY(graphView.options().showTags);
        QVERIFY(graphView.options().repelStrength > 1.5);

        miniobsidian::GraphData gData;
        miniobsidian::GraphNode nDoc;
        nDoc.id = QStringLiteral("docs/指南.md");
        nDoc.title = QStringLiteral("指南");
        nDoc.relPath = QStringLiteral("docs/指南.md");
        nDoc.primaryTag = QStringLiteral("核心");
        nDoc.tags = {QStringLiteral("核心")};
        gData.nodes.append(nDoc);
        graphView.setGraphData(gData);

        auto* resetBtn = graphView.findChild<QToolButton*>(QStringLiteral("GraphResetButton"));
        QVERIFY(resetBtn != nullptr);
        resetBtn->click();
        QCoreApplication::processEvents();

        QVERIFY(!graphView.options().showTags);
        QVERIFY(graphView.options().colorGroups.isEmpty());
        QVERIFY(qAbs(graphView.options().repelStrength - 1.0) < 0.01);
    }
};

QTEST_MAIN(TestSmoke)
#include "test_smoke.moc"
