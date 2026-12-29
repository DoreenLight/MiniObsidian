#include "contracts/IAiBackend.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTest>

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
};

QTEST_GUILESS_MAIN(TestSmoke)
#include "test_smoke.moc"
