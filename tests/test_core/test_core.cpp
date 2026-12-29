#include "core/DefaultKnowledgeEngine.h"

#include <QTest>

class TestCore : public QObject {
    Q_OBJECT
private slots:
    void testTemplateRenderAndRefactorStub()
    {
        miniobsidian::DefaultKnowledgeEngine engine;
        const QString rendered = engine.renderTemplate(
            QStringLiteral("# {{title}}\nDate: {{date}}"),
            QStringLiteral("图论笔记"),
            QDateTime(QDate(2026, 12, 29), QTime(10, 0)));
        QCOMPARE(rendered, QStringLiteral("# 图论笔记\nDate: 2026-12-29"));

        const auto refactored = engine.refactorSelection(
            QStringLiteral("Hello World End"), 6, 5, QStringLiteral("WorldNote"));
        QCOMPARE(refactored.newNoteContent, QStringLiteral("World"));
        QCOMPARE(refactored.updatedSourceContent, QStringLiteral("Hello [[WorldNote]] End"));
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
