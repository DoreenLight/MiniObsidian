#include "data/SqliteNoteRepository.h"

#include <QFile>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <memory>

using namespace miniobsidian;

class TestData : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> vault;
    SqliteNoteRepository repo;

    void write(const QString& path, const QByteArray& bytes)
    {
        QFile file(vault->filePath(path));
        QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }

private slots:
    void init()
    {
        vault = std::make_unique<QTemporaryDir>();
        QVERIFY(vault->isValid());
        QVERIFY(!repo.isOpen());
        QVERIFY(repo.listAllNotes().isEmpty());
        QString error;
        QVERIFY2(repo.openVault(vault->path(), &error), qPrintable(error));
    }

    void cleanup()
    {
        repo.closeVault();
        vault.reset();
    }

    void diskSync()
    {
        const QString path = "课程/算法/索引.md";
        write(path, "before");
        write("_templates/日记.md", "template");
        write(".miniobsidian/internal.md", "hidden");
        write("课程/_templates/skip.md", "hidden");
        write("readme.txt", "text");
        QCOMPARE(repo.listTemplates(), QStringList{"_templates/日记.md"});
        QCOMPARE(repo.readTemplate(repo.listTemplates().first()).value_or(""), "template");
        QVERIFY(!repo.readTemplate(path));
        auto changes = repo.scanDiskChanges();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().relPath, path);
        QVERIFY(!changes.first().deleted);
        auto doc = repo.readNote(path);
        QVERIFY(doc);
        QCOMPARE(doc->meta.mtimeMs, changes.first().mtimeMs);
        QCOMPARE(doc->meta.folderPath, "课程/算法");
        QVERIFY(repo.upsertNoteIndex(*doc, {}));
        QVERIFY(repo.scanDiskChanges().isEmpty());

        write(path, "after");
        QFile file(vault->filePath(path));
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-60), QFileDevice::FileModificationTime));
        file.close();
        changes = repo.scanDiskChanges();
        QCOMPARE(changes.size(), 1);
        QVERIFY(!changes.first().deleted);
        doc = repo.readNote(path);
        QVERIFY(doc);
        QVERIFY(repo.upsertNoteIndex(*doc, {}));
        QVERIFY(repo.searchNotes("before").isEmpty());
        QCOMPARE(repo.searchNotes("after").size(), 1);
        QVERIFY(file.remove());
        changes = repo.scanDiskChanges();
        QCOMPARE(changes.size(), 1);
        QVERIFY(changes.first().deleted);
        QVERIFY(repo.removeNoteIndex(path));
        QVERIFY(repo.scanDiskChanges().isEmpty());
        QVERIFY(repo.searchNotes("after").isEmpty());
    }

    void linksAndCrud()
    {
        ParsedNote parsed;
        parsed.summary = "摘要";
        parsed.tags = {"图谱", "图谱"};
        parsed.outgoingLinks = {{"", "索引", "", "本地"}, {"", "甲/索引", "", ""}};
        const QString source = "乙/笔记.md";
        QVERIFY(repo.createNote(source, "[[索引|本地]] [[甲/索引]]", parsed));
        QCOMPARE(repo.getAllLinks().size(), 2);
        QVERIFY(!repo.getAllLinks().first().resolved);
        QVERIFY(repo.createNote("甲/索引.md", "", {}));
        QCOMPARE(repo.getBacklinks("甲/索引.md").size(), 2);
        QVERIFY(repo.createNote("乙/索引.md", "", {}));
        QCOMPARE(repo.resolveLinkTarget("[[索引]]", source), "乙/索引.md");
        QCOMPARE(repo.resolveLinkTarget("甲/索引.md", source), "甲/索引.md");
        QVERIFY(repo.resolveLinkTarget("丙/索引").isEmpty());
        QCOMPARE(repo.getOutgoingLinks(source).first().alias, "本地");
        QCOMPARE(repo.getBacklinks("乙/索引.md").size(), 1);
        QCOMPARE(repo.folderNoteCounts().value("乙"), 2);
        QCOMPARE(repo.listTagStats().size(), 1);
        QCOMPARE(repo.listTagStats().first().noteCount, 1);
        QCOMPARE(repo.getNotesByTag("图谱").value(0).summary, "摘要");
        QVERIFY(!repo.renameNote(source, "甲/索引.md", parsed));
        QVERIFY(repo.renameNote(source, "新/入口.md", parsed));
        QVERIFY(!repo.readNote(source));
        QCOMPARE(repo.getBacklinks("甲/索引.md").first().sourcePath, "新/入口.md");
        QCOMPARE(repo.readNote("甲/索引.md")->meta.backlinkCount, 1);
        QVERIFY(repo.deleteNote("甲/索引.md"));
        QCOMPARE(repo.getBacklinks("乙/索引.md").size(), 1);
        QVERIFY(!repo.getAllLinks().last().resolved);
        QVERIFY(repo.saveNote("新/入口.md", "已清空", {}));
        QVERIFY(repo.listTagStats().isEmpty());
        QVERIFY(repo.getAllLinks().isEmpty());
        QVERIFY(repo.scanDiskChanges().isEmpty());
    }

    void searchAndPersistence()
    {
        ParsedNote parsed;
        parsed.tags = {"开发"};
        const QString path = "C++ & Qt.md";
        const QString body = QString(200, 'x') + "中文全文检索 100%_ \"abc\"";
        QVERIFY(repo.createNote(path, body, parsed));
        QVERIFY(!repo.createNote(path, "overwritten", {}));
        QVERIFY(repo.createNote("其他.md", "中文全文检索", {}));
        repo.closeVault();
        QVERIFY(repo.openVault(vault->path()));
        QCOMPARE(repo.readNote(path)->content, body);
        for (QString term : {"检", "中文", "全文检", "中文全文检索"}) {
            QCOMPARE(repo.searchNotes(term).size(), 2);
            auto hits = repo.searchNotes(term, "开发");
            QCOMPARE(hits.size(), 1);
            QCOMPARE(hits.first().relPath, path);
            QVERIFY(hits.first().snippet.contains(term));
            QVERIFY(hits.first().snippet.size() < 120);
            QCOMPARE(hits.first().tags, parsed.tags);
        }
        for (QString literal : {"%", "_", "%_", "\"abc\"", "C++", "Qt"})
            QCOMPARE(repo.searchNotes(literal).size(), 1);
        QVERIFY(repo.searchNotes("   ").isEmpty());
        QVERIFY(repo.searchNotes("中文", "不存在").isEmpty());
        QVERIFY(repo.deleteNote(path));
        QVERIFY(repo.searchNotes("C++").isEmpty());
    }

    void rebuildCache()
    {
        QVERIFY(repo.createNote("目录/原文.md", "正文内容", {}));
        repo.closeVault();
        QVERIFY(QFile::remove(vault->filePath(".miniobsidian/index.db")));
        QVERIFY(repo.openVault(vault->path()));
        const auto changes = repo.scanDiskChanges();
        QCOMPARE(changes.size(), 1);
        const auto doc = repo.readNote(changes.first().relPath);
        QVERIFY(doc);
        QVERIFY(repo.upsertNoteIndex(*doc, {}));
        QCOMPARE(repo.searchNotes("正文内容").size(), 1);
        QVERIFY(repo.scanDiskChanges().isEmpty());
    }

    void rollback()
    {
        ParsedNote parsed;
        parsed.tags = {"原标签"};
        parsed.outgoingLinks = {{"", "目标", "", ""}};
        QVERIFY(repo.createNote("a.md", "原始正文", parsed));
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "failure-test");
            db.setDatabaseName(vault->filePath(".miniobsidian/index.db"));
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TRIGGER reject_tag BEFORE INSERT ON tags "
                           "BEGIN SELECT RAISE(ABORT,'test failure'); END"));
            QVERIFY(q.exec("SELECT target_path IS NULL FROM links"));
            QVERIFY(q.next());
            QVERIFY(q.value(0).toBool());
        }
        QSqlDatabase::removeDatabase("failure-test");
        auto doc = repo.readNote("a.md");
        QVERIFY(doc);
        doc->content = "错误正文";
        QString error;
        QVERIFY(!repo.upsertNoteIndex(*doc, parsed, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(repo.getAllLinks().size(), 1);
        QCOMPARE(repo.searchNotes("原始正文", "原标签").size(), 1);
        QVERIFY(repo.searchNotes("错误正文").isEmpty());
        QCOMPARE(repo.readNote("a.md")->content, "原始正文");
    }

    void invalidPaths()
    {
        for (QString path : {"../escape.md", "a/../b.md", "C:/bad.md", "/bad.md",
                             "a\\b.md", ".miniobsidian/a.md", "_templates/a.md", "bad.txt"}) {
            QVERIFY(!repo.createNote(path, "invalid", {}));
            QVERIFY(!repo.saveNote(path, "invalid", {}));
            QVERIFY(!repo.readNote(path));
        }
        repo.closeVault();
        QVERIFY(!repo.saveNote("closed.md", "", {}));
    }
};

QTEST_GUILESS_MAIN(TestData)
#include "test_data.moc"
