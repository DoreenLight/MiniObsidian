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

    void ancestorsGitAndTagOnly()
    {
        write(".git/HEAD.md", "ignore");
        write("课程/.git/notes/a.md", "ignore");
        ParsedNote p;
        p.tags = {"算法", "课程"};
        p.summary = "有序数组";
        QVERIFY(repo.createNote("课程/算法/二分查找.md", "有序数组", p));
        QVERIFY(repo.createNote("课程/数学.md", "", {}));
        QVERIFY(repo.createNote("首页.md", "", {}));
        QVERIFY(repo.scanDiskChanges().isEmpty());
        const auto counts = repo.folderNoteCounts();
        QCOMPARE(counts.value("课程/算法"), 1);
        QCOMPARE(counts.value("课程"), 2);
        QCOMPARE(counts.value(""), 3);
        const auto hits = repo.searchNotes("  ", "算法");
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().relPath, "课程/算法/二分查找.md");
        QCOMPARE(hits.first().title, "二分查找");
        QCOMPARE(hits.first().snippet, p.summary);
        QCOMPARE(hits.first().tags, p.tags);
        QVERIFY(repo.searchNotes("", "算").isEmpty());
        QVERIFY(repo.searchNotes("").isEmpty());
    }

    void renameReferences()
    {
        const QString a = "甲/旧标题.md";
        const QString b = "乙/旧标题.md";
        QVERIFY(repo.createNote(a, "内容", {}));
        QVERIFY(repo.createNote(b, "同名", {}));
        ParsedNote source;
        source.tags = {"保留"};
        source.outgoingLinks = {{"", "旧标题", "", ""}, {"", "旧标题", "", "别名"},
                                {"", "甲/旧标题", "", "路径"}, {"", "乙/旧标题", "", ""}};
        const QString protectedText = "\r\n`[[旧标题]]` ``[[旧标题]]``\r\n"
                                      "```cpp\r\n[[旧标题]]\r\n```\r\n"
                                      "~~~~\r\n[[甲/旧标题]]\r\n~~~~\r\n";
        const QString header = "---\r\ntitle: '[[旧标题]]'\r\n---\r\n";
        const QString body = "[[旧标题]] [[旧标题|别名]] [[甲/旧标题#段|路径]] [[乙/旧标题]]";
        const QString expected = "[[新标题]] [[新标题|别名]] [[新标题#段|路径]] [[乙/旧标题]]";
        QVERIFY(repo.createNote("甲/引用.md", header + body + protectedText, source));
        ParsedNote other;
        other.outgoingLinks = {{"", "旧标题", "", ""}, {"", "甲/旧标题", "", ""}};
        QVERIFY(repo.createNote("乙/引用.md", "[[旧标题]] [[甲/旧标题]]", other));
        const QString dst = "丙/新标题.md";
        QVERIFY(repo.renameNote(a, dst, {}));
        const auto doc = repo.readNote("甲/引用.md");
        QVERIFY(doc);
        QCOMPARE(doc->content, header + expected + protectedText);
        QCOMPARE(doc->meta.tags, source.tags);
        QCOMPARE(repo.readNote("乙/引用.md")->content, "[[旧标题]] [[新标题]]");
        QCOMPARE(repo.getBacklinks(dst).size(), 4);
        QCOMPARE(repo.getBacklinks(b).size(), 2);
        QCOMPARE(repo.getOutgoingLinks("甲/引用.md").value(1).alias, "别名");
        QCOMPARE(repo.getOutgoingLinks("甲/引用.md").value(1).targetTitle, "新标题");
        QCOMPARE(repo.searchNotes("[[新标题").size(), 2);
        QVERIFY(repo.scanDiskChanges().isEmpty());
    }

    void renameToAmbiguousTitle()
    {
        QVERIFY(repo.createNote("旧.md", "", {}));
        QVERIFY(repo.createNote("本地/新.md", "", {}));
        ParsedNote parsed;
        parsed.outgoingLinks = {{"", "旧", "", "跳转"}};
        QVERIFY(repo.createNote("本地/入口.md", "[[旧|跳转]]", parsed));
        QVERIFY(repo.renameNote("旧.md", "远端/新.md", {}));
        QCOMPARE(repo.readNote("本地/入口.md")->content, "[[远端/新|跳转]]");
        QCOMPARE(repo.getBacklinks("远端/新.md").size(), 1);
    }

    void renameTags()
    {
        ParsedNote p;
        p.tags = {"旧标签", "其他"};
        p.outgoingLinks = {{"", "目标", "", ""}};
        const QString code = "`#旧标签`\n```md\n#旧标签\n```\n~~~\n#旧标签\n~~~\n";
        const QString suffix = " #旧标签子 #旧标签/子 ##旧标签 abc#旧标签\n"
                               "# 旧标签\n[[目标]]\n" + code;
        const QString yaml = "---\ntags: [旧标签, '其他'] # 旧标签\ntitle: 旧标签\n---\n";
        QVERIFY(repo.createNote("a.md", yaml + "#旧标签" + suffix, p));
        p.tags << "新标签";
        p.outgoingLinks.clear();
        QVERIFY(repo.createNote("b.md", "---\r\ntags:\r\n  - \"旧标签\"\r\n  - 新标签\r\n"
                                       "other:\r\n  - 旧标签\r\n---\r\n正文", p));
        QVERIFY(repo.createNote("c.md", code, {}));
        QCOMPARE(repo.renameTagAcrossVault("#旧标签", "#新标签"), 2);
        QCOMPARE(repo.readNote("a.md")->content,
                 "---\ntags: [新标签, '其他'] # 旧标签\ntitle: 旧标签\n---\n#新标签" + suffix);
        QCOMPARE(repo.readNote("b.md")->content, "---\r\ntags:\r\n  - \"新标签\"\r\n  - 新标签\r\n"
                                                "other:\r\n  - 旧标签\r\n---\r\n正文");
        QCOMPARE(repo.readNote("c.md")->content, code);
        QVERIFY(repo.getNotesByTag("旧标签").isEmpty());
        QCOMPARE(repo.searchNotes("", "新标签").size(), 2);
        QCOMPARE(repo.searchNotes("#新标签").size(), 1);
        QCOMPARE(repo.getOutgoingLinks("a.md").size(), 1);
        QVERIFY(repo.scanDiskChanges().isEmpty());
        QCOMPARE(repo.renameTagAcrossVault("新标签", "新标签"), 0);
        QCOMPARE(repo.renameTagAcrossVault("新标签", "#"), 0);
    }

    void batchFailureRestoresDiskAndIndex()
    {
        ParsedNote p;
        p.tags = {"原始"};
        p.outgoingLinks = {{"", "旧", "", ""}};
        QVERIFY(repo.createNote("旧.md", "target", {}));
        for (QString path : {"a.md", "b.md"})
            QVERIFY(repo.createNote(path, "[[旧]] #原始", p));
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "batch-test");
            db.setDatabaseName(vault->filePath(".miniobsidian/index.db"));
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TRIGGER reject_second BEFORE INSERT ON tags "
                           "WHEN NEW.path='b.md' BEGIN SELECT RAISE(ABORT,'test failure'); END"));
        }
        QSqlDatabase::removeDatabase("batch-test");
        QString error;
        QCOMPARE(repo.renameTagAcrossVault("原始", "更新", &error), 0);
        QVERIFY(!error.isEmpty());
        QCOMPARE(repo.getNotesByTag("原始").size(), 2);
        QVERIFY(!repo.renameNote("旧.md", "新.md", {}, &error));
        QVERIFY(repo.readNote("旧.md"));
        QVERIFY(!repo.readNote("新.md"));
        QCOMPARE(repo.getBacklinks("旧.md").size(), 2);
        for (QString path : {"a.md", "b.md"})
            QCOMPARE(repo.readNote(path)->content, "[[旧]] #原始");
    }

    void externalEditRequiresSync()
    {
        ParsedNote p;
        p.tags = {"old"};
        p.outgoingLinks = {{"", "target", "", ""}};
        QVERIFY(repo.createNote("target.md", "", {}));
        QVERIFY(repo.createNote("source.md", "[[target]] #old", p));
        const QByteArray changed = "[[target]] #old #external";
        write("source.md", changed);
        QString error;
        QCOMPARE(repo.renameTagAcrossVault("old", "next", &error), 0);
        QVERIFY(error.contains("source.md"));
        QVERIFY(!repo.renameNote("target.md", "moved.md", {}, &error));
        QVERIFY(repo.readNote("target.md"));
        QCOMPARE(repo.readNote("source.md")->content.toUtf8(), changed);
        QCOMPARE(repo.getBacklinks("target.md").size(), 1);
    }

    void renamePreservesMarkdownBytes_data()
    {
        QTest::addColumn<QByteArray>("newline");
        QTest::addColumn<QByteArray>("prefix");
        QTest::newRow("LF") << QByteArray("\n") << QByteArray();
        QTest::newRow("CRLF-BOM") << QByteArray("\r\n") << QByteArray::fromHex("efbbbf");
    }

    void renamePreservesMarkdownBytes()
    {
        QFETCH(QByteArray, newline);
        QFETCH(QByteArray, prefix);
        const QString source = "课程/入口.md";
        const QString target = "课程/复习清单.md";
        const QString renamed = "课程/复习计划.md";
        const auto original = QStringLiteral("---\ntags: [日记]\n---\n## 今日目标\n"
                                             "- [ ] [[复习清单|任务]]\n## 回顾\n"
                                             "`[[复习清单]]`\n#日记");
        auto bytes = [&](QString text) {
            return prefix + text.replace("\n", QString::fromLatin1(newline)).toUtf8();
        };
        write(source, bytes(original));
        QVERIFY(repo.createNote(target, "任务", {}));
        ParsedNote p;
        p.tags = {"日记"};
        p.outgoingLinks = {{"", "复习清单", "", "任务"}};
        auto doc = repo.readNote(source);
        QVERIFY(doc);
        QVERIFY(repo.upsertNoteIndex(*doc, p));
        QVERIFY(repo.renameNote(target, renamed, {}));

        QFile file(vault->filePath(source));
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto expected = original;
        expected.replace("[[复习清单|任务]]", "[[复习计划|任务]]");
        QCOMPARE(file.readAll(), bytes(expected));
        QCOMPARE(repo.getBacklinks(renamed).size(), 1);
        QCOMPARE(repo.getBacklinks(renamed).first().alias, "任务");
        QCOMPARE(repo.searchNotes("复习计划", "日记").size(), 1);
        QVERIFY(repo.searchNotes("复习清单|任务").isEmpty());
        QVERIFY(repo.scanDiskChanges().isEmpty());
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
