#include "core/DefaultKnowledgeEngine.h"

#include <QTest>

#include <cmath>

using namespace miniobsidian;

namespace {
NoteMeta makeMeta(const QString& relPath, const QStringList& tags = {})
{
    NoteMeta meta;
    meta.relPath = relPath;
    const int slash = relPath.lastIndexOf(QChar(u'/'));
    meta.title = relPath.mid(slash + 1).chopped(3); // drop ".md"
    meta.folderPath = slash == -1 ? QString() : relPath.left(slash);
    meta.tags = tags;
    return meta;
}

NoteLink makeLink(const QString& source, const QString& target, bool resolved,
                  const QString& resolvedPath = {}, const QString& alias = {})
{
    NoteLink link;
    link.sourcePath = source;
    link.targetTitle = target;
    link.targetPath = resolved ? resolvedPath : QString();
    link.alias = alias;
    link.resolved = resolved;
    return link;
}

double distance(const GraphNode& a, const GraphNode& b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}
} // namespace

class TestCore : public QObject {
    Q_OBJECT
private slots:
    void testParseNoteFrontmatterLinksTagsAndSummary()
    {
        DefaultKnowledgeEngine engine;
        const QString md = QStringLiteral(
            "---\n"
            "title: \"算法笔记\"\n"
            "tags: [算法, C++]\n"
            "date: 2026-12-29\n"
            "---\n"
            "# 算法 [[入门]]\n"
            "关联 [[二分查找|查找算法]] 与 [[二分查找]]，还有 [[未建笔记#小节|别名]]。\n"
            "标签 #数据结构 #算法/查找 与 #C++ 不是标签。\n"
            "```cpp\n"
            "[[假链接]] #假标签\n"
            "```\n"
            "行内代码 `[[另一个假链接]] #另一个假标签` 也应忽略。\n");

        const ParsedNote parsed = engine.parseNote(QStringLiteral("算法/入门.md"), md);
        QCOMPARE(parsed.relPath, QStringLiteral("算法/入门.md"));
        QCOMPARE(parsed.title, QStringLiteral("入门"));
        QCOMPARE(parsed.frontmatter.value(QStringLiteral("title")), QStringLiteral("算法笔记"));
        QCOMPARE(parsed.frontmatter.value(QStringLiteral("tags")), QStringLiteral("算法, C++"));
        QCOMPARE(parsed.frontmatter.value(QStringLiteral("date")), QStringLiteral("2026-12-29"));
        QVERIFY(!parsed.summary.contains(QStringLiteral("title:")));
        QVERIFY(parsed.summary.size() <= 150);
        QVERIFY(parsed.summary.startsWith(QStringLiteral("# 算法")));

        QCOMPARE(parsed.outgoingLinks.size(), 3);
        QCOMPARE(parsed.outgoingLinks[0].targetTitle, QStringLiteral("入门"));
        QVERIFY(parsed.outgoingLinks[0].alias.isEmpty());
        QCOMPARE(parsed.outgoingLinks[0].sourcePath, QStringLiteral("算法/入门.md"));
        QCOMPARE(parsed.outgoingLinks[1].targetTitle, QStringLiteral("二分查找"));
        QCOMPARE(parsed.outgoingLinks[1].alias, QStringLiteral("查找算法"));
        QCOMPARE(parsed.outgoingLinks[2].targetTitle, QStringLiteral("未建笔记"));
        QCOMPARE(parsed.outgoingLinks[2].alias, QStringLiteral("别名"));

        QVERIFY(parsed.tags.contains(QStringLiteral("数据结构")));
        QVERIFY(parsed.tags.contains(QStringLiteral("算法/查找")));
        QVERIFY(parsed.tags.contains(QStringLiteral("算法"))); // from frontmatter
        QVERIFY(parsed.tags.contains(QStringLiteral("C++")));  // from frontmatter
        QVERIFY(!parsed.tags.contains(QStringLiteral("假标签")));
        QVERIFY(!parsed.tags.contains(QStringLiteral("另一个假标签")));
        QVERIFY(!parsed.tags.contains(QStringLiteral("C")));   // #C++ must not match
    }

    void testParseNoteSummaryLimitAndBlockListFrontmatter()
    {
        DefaultKnowledgeEngine engine;
        QString body;
        for (int i = 0; i < 60; ++i) {
            body += QStringLiteral("中文摘要测试");
        }
        const QString md = QStringLiteral("---\ntags:\n  - 日记\n  - 复盘\n---\n") + body;
        const ParsedNote parsed = engine.parseNote(QStringLiteral("日记.md"), md);
        QCOMPARE(parsed.summary, body.simplified().left(150));
        QCOMPARE(parsed.frontmatter.value(QStringLiteral("tags")), QStringLiteral("日记, 复盘"));
        QCOMPARE(parsed.tags, QStringList({QStringLiteral("日记"), QStringLiteral("复盘")}));
        QVERIFY(parsed.outgoingLinks.isEmpty());
    }

    void testToPreviewMarkdown()
    {
        DefaultKnowledgeEngine engine;
        auto resolveTarget = [](const QString& target) -> QString {
            return target == QStringLiteral("已存在") ? QStringLiteral("目录/已存在.md") : QString();
        };
        const QString md = QStringLiteral(
            "---\ntitle: 预览\n---\n"
            "正文 [[已存在|存在链接]] 与 [[悬空]] 和 ```[[代码内]]``` 与 `[[行内]]`。");
        const QString out = engine.toPreviewMarkdown(md, resolveTarget);
        QVERIFY(!out.contains(QStringLiteral("title: 预览")));
        QVERIFY(out.contains(QStringLiteral("[存在链接](wikilink://已存在)")));
        QVERIFY(out.contains(QStringLiteral("[悬空](wikilink://悬空?dangling=1)")));
        QVERIFY(out.contains(QStringLiteral("[[代码内]]")));
        QVERIFY(out.contains(QStringLiteral("[[行内]]")));

        std::function<QString(const QString&)> noResolver;
        QCOMPARE(engine.toPreviewMarkdown(QStringLiteral("[[目标|别名]]"), noResolver),
                 QStringLiteral("[别名](wikilink://目标)"));
        QCOMPARE(engine.toPreviewMarkdown(QStringLiteral("[[目标#小节]]"), noResolver),
                 QStringLiteral("[目标#小节](wikilink://目标#小节)"));
    }

    void testTemplateRenderAndRefactor()
    {
        DefaultKnowledgeEngine engine;
        const QString rendered = engine.renderTemplate(
            QStringLiteral("# {{title}}\nDate: {{date}} {{time}} {{datetime}}"),
            QStringLiteral("图论笔记"),
            QDateTime(QDate(2026, 12, 29), QTime(10, 05)));
        QCOMPARE(rendered, QStringLiteral("# 图论笔记\nDate: 2026-12-29 10:05 2026-12-29 10:05"));

        const auto refactored = engine.refactorSelection(
            QStringLiteral("Hello World End"), 6, 5, QStringLiteral("WorldNote"));
        QCOMPARE(refactored.newNoteContent, QStringLiteral("World"));
        QCOMPARE(refactored.insertedWikilink, QStringLiteral("[[WorldNote]]"));
        QCOMPARE(refactored.updatedSourceContent, QStringLiteral("Hello [[WorldNote]] End"));

        const auto clamped = engine.refactorSelection(
            QStringLiteral("Hello"), 3, 999, QStringLiteral("Tail"));
        QCOMPARE(clamped.newNoteContent, QStringLiteral("lo"));
        QCOMPARE(clamped.updatedSourceContent, QStringLiteral("Hel[[Tail]]"));

        const auto invalid = engine.refactorSelection(
            QStringLiteral("Hello"), -1, 3, QStringLiteral("Bad"));
        QCOMPARE(invalid.updatedSourceContent, QStringLiteral("Hello"));
        QVERIFY(invalid.newNoteContent.isEmpty());
    }

    void testComputeGraphLayoutGlobal()
    {
        DefaultKnowledgeEngine engine;
        const QVector<NoteMeta> notes{
            makeMeta(QStringLiteral("A.md"), {QStringLiteral("算法")}),
            makeMeta(QStringLiteral("B.md")),
            makeMeta(QStringLiteral("C.md")),
            makeMeta(QStringLiteral("D.md")),
        };
        const QVector<NoteLink> links{
            makeLink(QStringLiteral("A.md"), QStringLiteral("B"), true, QStringLiteral("B.md")),
            makeLink(QStringLiteral("B.md"), QStringLiteral("C"), true, QStringLiteral("C.md")),
            makeLink(QStringLiteral("C.md"), QStringLiteral("A"), true, QStringLiteral("A.md")),
            makeLink(QStringLiteral("A.md"), QStringLiteral("幽灵笔记"), false),
            makeLink(QStringLiteral("A.md"), QStringLiteral("幽灵笔记"), false), // duplicate
        };
        const QSizeF canvas(1000.0, 700.0);
        const GraphData graph = engine.computeGraphLayout(notes, links, {}, 0, canvas);

        QCOMPARE(graph.nodes.size(), 5);
        QCOMPARE(graph.edges.size(), 4);

        int danglingCount = 0;
        int danglingEdgeCount = 0;
        for (const GraphNode& node : graph.nodes) {
            QVERIFY(node.x >= 0.0 && node.x <= canvas.width());
            QVERIFY(node.y >= 0.0 && node.y <= canvas.height());
            if (node.isDangling) {
                ++danglingCount;
                QCOMPARE(node.id, QStringLiteral("dangling:幽灵笔记"));
                QCOMPARE(node.title, QStringLiteral("幽灵笔记"));
                QVERIFY(node.relPath.isEmpty());
            } else if (node.id == QStringLiteral("A.md")) {
                QCOMPARE(node.degree, 3);
                QCOMPARE(node.primaryTag, QStringLiteral("算法"));
            }
        }
        for (const GraphEdge& edge : graph.edges) {
            if (edge.isDangling) {
                ++danglingEdgeCount;
                QCOMPARE(edge.targetId, QStringLiteral("dangling:幽灵笔记"));
            }
        }
        QCOMPARE(danglingCount, 1);
        QCOMPARE(danglingEdgeCount, 1);

        for (int i = 0; i < graph.nodes.size(); ++i) {
            for (int j = i + 1; j < graph.nodes.size(); ++j) {
                QVERIFY2(distance(graph.nodes[i], graph.nodes[j]) >= 60.0,
                         "Graph nodes should not visibly overlap");
            }
        }

        const GraphData again = engine.computeGraphLayout(notes, links, {}, 0, canvas);
        QCOMPARE(again.nodes.size(), graph.nodes.size());
        for (int i = 0; i < graph.nodes.size(); ++i) {
            QCOMPARE(again.nodes[i].id, graph.nodes[i].id);
            QCOMPARE(again.nodes[i].x, graph.nodes[i].x);
            QCOMPARE(again.nodes[i].y, graph.nodes[i].y);
        }
    }

    void testComputeGraphLayoutLocalSubgraph()
    {
        DefaultKnowledgeEngine engine;
        const QVector<NoteMeta> notes{
            makeMeta(QStringLiteral("A.md")),
            makeMeta(QStringLiteral("B.md")),
            makeMeta(QStringLiteral("C.md")),
            makeMeta(QStringLiteral("D.md")),
            makeMeta(QStringLiteral("E.md")),
        };
        const QVector<NoteLink> links{
            makeLink(QStringLiteral("A.md"), QStringLiteral("B"), true, QStringLiteral("B.md")),
            makeLink(QStringLiteral("B.md"), QStringLiteral("C"), true, QStringLiteral("C.md")),
            makeLink(QStringLiteral("C.md"), QStringLiteral("D"), true, QStringLiteral("D.md")),
            makeLink(QStringLiteral("A.md"), QStringLiteral("幽灵"), false),
        };

        const GraphData oneHop = engine.computeGraphLayout(
            notes, links, QStringLiteral("A.md"), 1, QSizeF(800.0, 600.0));
        QCOMPARE(oneHop.nodes.size(), 3); // A, B, dangling:幽灵
        QCOMPARE(oneHop.edges.size(), 2);

        const GraphData twoHops = engine.computeGraphLayout(
            notes, links, QStringLiteral("A.md"), 2, QSizeF(800.0, 600.0));
        QCOMPARE(twoHops.nodes.size(), 4); // A, B, C, dangling:幽灵
        QCOMPARE(twoHops.edges.size(), 3);

        const GraphData missing = engine.computeGraphLayout(
            notes, links, QStringLiteral("不存在.md"), 2, QSizeF(800.0, 600.0));
        QVERIFY(missing.nodes.isEmpty());
        QVERIFY(missing.edges.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
