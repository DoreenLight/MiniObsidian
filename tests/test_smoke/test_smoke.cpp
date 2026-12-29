#include "app/AppController.h"
#include "contracts/IAiBackend.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/MainWindow.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFileInfo>
#include <QHash>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTest>
#include <memory>

namespace {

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
};

QTEST_MAIN(TestSmoke)
#include "test_smoke.moc"
