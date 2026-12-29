#include "data/SqliteNoteRepository.h"

#include <QTest>

class TestData : public QObject {
    Q_OBJECT
private slots:
    void testInitialState()
    {
        miniobsidian::SqliteNoteRepository repo;
        QVERIFY(!repo.isOpen());
        QVERIFY(repo.listAllNotes().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestData)
#include "test_data.moc"
