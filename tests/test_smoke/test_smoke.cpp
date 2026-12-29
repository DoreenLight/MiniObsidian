#include "app/AiConfigStore.h"
#include "app/AppController.h"
#include "app/HttpApiAiBackend.h"
#include "app/LocalCliAiBackend.h"
#include "contracts/IAiBackend.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/MainWindow.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSettings>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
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

private:
    QString m_root;
    bool m_open = false;
    QHash<QString, DiskEntry> m_diskNotes;
    QHash<QString, miniobsidian::NoteDocument> m_indexed;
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
};

QTEST_MAIN(TestSmoke)
#include "test_smoke.moc"
