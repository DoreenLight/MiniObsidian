#include "data/BaseQueryEngine.h"
#include "data/SqliteNoteRepository.h"

#include <QElapsedTimer>
#include <QFile>
#include <algorithm>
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

    void migrateV1()
    {
        QVERIFY(repo.createNote("原文.md", "正文\r\n", {}));
        repo.closeVault();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "migration");
            db.setDatabaseName(vault->filePath(".miniobsidian/index.db"));
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("DROP TABLE links"));
            QVERIFY(q.exec("CREATE TABLE links(source TEXT,target TEXT,target_path TEXT,alias TEXT,key_title TEXT)"));
            QVERIFY(q.exec("DROP TABLE note_headings"));
            QVERIFY(q.exec("DROP TABLE note_aliases"));
            QVERIFY(q.exec("PRAGMA user_version=1"));
        }
        QSqlDatabase::removeDatabase("migration");
        QVERIFY(repo.openVault(vault->path()));
        QVERIFY(repo.listAllNotes().isEmpty());
        QCOMPARE(repo.scanDiskChanges().size(), 1);
        auto doc = repo.readNote("原文.md");
        QVERIFY(doc);
        QCOMPARE(doc->content, "正文\r\n");
        ParsedNote parsed;
        parsed.aliases = {"别名"};
        QVERIFY(repo.upsertNoteIndex(*doc, parsed));
        repo.closeVault();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "migration");
            db.setDatabaseName(vault->filePath(".miniobsidian/index.db"));
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("PRAGMA user_version") && q.next());
            QCOMPARE(q.value(0).toInt(), 3);
        }
        QSqlDatabase::removeDatabase("migration");
        QVERIFY(repo.openVault(vault->path()));
        QCOMPARE(repo.resolveLinkTarget("别名"), "原文.md");
        QVERIFY(repo.scanDiskChanges().isEmpty());
    }

    void aliasesAndContext()
    {
        ParsedNote ref;
        ref.outgoingLinks = {{"", "图论", "", "入口", false, "路径", 1, "[[图论#路径|入口]]"},
                             {"", "网络", "", "", false, "", 2, "[[网络]]"}};
        QVERIFY(repo.createNote("地图.md", "# 地图\n[[图论#路径|入口]]\n[[网络]]", ref));
        ParsedNote target;
        target.aliases = {"图论", "图论"};
        target.headings = {{5, "路径"}, {3, "概览"}};
        const QString path = "课程/网络.md";
        QVERIFY(repo.createNote(path, "---\naliases: [图论]\n---\n# 概览\n\n## 路径", target));
        QCOMPARE(repo.resolveLinkTarget("[[图论#路径|入口]]"), path);
        QCOMPARE(repo.readNote(path)->meta.backlinkCount, 1);
        QCOMPARE(repo.getNoteHeadings(path), (QVector<QPair<int, QString>>{{3, "概览"}, {5, "路径"}}));
        const auto back = repo.getBacklinks(path);
        QCOMPARE(back.size(), 2);
        QCOMPARE(back.first().anchor, "路径");
        QCOMPARE(back.first().lineNumber, 1);
        QCOMPARE(back.first().contextSnippet, "[[图论#路径|入口]]");
        QCOMPARE(repo.getOutgoingLinks("地图.md").last().lineNumber, 2);
        QVERIFY(repo.createNote("图论.md", "同名", {}));
        QCOMPARE(repo.getBacklinks(path).size(), 1);
        QVERIFY(repo.deleteNote("图论.md"));
        QCOMPARE(repo.getBacklinks(path).size(), 2);
        const QString renamed = "课程/新网络.md";
        QVERIFY(repo.renameNote(path, renamed, target));
        QCOMPARE(repo.resolveLinkTarget("图论"), renamed);
        const auto updated = repo.getBacklinks(renamed);
        QCOMPARE(updated.size(), 2);
        QCOMPARE(updated.first().contextSnippet, "[[图论#路径|入口]]");
        QCOMPARE(updated.last().contextSnippet, "[[新网络]]");
        QCOMPARE(repo.getNoteHeadings(renamed).size(), 2);
        QVERIFY(repo.saveNote(renamed, "新正文", {}));
        QVERIFY(repo.getNoteHeadings(renamed).isEmpty());
        QVERIFY(!repo.getOutgoingLinks("地图.md").first().resolved);
    }

    void mentions()
    {
        ParsedNote target;
        target.aliases = {"BFS"};
        QVERIFY(repo.createNote("广搜.md", "广搜 BFS", target));
        QVERIFY(repo.createNote("来源.md", "---\r\ntitle: BFS\r\n---\r\n"
                                "用广搜 [[广搜#层次|BFS]] `BFS` BFS2\r\n~~~cpp\r\nBFS\r\n~~~\r\n  BFS 广搜", {}));
        const auto matches = repo.findUnlinkedMentions("广搜.md");
        QCOMPARE(matches.size(), 3);
        QCOMPARE(matches.first().lineNumber, 3);
        QCOMPARE(matches.first().matchStart, 1);
        QCOMPARE(matches.at(1).lineNumber, 7);
        QCOMPARE(matches.at(1).matchedTerm, "BFS");
        QCOMPARE(matches.at(1).matchStart, 2);
        QCOMPARE(matches.at(1).matchLength, 3);
        QCOMPARE(repo.findUnlinkedMentions("广搜.md", 1).size(), 1);
        QVERIFY(repo.findUnlinkedMentions("广搜.md", 0).isEmpty());
    }

    void advancedSearch()
    {
        ParsedNote p;
        p.tags = {"开发", "复习"};
        const auto body = QString("导言\r\n  Qt SQL 中文\r\n") + QString("索引词 索引词\r\n").repeated(25);
        QVERIFY(repo.createNote("课_程/中文笔记.md", body, p));
        QVERIFY(repo.createNote("课A程/中文笔记.md", body + "草稿", p));
        QVERIFY(repo.createNote("其他.md", "Qt 和 SQL 中文 索引词", {}));
        SearchQuerySpec spec;
        spec.rawQuery = "\"Qt SQL\" 中文 索引词 -草稿 tag:#开发 tag:复习 path:课_程/ title:笔记";
        const auto hits = repo.searchNotesAdvanced(spec);
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().matches.size(), 20);
        QCOMPARE(hits.first().totalMatches, 52);
        const auto line = hits.first().matches.first();
        QCOMPARE(line.lineNumber, 1);
        QCOMPARE(line.column, 2);
        QCOMPARE(line.length, 6);
        QCOMPARE(line.lineText, "  Qt SQL 中文");
        spec.rawQuery = "\"qt sql\" -草稿";
        QCOMPARE(repo.searchNotesAdvanced(spec).size(), 1);
        spec.caseSensitive = true;
        QVERIFY(repo.searchNotesAdvanced(spec).isEmpty());
        spec = {};
        spec.includeTerms = {"Qt SQL", "索引词"};
        spec.excludeTerms = {"草稿"};
        spec.tagFilters = {"开发", "#复习"};
        QCOMPARE(repo.searchNotesAdvanced(spec).size(), 1);
        spec = {};
        spec.pathPrefix = "课_程/";
        QCOMPARE(repo.searchNotesAdvanced(spec).size(), 1);
        spec.tagFilters = {"开发", "不存在"};
        QVERIFY(repo.searchNotesAdvanced(spec).isEmpty());
    }

    void benchmarkVault()
    {
        auto title = [](int i) { return i ? QString("笔记%1").arg(i) : QString("检索"); };
        for (int i = 0; i < 500; ++i) {
            ParsedNote p;
            p.tags = {i % 2 ? "复习" : "课程"};
            QString body = QString("# %1\n检索 SQLite 课程资料\n").arg(title(i));
            if (i % 5 == 0)
                body += "全文索引\n";
            for (int j = 1; j <= 3; ++j) {
                const auto next = title((i + j) % 500);
                p.outgoingLinks.append(NoteLink{"", next, "", ""});
                body += "[[" + next + "]]\n";
            }
            QVERIFY(repo.createNote("课程/" + title(i) + ".md", body, p));
        }
        QCOMPARE(repo.getAllLinks().size(), 1500);
        QCOMPARE(repo.getBacklinks("课程/检索.md").size(), 3);
        auto measure = [&](const QString& query, int expected) {
            SearchQuerySpec spec;
            spec.rawQuery = query;
            QVector<qint64> times;
            for (int i = 0; i < 5; ++i) {
                QElapsedTimer timer;
                timer.start();
                const auto hits = repo.searchNotesAdvanced(spec);
                times << timer.nsecsElapsed();
                QCOMPARE(hits.size(), expected);
                QVERIFY(!hits.first().matches.isEmpty());
                if (query == "检索")
                    QCOMPARE(hits.first().title, "检索");
            }
            std::sort(times.begin(), times.end());
            qInfo() << "500 notes median ms" << query << times.at(2) / 1e6;
            QVERIFY(times.at(2) < 50000000);
        };
        measure("SQLite 全文索引", 100);
        measure("检索", 500);
        measure("SQLite tag:复习 path:课程/ title:笔记 -全文索引", 200);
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

    void ignoreObsidianAndTrashAndBulkIndex()
    {
        write(".obsidian/plugins/sample/README.md", "plugin readme");
        write(".trash/old-note.md", "deleted note");
        write("node_modules/pkg/doc.md", "node doc");
        QVERIFY(!repo.createNote(".obsidian/test.md", "bad", {}));
        QVERIFY(!repo.createNote(".trash/test.md", "bad", {}));

        QVERIFY(repo.beginBulkIndex());
        for (int i = 0; i < 12; ++i) {
            const QString rel = QStringLiteral("批量/N%1.md").arg(i);
            const QString next = QStringLiteral("N%1").arg((i + 1) % 12);
            const QString body = QStringLiteral("# N%1\n链接 [[%2]]\n").arg(i).arg(next);
            write(rel, body.toUtf8());
            NoteDocument doc;
            doc.meta.relPath = rel;
            doc.meta.title = QStringLiteral("N%1").arg(i);
            doc.meta.mtimeMs = repo.getDiskMtimeMs(rel);
            doc.content = body;
            ParsedNote parsed;
            parsed.title = doc.meta.title;
            parsed.outgoingLinks = {NoteLink{rel, next, QString(), QString(), false}};
            QVERIFY(repo.upsertNoteIndex(doc, parsed));
        }
        QVERIFY(repo.endBulkIndex());

        QVERIFY(repo.scanDiskChanges().isEmpty());
        QCOMPARE(repo.listAllNotes().size(), 12);
        QCOMPARE(repo.getBacklinks(QStringLiteral("批量/N0.md")).size(), 1);
        QCOMPARE(repo.searchNotes(QStringLiteral("链接")).size(), 12);
    }

    void obsidianTemplatesAndDailyTemplate()
    {
        write("资料库/模版/通用模版.md", "# {{title}}\n正文");
        write("资料库/模版/04. 日记模版.md", "# {{date}}\n今日计划");
        write("普通笔记.md", "普通内容");
        write(".obsidian/templates.json", "{\"folder\":\"资料库/模版\"}");
        write(".obsidian/daily-notes.json", "{\"folder\":\"日记\",\"template\":\"资料库/模版/04. 日记模版\"}");

        const QStringList templates = repo.listTemplates();
        QVERIFY(templates.contains(QStringLiteral("资料库/模版/通用模版.md")));
        QVERIFY(templates.contains(QStringLiteral("资料库/模版/04. 日记模版.md")));
        QCOMPARE(repo.readTemplate(QStringLiteral("资料库/模版/通用模版.md")).value_or(""),
                 QStringLiteral("# {{title}}\n正文"));
        QCOMPARE(repo.readTemplate(QStringLiteral("资料库/模版/04. 日记模版")).value_or(""),
                 QStringLiteral("# {{date}}\n今日计划"));
        QVERIFY(!repo.readTemplate(QStringLiteral("普通笔记.md")).has_value());
    }

    void templaterPluginFolderDiscovery()
    {
        write("资料库/插件模版/采集模版.md", "<% tp.date.now(\"YYYY-MM-DD\") %>");
        write(".obsidian/plugins/templater-obsidian/data.json",
              "{\"templates_folder\":\"资料库/插件模版\"}");

        const QStringList templates = repo.listTemplates();
        QVERIFY(templates.contains(QStringLiteral("资料库/插件模版/采集模版.md")));
        QCOMPARE(repo.readTemplate(QStringLiteral("资料库/插件模版/采集模版.md")).value_or(""),
                 QStringLiteral("<% tp.date.now(\"YYYY-MM-DD\") %>"));
    }

    void folderCrudAndAttachments()
    {
        QString err;
        QVERIFY2(repo.createFolder(QStringLiteral("旧目录/子目录"), &err), qPrintable(err));
        QVERIFY(QFileInfo(vault->filePath(QStringLiteral("旧目录/子目录"))).isDir());

        // Add note inside folder, an explicit-path incoming link, and a PDF attachment
        ParsedNote targetParsed;
        targetParsed.title = QStringLiteral("目标");
        QVERIFY(repo.createNote(QStringLiteral("旧目录/子目录/目标.md"),
                                QStringLiteral("# 目标\n正文"),
                                targetParsed));
        ParsedNote homeParsed;
        homeParsed.title = QStringLiteral("首页");
        homeParsed.outgoingLinks = {
            NoteLink{QStringLiteral("首页.md"), QStringLiteral("旧目录/子目录/目标"), QString(), QString(), false}};
        QVERIFY(repo.createNote(QStringLiteral("首页.md"),
                                QStringLiteral("引用 [[旧目录/子目录/目标]]"),
                                homeParsed));
        write("旧目录/手册.pdf", "%PDF-1.4\n");

        const QStringList attachments = repo.listAttachments();
        QVERIFY(attachments.contains(QStringLiteral("旧目录/手册.pdf")));

        // Rename folder and verify note, wikilink, and attachment all move cleanly
        QVERIFY2(repo.renameFolder(QStringLiteral("旧目录"), QStringLiteral("新目录"), &err), qPrintable(err));
        QVERIFY(!QFileInfo::exists(vault->filePath(QStringLiteral("旧目录"))));
        QVERIFY(repo.readNote(QStringLiteral("新目录/子目录/目标.md")).has_value());
        const auto home = repo.readNote(QStringLiteral("首页.md"));
        QVERIFY(home.has_value());
        QVERIFY(home->content.contains(QStringLiteral("[[新目录/子目录/目标]]")));
        QVERIFY(repo.listAttachments().contains(QStringLiteral("新目录/手册.pdf")));

        // Delete folder and verify note index & disk are removed
        QVERIFY2(repo.deleteFolder(QStringLiteral("新目录"), &err), qPrintable(err));
        QVERIFY(!QFileInfo::exists(vault->filePath(QStringLiteral("新目录"))));
        QVERIFY(!repo.readNote(QStringLiteral("新目录/子目录/目标.md")).has_value());
    }

    void schemaV3PropertiesAndRegexSearch()
    {
        ParsedNote alpha;
        alpha.title = QStringLiteral("Alpha");
        alpha.tags = {QStringLiteral("项目")};
        alpha.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("进行中"));
        alpha.frontmatter.insert(QStringLiteral("优先级"), QStringLiteral("P1"));
        QVERIFY(repo.createNote(QStringLiteral("项目/Alpha.md"),
                                QStringLiteral("---\n状态: 进行中\n---\nTaskId-402 details\n"),
                                alpha));

        ParsedNote beta;
        beta.title = QStringLiteral("Beta");
        beta.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("已完成"));
        QVERIFY(repo.createNote(QStringLiteral("项目/Beta.md"),
                                QStringLiteral("---\n状态: 已完成\n---\ntaskid-108 summary\n"),
                                beta));

        const auto props = repo.getNoteProperties(QStringLiteral("项目/Alpha.md"));
        QCOMPARE(props.value(QStringLiteral("状态")), QStringLiteral("进行中"));
        QCOMPARE(repo.listAllNoteProperties().size(), 2);

        SearchQuerySpec propSpec;
        propSpec.rawQuery = QStringLiteral("[状态:进行中]");
        const auto propHits = repo.searchNotesAdvanced(propSpec);
        QCOMPARE(propHits.size(), 1);
        QCOMPARE(propHits.first().relPath, QStringLiteral("项目/Alpha.md"));

        SearchQuerySpec regexInsensitive;
        regexInsensitive.rawQuery = QStringLiteral("/TaskId-\\d+/");
        regexInsensitive.caseSensitive = false;
        QCOMPARE(repo.searchNotesAdvanced(regexInsensitive).size(), 2);

        SearchQuerySpec regexSensitive;
        regexSensitive.rawQuery = QStringLiteral("/TaskId-\\d+/");
        regexSensitive.caseSensitive = true;
        const auto csHits = repo.searchNotesAdvanced(regexSensitive);
        QCOMPARE(csHits.size(), 1);
        QCOMPARE(csHits.first().relPath, QStringLiteral("项目/Alpha.md"));
    }

    void baseQueryEngineEvaluation()
    {
        ParsedNote p1;
        p1.title = QStringLiteral("读书A");
        p1.tags = {QStringLiteral("读书"), QStringLiteral("目录")};
        p1.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("已整理"));
        p1.frontmatter.insert(QStringLiteral("排序"), QStringLiteral("2"));
        p1.frontmatter.insert(QStringLiteral("链接"), QStringLiteral("[[2026-12-29]]"));
        QVERIFY(repo.createNote(QStringLiteral("05. 读书/读书A.md"),
                                QStringLiteral("# 读书A\n"), p1));

        ParsedNote p2;
        p2.title = QStringLiteral("读书B");
        p2.tags = {QStringLiteral("读书")};
        p2.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("未整理"));
        p2.frontmatter.insert(QStringLiteral("排序"), QStringLiteral("1"));
        QVERIFY(repo.createNote(QStringLiteral("05. 读书/读书B.md"),
                                QStringLiteral("# 读书B\n"), p2));

        ParsedNote daily;
        daily.title = QStringLiteral("2026-12-29");
        QVERIFY(repo.createNote(QStringLiteral("日记/2026-12-29.md"),
                                QStringLiteral("# 2026-12-29\n"), daily));

        const QString yaml = QStringLiteral(
            "filters:\n"
            "  and:\n"
            "    - 'file.folder.startsWith(\"05. 读书\")'\n"
            "views:\n"
            "  - type: table\n"
            "    name: 关联今天\n"
            "    filters:\n"
            "      and:\n"
            "        - 链接.contains(\"[[\"+this.file.name+\"]]\")\n"
            "        - file.hasTag(\"目录\")\n"
            "    order:\n"
            "      - file.name\n"
            "      - 状态\n"
            "      - 排序\n"
            "  - type: table\n"
            "    name: 全部排序\n"
            "    order:\n"
            "      - file.name\n"
            "      - 排序\n"
            "    sort:\n"
            "      - property: 排序\n"
            "        direction: ASC\n");
        write("清单.base", yaml.toUtf8());

        const BaseTableResult todayRes = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("清单.base"), QStringLiteral("关联今天"), QStringLiteral("日记/2026-12-29.md"));
        QCOMPARE(todayRes.availableViews, QStringList({QStringLiteral("关联今天"), QStringLiteral("全部排序")}));
        QCOMPARE(todayRes.rows.size(), 1);
        QCOMPARE(todayRes.rows.first().first(), QStringLiteral("读书A"));

        const BaseTableResult sortedRes = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("清单.base"), QStringLiteral("全部排序"));
        QCOMPARE(sortedRes.rows.size(), 2);
        QCOMPARE(sortedRes.rows.at(0).first(), QStringLiteral("读书B"));
        QCOMPARE(sortedRes.rows.at(1).first(), QStringLiteral("读书A"));
        const QString md = BaseQueryEngine::toMarkdownTable(sortedRes);
        QVERIFY(md.contains(QStringLiteral("| 笔记 | 排序 |")));
        QVERIFY(md.contains(QStringLiteral("[[05. 读书/读书B|读书B]]")));

        // Real Obsidian .base syntax: !=, .slice(), YYYY-[W]ww, and YAML multiline block '|'.
        ParsedNote d2025;
        d2025.title = QStringLiteral("2025-12-29");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/01. 日记/2025-12-29.md"),
                                QStringLiteral("# 2025-12-29\n"), d2025));

        ParsedNote d2026;
        d2026.title = QStringLiteral("2026-12-29");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/01. 日记/2026-12-29.md"),
                                QStringLiteral("# 2026-12-29\n"), d2026));

        ParsedNote w2026;
        w2026.title = QStringLiteral("2026-W53");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/02. 周记/2026-W53.md"),
                                QStringLiteral("# 2026-W53\n"), w2026));

        ParsedNote m2026;
        m2026.title = QStringLiteral("2026-12");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/03. 月记/2026-12.md"),
                                QStringLiteral("# 2026-12\n"), m2026));

        const QString realBaseYaml = QStringLiteral(
            "filters:\n"
            "  and:\n"
            "    - file.folder.startsWith(\"04. 日记周记\")\n"
            "    - file.folder != \"04. 日记周记/04. 年记\"\n"
            "views:\n"
            "  - type: table\n"
            "    name: 历史上的今天\n"
            "    filters:\n"
            "      and:\n"
            "        - file.name.slice(5,10) == this.file.name.slice(5,10)\n"
            "        - file.name.slice(0,4) != this.file.name.slice(0,4)\n"
            "        - file.name != this.file.name\n"
            "    order:\n"
            "      - file.name\n"
            "  - type: table\n"
            "    name: 本周日记\n"
            "    filters:\n"
            "      and:\n"
            "        - date(file.name).format(\"YYYY-[W]ww\") == this.file.name\n"
            "    order:\n"
            "      - file.name\n"
            "  - type: table\n"
            "    name: 本年月记\n"
            "    filters:\n"
            "      and:\n"
            "        - |\n"
            "          /^\\d{4}-\\d{2}$/.matches(file.name) &&\n"
            "          date(file.name + \"-01\").format(\"YYYY\") == this.file.name\n"
            "    order:\n"
            "      - file.name\n");
        write("日记提取.base", realBaseYaml.toUtf8());

        const BaseTableResult onThisDay = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("日记提取.base"), QStringLiteral("历史上的今天"),
            QStringLiteral("04. 日记周记/01. 日记/2026-12-29.md"));
        QCOMPARE(onThisDay.rows.size(), 1);
        QCOMPARE(onThisDay.rows.first().first(), QStringLiteral("2025-12-29"));

        const BaseTableResult weekNotes = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("日记提取.base"), QStringLiteral("本周日记"),
            QStringLiteral("04. 日记周记/02. 周记/2026-W53.md"));
        QCOMPARE(weekNotes.rows.size(), 1);
        QCOMPARE(weekNotes.rows.first().first(), QStringLiteral("2026-12-29"));

        ParsedNote y2026;
        y2026.title = QStringLiteral("2026");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/04. 年记/2026.md"),
                                QStringLiteral("# 2026\n"), y2026));
        const BaseTableResult yearMonths = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("日记提取.base"), QStringLiteral("本年月记"),
            QStringLiteral("04. 日记周记/04. 年记/2026.md"));
        QCOMPARE(yearMonths.rows.size(), 1);
        QCOMPARE(yearMonths.rows.first().first(), QStringLiteral("2026-12"));

        // Cards view metadata parsing (type: cards, image, imageFit, imageAspectRatio, cardSize)
        ParsedNote cat1;
        cat1.title = QStringLiteral("目录卡片1");
        cat1.tags = {QStringLiteral("目录")};
        cat1.frontmatter.insert(QStringLiteral("封面色彩代码"), QStringLiteral("#91D6FF"));
        cat1.frontmatter.insert(QStringLiteral("排序"), QStringLiteral("1"));
        QVERIFY(repo.createNote(QStringLiteral("目录/目录卡片1.md"),
                                QStringLiteral("# 目录卡片1\n"), cat1));

        ParsedNote bookCard;
        bookCard.title = QStringLiteral("卡片书");
        bookCard.tags = {QStringLiteral("读书")};
        bookCard.frontmatter.insert(QStringLiteral("封面"), QStringLiteral("assets/cover.png"));
        bookCard.frontmatter.insert(QStringLiteral("评分"), QStringLiteral("9.2"));
        QVERIFY(repo.createNote(QStringLiteral("05. 读书/卡片书.md"),
                                QStringLiteral("# 卡片书\n"), bookCard));

        const QString cardsYaml = QStringLiteral(
            "views:\n"
            "  - type: cards\n"
            "    name: 目录卡片\n"
            "    filters:\n"
            "      and:\n"
            "        - file.hasTag(\"目录\")\n"
            "        - file.folder == \"目录\"\n"
            "    order:\n"
            "      - file.name\n"
            "      - 排序\n"
            "    image: note.封面色彩代码\n"
            "    imageAspectRatio: 0.4\n"
            "    imageFit: contain\n"
            "    cardSize: 190\n");
        write("目录卡片.base", cardsYaml.toUtf8());

        const BaseTableResult cardRes = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("目录卡片.base"), QStringLiteral("目录卡片"));
        QCOMPARE(cardRes.viewType, QStringLiteral("cards"));
        QCOMPARE(cardRes.imageProperty, QStringLiteral("note.封面色彩代码"));
        QVERIFY(qAbs(cardRes.imageAspectRatio - 0.4) < 0.001);
        QCOMPARE(cardRes.imageFit, QStringLiteral("contain"));
        QCOMPARE(cardRes.cardSize, 190);
        QCOMPARE(cardRes.rows.size(), 1);
        QCOMPARE(cardRes.rowImages.size(), 1);
        QCOMPARE(cardRes.rowImages.first(), QStringLiteral("#91D6FF"));
    }

    void testPhaseDPropertySearchAndBaseQuery()
    {
        ParsedNote target;
        target.title = QStringLiteral("参考母本");
        QVERIFY(repo.createNote(QStringLiteral("参考母本.md"), QStringLiteral("# 参考母本\n"), target));

        ParsedNote n1;
        n1.title = QStringLiteral("精选高分");
        n1.tags = {QStringLiteral("笔记")};
        n1.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("进行中"));
        n1.frontmatter.insert(QStringLiteral("评分"), QStringLiteral("4.8"));
        n1.frontmatter.insert(QStringLiteral("日期"), QStringLiteral("2026-12-20"));
        NoteLink linkToTarget;
        linkToTarget.sourcePath = QStringLiteral("notes/精选高分.md");
        linkToTarget.targetTitle = QStringLiteral("参考母本");
        n1.outgoingLinks = {linkToTarget};
        QVERIFY(repo.createNote(QStringLiteral("notes/精选高分.md"), QStringLiteral("# 精选高分\n[[参考母本]]\n"), n1));

        ParsedNote n2;
        n2.title = QStringLiteral("子状态低分");
        n2.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("进行中_子项"));
        n2.frontmatter.insert(QStringLiteral("评分"), QStringLiteral("3"));
        n2.frontmatter.insert(QStringLiteral("日期"), QStringLiteral("2026-11-10"));
        n2.frontmatter.insert(QStringLiteral("备注"), QStringLiteral("已有备注"));
        n2.frontmatter.insert(QStringLiteral("归档备注"), QStringLiteral("旧"));
        QVERIFY(repo.createNote(QStringLiteral("notes/子状态低分.md"), QStringLiteral("# 子状态低分\n"), n2));

        ParsedNote n3;
        n3.title = QStringLiteral("归档高分");
        n3.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("归档"));
        n3.frontmatter.insert(QStringLiteral("评分"), QStringLiteral("5"));
        n3.frontmatter.insert(QStringLiteral("备注"), QString());
        QVERIFY(repo.createNote(QStringLiteral("notes/归档高分.md"), QStringLiteral("# 归档高分\n"), n3));

        ParsedNote n4;
        n4.title = QStringLiteral("非数字评分");
        n4.frontmatter.insert(QStringLiteral("状态"), QStringLiteral("废弃"));
        n4.frontmatter.insert(QStringLiteral("评分"), QStringLiteral("暂无"));
        QVERIFY(repo.createNote(QStringLiteral("notes/非数字评分.md"), QStringLiteral("# 非数字评分\n"), n4));

        // Property stats & value listing
        const auto keyStats = repo.listPropertyKeyStats();
        QVERIFY(!keyStats.isEmpty());
        bool hasRatingStat = false;
        for (const auto& kv : keyStats) {
            if (kv.first == QStringLiteral("评分")) {
                QCOMPARE(kv.second, 4);
                hasRatingStat = true;
            }
        }
        QVERIFY(hasRatingStat);
        const QStringList stateVals = repo.listPropertyValues(QStringLiteral("状态"));
        QVERIFY(stateVals.contains(QStringLiteral("进行中")));
        QVERIFY(stateVals.contains(QStringLiteral("归档")));

        // Excluded [状态:归档] + numeric [评分:>=4]
        SearchQuerySpec s1;
        s1.propertyFilters = {{QStringLiteral("评分"), QStringLiteral(">=4")}};
        s1.excludedPropertyFilters = {{QStringLiteral("状态"), QStringLiteral("归档")}};
        const auto h1 = repo.searchNotesAdvanced(s1);
        QCOMPARE(h1.size(), 1);
        QCOMPARE(h1.first().relPath, QStringLiteral("notes/精选高分.md"));

        // Non-numeric "暂无" must NOT falsely match <4
        SearchQuerySpec sNumLt;
        sNumLt.propertyFilters = {{QStringLiteral("评分"), QStringLiteral("<4")}};
        const auto hNumLt = repo.searchNotesAdvanced(sNumLt);
        QCOMPARE(hNumLt.size(), 1);
        QCOMPARE(hNumLt.first().relPath, QStringLiteral("notes/子状态低分.md"));

        // Exact match := and date comparison >=
        SearchQuerySpec sExact;
        sExact.propertyFilters = {
            {QStringLiteral("状态"), QStringLiteral("=进行中")},
            {QStringLiteral("日期"), QStringLiteral(">=2026-12-01")}
        };
        const auto hExact = repo.searchNotesAdvanced(sExact);
        QCOMPARE(hExact.size(), 1);
        QCOMPARE(hExact.first().relPath, QStringLiteral("notes/精选高分.md"));

        // Excluded key existence -[归档备注] + empty check [备注:empty]
        SearchQuerySpec sEmpty;
        sEmpty.propertyFilters = {{QStringLiteral("备注"), QStringLiteral("empty")}};
        sEmpty.excludedPropertyFilters = {{QStringLiteral("归档备注"), QString()}};
        const auto hEmpty = repo.searchNotesAdvanced(sEmpty);
        QStringList emptyPaths;
        for (const auto& h : hEmpty) {
            emptyPaths << h.relPath;
        }
        QVERIFY(emptyPaths.contains(QStringLiteral("notes/精选高分.md")));
        QVERIFY(emptyPaths.contains(QStringLiteral("notes/归档高分.md")));
        QVERIFY(!emptyPaths.contains(QStringLiteral("notes/子状态低分.md")));

        // Recursive BaseQueryEngine AST + formulas + columnSize + rowHeight + file.hasLink + duration + format("E")
        ParsedNote d21;
        d21.title = QStringLiteral("2026-12-21");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/01. 日记/2026-12-21.md"),
                                QStringLiteral("# 2026-12-21\n"), d21));
        ParsedNote m12;
        m12.title = QStringLiteral("2026-12");
        QVERIFY(repo.createNote(QStringLiteral("04. 日记周记/03. 月记/2026-12.md"),
                                QStringLiteral("# 2026-12\n"), m12));

        const QString advBase = QStringLiteral(
            "formulas:\n"
            "  level: if(number(评分) >= 4, \"推荐\", \"一般\")\n"
            "  weekday: date(日期).format(\"E\")\n"
            "views:\n"
            "  - type: table\n"
            "    name: 高级筛选\n"
            "    rowHeight: tall\n"
            "    columnSize:\n"
            "      file.name: 180\n"
            "      formula.level: 95\n"
            "      formula.weekday: 70\n"
            "    filters:\n"
            "      and:\n"
            "        - or:\n"
            "            - file.hasLink(\"参考母本\")\n"
            "            - note.状态 == \"进行中_子项\"\n"
            "        - not:\n"
            "            - note.状态 == \"废弃\"\n"
            "    order:\n"
            "      - file.name\n"
            "      - formula.level\n"
            "      - formula.weekday\n"
            "    sort:\n"
            "      - property: file.name\n"
            "        direction: ASC\n"
            "  - type: table\n"
            "    name: 跨月边界周记\n"
            "    filters:\n"
            "      and:\n"
            "        - /^\\d{4}-\\d{2}-\\d{2}$/.matches(file.name)\n"
            "        - |\n"
            "          date(file.name).format(\"E\") == \"1\" &&\n"
            "          (date(file.name) + duration(\"6d\")).format(\"YYYY-MM\") == this.file.name\n"
            "    order:\n"
            "      - file.name\n");
        write("高级测试.base", advBase.toUtf8());

        const BaseTableResult advRes = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("高级测试.base"), QStringLiteral("高级筛选"));
        QCOMPARE(advRes.rowHeight, QStringLiteral("tall"));
        QCOMPARE(advRes.columnWidths, QVector<int>({180, 95, 70}));
        QCOMPARE(advRes.rows.size(), 2);
        QCOMPARE(advRes.rows.at(0).at(0), QStringLiteral("子状态低分"));
        QCOMPARE(advRes.rows.at(0).at(1), QStringLiteral("一般"));
        QCOMPARE(advRes.rows.at(0).at(2), QStringLiteral("2")); // 2026-11-10 is Tuesday (E=2)
        QCOMPARE(advRes.rows.at(1).at(0), QStringLiteral("精选高分"));
        QCOMPARE(advRes.rows.at(1).at(1), QStringLiteral("推荐"));
        QCOMPARE(advRes.rows.at(1).at(2), QStringLiteral("7")); // 2026-12-20 is Sunday (E=7)

        const BaseTableResult monthWeeks = BaseQueryEngine::evaluateFile(
            repo, QStringLiteral("高级测试.base"), QStringLiteral("跨月边界周记"),
            QStringLiteral("04. 日记周记/03. 月记/2026-12.md"));
        QCOMPARE(monthWeeks.rows.size(), 1);
        QCOMPARE(monthWeeks.rows.first().first(), QStringLiteral("2026-12-21"));
    }
};

QTEST_GUILESS_MAIN(TestData)
#include "test_data.moc"
