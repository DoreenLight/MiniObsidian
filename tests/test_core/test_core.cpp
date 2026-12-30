#include "core/DefaultKnowledgeEngine.h"

#include <QElapsedTimer>
#include <QTest>

#include <algorithm>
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

        // [v2.0] outgoingLinks keeps every occurrence (no target-based dedup).
        QCOMPARE(parsed.outgoingLinks.size(), 4);
        QCOMPARE(parsed.outgoingLinks[0].targetTitle, QStringLiteral("入门"));
        QVERIFY(parsed.outgoingLinks[0].alias.isEmpty());
        QCOMPARE(parsed.outgoingLinks[0].sourcePath, QStringLiteral("算法/入门.md"));
        QCOMPARE(parsed.outgoingLinks[0].lineNumber, 5);
        QVERIFY(parsed.outgoingLinks[0].contextSnippet.contains(QStringLiteral("[[入门]]")));
        QCOMPARE(parsed.outgoingLinks[1].targetTitle, QStringLiteral("二分查找"));
        QCOMPARE(parsed.outgoingLinks[1].alias, QStringLiteral("查找算法"));
        QCOMPARE(parsed.outgoingLinks[1].lineNumber, 6);
        QCOMPARE(parsed.outgoingLinks[2].targetTitle, QStringLiteral("二分查找"));
        QVERIFY(parsed.outgoingLinks[2].alias.isEmpty());
        QCOMPARE(parsed.outgoingLinks[2].lineNumber, 6);
        QCOMPARE(parsed.outgoingLinks[3].targetTitle, QStringLiteral("未建笔记"));
        QCOMPARE(parsed.outgoingLinks[3].anchor, QStringLiteral("小节"));
        QCOMPARE(parsed.outgoingLinks[3].alias, QStringLiteral("别名"));
        QCOMPARE(parsed.outgoingLinks[3].lineNumber, 6);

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

    void testParseNoteCaseAndWhitespaceTitles()
    {
        DefaultKnowledgeEngine engine;
        const QString md = QStringLiteral(
            "[[Hello World]] [[  Hello World  ]] [[hello world]] [[Mixed Case Note|别名]]\n"
            "#标签 与 # Hello World\n");
        const ParsedNote parsed = engine.parseNote(QStringLiteral("Notes/Hello World.MD"), md);
        QCOMPARE(parsed.title, QStringLiteral("Hello World"));
        QCOMPARE(parsed.outgoingLinks.size(), 4);
        QCOMPARE(parsed.outgoingLinks[0].targetTitle, QStringLiteral("Hello World"));
        QCOMPARE(parsed.outgoingLinks[1].targetTitle, QStringLiteral("Hello World"));
        QCOMPARE(parsed.outgoingLinks[2].targetTitle, QStringLiteral("hello world"));
        QCOMPARE(parsed.outgoingLinks[3].targetTitle, QStringLiteral("Mixed Case Note"));
        QCOMPARE(parsed.outgoingLinks[3].alias, QStringLiteral("别名"));
        QCOMPARE(parsed.tags, QStringList({QStringLiteral("标签")}));
    }

    void testPreviewCompatibilityDanglingMarkerAndSpaces()
    {
        DefaultKnowledgeEngine engine;
        auto resolve = [](const QString& target) -> QString {
            return target == QStringLiteral("Hello World") ? QStringLiteral("目录/Hello World.md")
                                                           : QString();
        };
        const QString out = engine.toPreviewMarkdown(
            QStringLiteral("[[Hello World|链接]] [[Missing Note]] [[Missing Note|别名]]"), resolve);
        QCOMPARE(out, QStringLiteral("[链接](wikilink://Hello%20World) "
                                     "[Missing Note](wikilink://Missing%20Note?dangling=1) "
                                     "[别名](wikilink://Missing%20Note?dangling=1)"));
    }

    void testComputeGraphLayoutMultiHopBoundary()
    {
        DefaultKnowledgeEngine engine;
        const QVector<NoteMeta> notes{
            makeMeta(QStringLiteral("N0.md")), makeMeta(QStringLiteral("N1.md")),
            makeMeta(QStringLiteral("N2.md")), makeMeta(QStringLiteral("N3.md")),
            makeMeta(QStringLiteral("N4.md")), makeMeta(QStringLiteral("ISO.md")),
        };
        const QVector<NoteLink> links{
            makeLink(QStringLiteral("N0.md"), QStringLiteral("N1"), true, QStringLiteral("N1.md")),
            makeLink(QStringLiteral("N1.md"), QStringLiteral("N2"), true, QStringLiteral("N2.md")),
            makeLink(QStringLiteral("N2.md"), QStringLiteral("N3"), true, QStringLiteral("N3.md")),
            makeLink(QStringLiteral("N3.md"), QStringLiteral("N4"), true, QStringLiteral("N4.md")),
            makeLink(QStringLiteral("N2.md"), QStringLiteral("幽灵 目标"), false),
        };
        const QSizeF canvas(800.0, 600.0);

        const GraphData global = engine.computeGraphLayout(notes, links, {}, 0, canvas);
        QCOMPARE(global.nodes.size(), 7); // 6 real notes + 1 dangling
        QCOMPARE(global.edges.size(), 5);
        for (const GraphNode& node : global.nodes) {
            QVERIFY(node.x >= 0.0 && node.x <= canvas.width());
            QVERIFY(node.y >= 0.0 && node.y <= canvas.height());
            if (node.id == QStringLiteral("ISO.md")) {
                QCOMPARE(node.degree, 0);
            }
        }

        const GraphData threeHops = engine.computeGraphLayout(
            notes, links, QStringLiteral("N0.md"), 3, canvas);
        QCOMPARE(threeHops.nodes.size(), 5); // N0, N1, N2, N3, dangling:幽灵 目标
        QCOMPARE(threeHops.edges.size(), 4);

        const GraphData defaultHop = engine.computeGraphLayout(
            notes, links, QStringLiteral("N0.md"), 0, canvas);
        QCOMPARE(defaultHop.nodes.size(), 2); // maxHops <= 0 defaults to 1
        QCOMPARE(defaultHop.edges.size(), 1);

        const GraphData again = engine.computeGraphLayout(
            notes, links, QStringLiteral("N0.md"), 3, canvas);
        QCOMPARE(again.nodes.size(), threeHops.nodes.size());
        for (int i = 0; i < threeHops.nodes.size(); ++i) {
            QCOMPARE(again.nodes[i].id, threeHops.nodes[i].id);
            QCOMPARE(again.nodes[i].x, threeHops.nodes[i].x);
            QCOMPARE(again.nodes[i].y, threeHops.nodes[i].y);
        }
    }

    void testBuildApiSystemPrompt()
    {
        DefaultKnowledgeEngine engine;
        AiRequest request;
        request.userPrompt = QStringLiteral("帮我总结当前笔记");
        request.vaultRootPath = QStringLiteral("D:/vault");

        request.activeNote.meta = makeMeta(QStringLiteral("笔记/当前笔记.md"));
        request.activeNote.content = QStringLiteral("A").repeated(9000);
        request.linkedNotes.push_back({makeMeta(QStringLiteral("笔记/关联一.md")),
                                       QStringLiteral("B").repeated(4000)});
        request.linkedNotes.push_back({makeMeta(QStringLiteral("笔记/关联二.md")),
                                       QStringLiteral("短关联内容")});
        request.extraNotes.push_back({makeMeta(QStringLiteral("笔记/检索命中.md")),
                                      QStringLiteral("C").repeated(2000)});
        request.history.push_back({QStringLiteral("user"), QStringLiteral("旧消息")});

        const QString prompt = engine.buildApiSystemPrompt(request);
        QVERIFY(prompt.contains(QStringLiteral("MiniObsidian")));
        QVERIFY(prompt.contains(QStringLiteral("本地知识库事实优先")));
        QVERIFY(prompt.contains(QStringLiteral("写入沙箱约束")));
        QVERIFY(prompt.contains(QStringLiteral("..")));
        QVERIFY(prompt.contains(QStringLiteral("相对知识库根目录")));
        QVERIFY(prompt.contains(QStringLiteral("笔记/当前笔记.md")));
        QVERIFY(prompt.contains(QStringLiteral("1 跳关联笔记")));
        QVERIFY(prompt.contains(QStringLiteral("笔记/关联一.md")));
        QVERIFY(prompt.contains(QStringLiteral("短关联内容")));
        QVERIFY(prompt.contains(QStringLiteral("额外检索片段")));
        QVERIFY(prompt.contains(QStringLiteral("笔记/检索命中.md")));
        QVERIFY(prompt.contains(QStringLiteral("```vault-action")));
        QVERIFY(prompt.contains(QStringLiteral("create_note")));
        QVERIFY(prompt.contains(QStringLiteral("replace_note")));
        QVERIFY(prompt.contains(QStringLiteral("append_note")));
        QVERIFY(prompt.contains(QStringLiteral("insert_links")));
        QVERIFY(prompt.contains(QStringLiteral("targetRelPath")));
        QVERIFY(prompt.contains(QStringLiteral("description")));
        QVERIFY(prompt.contains(QStringLiteral("content")));
        QVERIFY(prompt.contains(QStringLiteral("内容已截断")));
        QVERIFY(prompt.size() < 20000);

        // M3: four-scene guidance, content-protection rules and standard examples
        QVERIFY(prompt.contains(QStringLiteral("四类常见场景的标准做法")));
        QVERIFY(prompt.contains(QStringLiteral("总结")));
        QVERIFY(prompt.contains(QStringLiteral("推荐双链")));
        QVERIFY(prompt.contains(QStringLiteral("梳理关联")));
        QVERIFY(prompt.contains(QStringLiteral("生成索引")));
        QVERIFY(prompt.contains(QStringLiteral("内容保护与结构约束")));
        QVERIFY(prompt.contains(QStringLiteral("保留原笔记")));
        QVERIFY(prompt.contains(QStringLiteral("标准示例一")));
        QVERIFY(prompt.contains(QStringLiteral("标准示例二")));
        QVERIFY(prompt.contains(QStringLiteral("不要出现尾逗号")));

        AiRequest linkScene;
        linkScene.userPrompt = QStringLiteral("帮我推荐双链");
        const QString linkPrompt = engine.buildApiSystemPrompt(linkScene);
        QVERIFY(linkPrompt.contains(QStringLiteral("本次任务场景：推荐双链")));
        QVERIFY(linkPrompt.contains(QStringLiteral("优先使用 insert_links 或 append_note")));
        QVERIFY(linkPrompt.contains(QStringLiteral("严禁 replace_note")));

        AiRequest indexScene;
        indexScene.userPrompt = QStringLiteral("生成索引");
        const QString indexPrompt = engine.buildApiSystemPrompt(indexScene);
        QVERIFY(indexPrompt.contains(QStringLiteral("本次任务场景：生成索引")));
        QVERIFY(indexPrompt.contains(QStringLiteral("使用 create_note 新建索引笔记")));

        const QString minimal = engine.buildApiSystemPrompt(AiRequest{});
        QVERIFY(minimal.contains(QStringLiteral("未打开当前笔记")));
        QVERIFY(minimal.contains(QStringLiteral("```vault-action")));
    }

    void testParseAiFileActions()
    {
        DefaultKnowledgeEngine engine;
        const QString response = QStringLiteral(
            "我先整理一下思路。\n"
            "```vault-action\n"
            "{\"type\":\"create_note\",\"targetRelPath\":\"目录/新笔记.md\","
            "\"description\":\"新建\",\"content\":\"# 新笔记\\n正文\"}\n"
            "```\n"
            "普通 json 块：\n"
            "```json\n{\"type\":\"create_note\",\"targetRelPath\":\"忽略.md\",\"content\":\"忽略\"}\n```\n"
            "``` VAULT-ACTION \n"
            "[\n"
            "  {\"type\":\"REPLACE_NOTE\",\"targetRelPath\":\"笔记/替换.md\",\"content\":\"全新内容\"},\n"
            "  {\"type\":\"append_note\",\"targetRelPath\":\"笔记/追加.md\",\"content\":\"追加段落\",\"description\":\"补一段\"},\n"
            "  {\"type\":\"insert_links\",\"targetRelPath\":\"笔记/插入.md\",\"content\":\"[[新笔记]]\"},\n"
            "  {\"type\":\"create_note\",\"targetRelPath\":\"\",\"content\":\"空路径\"},\n"
            "  {\"type\":\"create_note\",\"targetRelPath\":\"../越界.md\",\"content\":\"越界\"},\n"
            "  {\"type\":\"create_note\",\"targetRelPath\":\"C:/外部.md\",\"content\":\"绝对路径\"},\n"
            "  {\"type\":\"create_note\",\"targetRelPath\":\"目录/空内容.md\",\"content\":\"   \"},\n"
            "  {\"type\":\"unknown_op\",\"targetRelPath\":\"目录/未知.md\",\"content\":\"未知类型\"},\n"
            "  {\"type\":\"create_note\",\"targetRelPath\":\"中文 目录/Note One.md\",\"content\":\"内容\"}\n"
            "]\n"
            "```\n"
            "```vault-action\n{ this is not valid json\n```\n"
            "```vault-action\n{\"type\":\"append_note\",\"targetRelPath\":\"最后.md\",\"content\":\"收尾\"}\n"
            "```\n");

        const QVector<AiFileAction> actions = engine.parseAiFileActions(response);
        QCOMPARE(actions.size(), 6);
        QCOMPARE(actions[0].type, AiActionType::CreateNote);
        QCOMPARE(actions[0].targetRelPath, QStringLiteral("目录/新笔记.md"));
        QCOMPARE(actions[0].description, QStringLiteral("新建"));
        QVERIFY(actions[0].content.contains(QStringLiteral("# 新笔记")));
        QCOMPARE(actions[1].type, AiActionType::ReplaceNote);
        QCOMPARE(actions[1].targetRelPath, QStringLiteral("笔记/替换.md"));
        QCOMPARE(actions[2].type, AiActionType::AppendNote);
        QCOMPARE(actions[2].description, QStringLiteral("补一段"));
        QCOMPARE(actions[3].type, AiActionType::InsertLinks);
        QCOMPARE(actions[3].content, QStringLiteral("[[新笔记]]"));
        QCOMPARE(actions[4].targetRelPath, QStringLiteral("中文 目录/Note One.md"));
        QCOMPARE(actions[5].targetRelPath, QStringLiteral("最后.md"));

        QVERIFY(engine.parseAiFileActions(QString()).isEmpty());
        QVERIFY(engine.parseAiFileActions(QStringLiteral("没有动作块")).isEmpty());
    }

    void testParseAiFileActionsTolerantVariants()
    {
        DefaultKnowledgeEngine engine;
        const QString response = QStringLiteral(
            "外层普通 json 块应忽略：\n"
            "```json\n{\"type\":\"create_note\",\"targetRelPath\":\"忽略.md\",\"content\":\"忽略\"}\n```\n"
            "```vault-action\n"
            "```json\n"
            "{\n"
            "  \"type\": \"createNote\",\n"
            "  \"targetRelPath\": \"目录/驼峰新建.md\",\n"
            "  \"description\": \"双层围栏与驼峰类型\",\n"
            "  \"content\": \"# 标题\\n第一行\n第二行\",\n"
            "}\n"
            "```\n"
            "```\n"
            "```VAULT-ACTION\n"
            "[\n"
            "  {\"type\":\"CreateNote\",\"targetRelPath\":\"目录/帕斯卡.md\",\"content\":\"正文\",},\n"
            "  {\"type\":\"AppendNote\",\"targetRelPath\":\"笔记/追加.md\",\"content\":\"追加内容\",},\n"
            "  {\"type\":\"INSERT-LINKS\",\"targetRelPath\":\"笔记/双链.md\",\"content\":\"[[目标]]\",},\n"
            "  {\"type\":\"Replace-Note\",\"targetRelPath\":\"笔记/替换.md\",\"content\":\"全新内容\"},\n"
            "  {\"type\":\"create_note\",\"targetRelPath\":\"../越界.md\",\"content\":\"越界\"},\n"
            "]\n"
            "```\n"
            "```vault-action\n"
            "{\"type\":\"appendNote\",\"targetRelPath\":\"笔记/尾逗号.md\",\"content\":\"收尾\",}\n"
            "```\n"
            "```vault-action\n"
            "{\"type\":\"create\",\"targetPath\":\"别名/字段.md\",\"body\":\"别名内容\"}\n"
            "```\n");

        const QVector<AiFileAction> actions = engine.parseAiFileActions(response);
        QCOMPARE(actions.size(), 7);

        QCOMPARE(actions[0].type, AiActionType::CreateNote);
        QCOMPARE(actions[0].targetRelPath, QStringLiteral("目录/驼峰新建.md"));
        QCOMPARE(actions[0].description, QStringLiteral("双层围栏与驼峰类型"));
        QVERIFY(actions[0].content.contains(QStringLiteral("# 标题\n第一行\n第二行")));

        QCOMPARE(actions[1].type, AiActionType::CreateNote);
        QCOMPARE(actions[1].targetRelPath, QStringLiteral("目录/帕斯卡.md"));
        QCOMPARE(actions[2].type, AiActionType::AppendNote);
        QCOMPARE(actions[2].targetRelPath, QStringLiteral("笔记/追加.md"));
        QCOMPARE(actions[3].type, AiActionType::InsertLinks);
        QCOMPARE(actions[3].content, QStringLiteral("[[目标]]"));
        QCOMPARE(actions[4].type, AiActionType::ReplaceNote);
        QCOMPARE(actions[4].targetRelPath, QStringLiteral("笔记/替换.md"));
        QCOMPARE(actions[5].type, AiActionType::AppendNote);
        QCOMPARE(actions[5].targetRelPath, QStringLiteral("笔记/尾逗号.md"));
        QCOMPARE(actions[6].type, AiActionType::CreateNote);
        QCOMPARE(actions[6].targetRelPath, QStringLiteral("别名/字段.md"));
        QCOMPARE(actions[6].content, QStringLiteral("别名内容"));

        // Malformed or unclosed blocks must not crash or yield spurious actions
        QVERIFY(engine.parseAiFileActions(
                    QStringLiteral("```vault-action\n{\"type\":\"createNote\",,}\n```"))
                    .isEmpty());
        QVERIFY(engine.parseAiFileActions(
                    QStringLiteral("```vault-action\n```json\n{not json\n```\n```"))
                    .isEmpty());
        QVERIFY(engine.parseAiFileActions(QStringLiteral("```vault-action\n")).isEmpty());
    }

    void testParseNoteV2AliasesHeadingsAndAnchors()
    {
        DefaultKnowledgeEngine engine;
        const QString md = QStringLiteral(
            "---\n"
            "title: 主笔记\n"
            "aliases: [AI, 人工智能]\n"
            "tags: [技术]\n"
            "---\n"
            "# 第一节\n"
            "提到 [[目标#小节|别名]] 与 [[目标#小节]] 和 [[#第三节]]。\n"
            "```cpp\n"
            "# 假标题\n"
            "[[假链接#假小节]]\n"
            "```\n"
            "## 第二节\n"
            "行内代码 `# 假标题二` 和 `[[假链接二]]` 忽略。\n"
            "### 第三节 #\n");

        const ParsedNote parsed = engine.parseNote(QStringLiteral("目录/主笔记.md"), md);
        QCOMPARE(parsed.aliases, QStringList({QStringLiteral("AI"), QStringLiteral("人工智能")}));
        QCOMPARE(parsed.headings.size(), 3);
        QCOMPARE(parsed.headings[0].first, 5);
        QCOMPARE(parsed.headings[0].second, QStringLiteral("第一节"));
        QCOMPARE(parsed.headings[1].first, 11);
        QCOMPARE(parsed.headings[1].second, QStringLiteral("第二节"));
        QCOMPARE(parsed.headings[2].first, 13);
        QCOMPARE(parsed.headings[2].second, QStringLiteral("第三节"));

        QCOMPARE(parsed.outgoingLinks.size(), 3);
        QCOMPARE(parsed.outgoingLinks[0].targetTitle, QStringLiteral("目标"));
        QCOMPARE(parsed.outgoingLinks[0].anchor, QStringLiteral("小节"));
        QCOMPARE(parsed.outgoingLinks[0].alias, QStringLiteral("别名"));
        QCOMPARE(parsed.outgoingLinks[0].lineNumber, 6);
        QVERIFY(parsed.outgoingLinks[0].contextSnippet.contains(QStringLiteral("[[目标#小节|别名]]")));
        QVERIFY(parsed.outgoingLinks[0].contextSnippet.size() <= 120);
        QCOMPARE(parsed.outgoingLinks[1].targetTitle, QStringLiteral("目标"));
        QCOMPARE(parsed.outgoingLinks[1].anchor, QStringLiteral("小节"));
        QVERIFY(parsed.outgoingLinks[1].alias.isEmpty());
        QCOMPARE(parsed.outgoingLinks[1].lineNumber, 6);
        QCOMPARE(parsed.outgoingLinks[2].targetTitle, QStringLiteral("主笔记"));
        QCOMPARE(parsed.outgoingLinks[2].anchor, QStringLiteral("第三节"));
        QVERIFY(parsed.outgoingLinks[2].alias.isEmpty());
        QCOMPARE(parsed.outgoingLinks[2].lineNumber, 6);

        const QString blockAliases = QStringLiteral(
            "---\naliases:\n  - 别名一\n  - 别名二\n---\n正文\n");
        const ParsedNote p2 = engine.parseNote(QStringLiteral("B.md"), blockAliases);
        QCOMPARE(p2.aliases, QStringList({QStringLiteral("别名一"), QStringLiteral("别名二")}));
        QVERIFY(p2.headings.isEmpty());
    }

    void testParseSearchQueryOperators()
    {
        DefaultKnowledgeEngine engine;
        const QString raw = QStringLiteral(
            "\"并行 计算\" 图算法 -过时 -\"旧版本\" tag:#算法/图 path:docs/ title:入门 #笔记 #笔记");
        const SearchQuerySpec spec = engine.parseSearchQuery(raw, QStringLiteral("#核心"));
        QCOMPARE(spec.rawQuery, raw);
        QCOMPARE(spec.includeTerms,
                 QStringList({QStringLiteral("并行 计算"), QStringLiteral("图算法")}));
        QCOMPARE(spec.excludeTerms,
                 QStringList({QStringLiteral("过时"), QStringLiteral("旧版本")}));
        QCOMPARE(spec.tagFilters,
                 QStringList({QStringLiteral("算法/图"), QStringLiteral("笔记"),
                              QStringLiteral("核心")}));
        QCOMPARE(spec.pathPrefix, QStringLiteral("docs/"));
        QCOMPARE(spec.titleFilter, QStringLiteral("入门"));
        QVERIFY(!spec.caseSensitive);

        const SearchQuerySpec messy = engine.parseSearchQuery(
            QStringLiteral("- \"空短语\" - tag: path: title: extra"), QStringLiteral("  "));
        QCOMPARE(messy.includeTerms,
                 QStringList({QStringLiteral("空短语"), QStringLiteral("extra")}));
        QVERIFY(messy.excludeTerms.isEmpty());
        QVERIFY(messy.tagFilters.isEmpty());
        QVERIFY(messy.pathPrefix.isEmpty());
        QVERIFY(messy.titleFilter.isEmpty());
    }

    void testComputeGraphLayoutExFiltersAndLocalHops()
    {
        DefaultKnowledgeEngine engine;
        NoteMeta metaA = makeMeta(QStringLiteral("A.md"), {QStringLiteral("算法")});
        metaA.aliases = {QStringLiteral("核心索引")};
        const QVector<NoteMeta> notes{
            metaA, makeMeta(QStringLiteral("B.md")), makeMeta(QStringLiteral("C.md")),
            makeMeta(QStringLiteral("D.md")), makeMeta(QStringLiteral("ISO.md")),
        };
        const QVector<NoteLink> links{
            makeLink(QStringLiteral("A.md"), QStringLiteral("B"), true, QStringLiteral("B.md")),
            makeLink(QStringLiteral("B.md"), QStringLiteral("C"), true, QStringLiteral("C.md")),
            makeLink(QStringLiteral("C.md"), QStringLiteral("D"), true, QStringLiteral("D.md")),
            makeLink(QStringLiteral("A.md"), QStringLiteral("幽灵"), false),
            makeLink(QStringLiteral("A.md"), QStringLiteral("B"), true, QStringLiteral("B.md")),
        };

        GraphFilterOptions options;
        options.showDangling = false;
        const GraphData noDangling = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(noDangling.nodes.size(), 5);
        QCOMPARE(noDangling.edges.size(), 3);

        options.showOrphans = false;
        const GraphData noOrphans = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(noOrphans.nodes.size(), 4);
        for (const GraphNode& node : noOrphans.nodes) {
            QVERIFY(node.id != QStringLiteral("ISO.md"));
            QVERIFY(!node.isDangling);
        }

        options = GraphFilterOptions{};
        options.searchFilter = QStringLiteral("核心索引"); // YAML alias match
        const GraphData filtered = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(filtered.nodes.size(), 1);
        QCOMPARE(filtered.nodes[0].id, QStringLiteral("A.md"));
        QVERIFY(filtered.edges.isEmpty());

        options = GraphFilterOptions{};
        options.centerRelPath = QStringLiteral("A.md");
        options.maxHops = 1;
        const GraphData hop1 = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(hop1.nodes.size(), 3);
        QCOMPARE(hop1.edges.size(), 2);
        for (const GraphNode& node : hop1.nodes) {
            if (node.id == QStringLiteral("A.md")) {
                QVERIFY(std::abs(node.x) < 1e-6 && std::abs(node.y) < 1e-6);
            }
        }

        options.maxHops = 2;
        const GraphData hop2 = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(hop2.nodes.size(), 4);
        options.maxHops = 3;
        const GraphData hop3 = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(hop3.nodes.size(), 5);

        options.maxHops = 0; // clamped to 1
        const GraphData hopDefault = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(hopDefault.nodes.size(), 3);

        options.maxHops = 3;
        const GraphData hop3Again = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(hop3Again.nodes.size(), hop3.nodes.size());
        for (int i = 0; i < hop3.nodes.size(); ++i) {
            QCOMPARE(hop3Again.nodes[i].id, hop3.nodes[i].id);
            QCOMPARE(hop3Again.nodes[i].x, hop3.nodes[i].x);
            QCOMPARE(hop3Again.nodes[i].y, hop3.nodes[i].y);
        }
    }

    void testComputeGraphLayoutEx500NodesBarnesHutPerformance()
    {
        DefaultKnowledgeEngine engine;
        const int n = 500;
        QVector<NoteMeta> notes;
        QVector<NoteLink> links;
        notes.reserve(n);
        links.reserve(n * 3);
        for (int i = 0; i < n; ++i) {
            notes.push_back(makeMeta(QStringLiteral("N%1.md").arg(i, 3, 10, QChar(u'0'))));
        }
        for (int i = 0; i < n; ++i) {
            for (int k = 1; k <= 3; ++k) {
                const int j = (i + k * 7) % n;
                links.push_back(makeLink(notes[i].relPath,
                                         notes[j].title, true, notes[j].relPath));
            }
        }

        const GraphFilterOptions options;
        QElapsedTimer timer;
        timer.start();
        const GraphData graph = engine.computeGraphLayoutEx(notes, links, options);
        const qint64 elapsedMs = timer.elapsed();
        QVERIFY2(elapsedMs < 150,
                 qPrintable(QStringLiteral("500-node layout took %1 ms (limit 150 ms)")
                                .arg(elapsedMs)));
        QCOMPARE(graph.nodes.size(), n);
        QVERIFY(graph.edges.size() > 1000);

        double minPairDistance = 1e9;
        bool outsideLegacyBox = false;
        for (int i = 0; i < graph.nodes.size(); ++i) {
            const GraphNode& a = graph.nodes[i];
            if (a.x < 0.0 || a.x > 1000.0 || a.y < 0.0 || a.y > 700.0) {
                outsideLegacyBox = true;
            }
            for (int j = i + 1; j < graph.nodes.size(); ++j) {
                minPairDistance = std::min(minPairDistance, distance(a, graph.nodes[j]));
            }
        }
        QVERIFY2(outsideLegacyBox, "Unbounded layout should not be clipped to 1000x700");
        QVERIFY2(minPairDistance >= 55.0,
                 qPrintable(QStringLiteral("Minimum node distance was %1").arg(minPairDistance)));

        const GraphData again = engine.computeGraphLayoutEx(notes, links, options);
        QCOMPARE(again.nodes.size(), graph.nodes.size());
        for (int i = 0; i < graph.nodes.size(); ++i) {
            QCOMPARE(again.nodes[i].id, graph.nodes[i].id);
            QCOMPARE(again.nodes[i].x, graph.nodes[i].x);
            QCOMPARE(again.nodes[i].y, graph.nodes[i].y);
        }
    }

    void testLinkMentionInMarkdownAndHoverPreview()
    {
        DefaultKnowledgeEngine engine;
        const QString md = QStringLiteral(
            "---\ntitle: 源笔记\n---\n"
            "今天见到人工智能与 AI 的发展。\n"
            "```\n"
            "人工智能\n"
            "```\n"
            "行内代码 `人工智能` 与已有 [[人工智能]]。\n");
        const QStringList lines = md.split(QChar(u'\n'));

        UnlinkedMention mention;
        mention.lineNumber = 3;
        mention.matchStart = lines[3].indexOf(QStringLiteral("人工智能"));
        mention.matchLength = 4;
        mention.matchedTerm = QStringLiteral("人工智能");
        const QString titleLinked = engine.linkMentionInMarkdown(md, mention,
                                                                 QStringLiteral("人工智能"));
        QVERIFY(titleLinked.contains(QStringLiteral("今天见到[[人工智能]]与 AI 的发展。")));

        UnlinkedMention aliasMention = mention;
        aliasMention.matchStart = lines[3].indexOf(QStringLiteral("AI"));
        aliasMention.matchLength = 2;
        aliasMention.matchedTerm = QStringLiteral("AI");
        const QString aliasLinked = engine.linkMentionInMarkdown(md, aliasMention,
                                                                 QStringLiteral("人工智能"));
        QVERIFY(aliasLinked.contains(QStringLiteral("[[人工智能|AI]]")));

        UnlinkedMention codeMention;
        codeMention.lineNumber = 5;
        codeMention.matchStart = 0;
        codeMention.matchLength = 4;
        codeMention.matchedTerm = QStringLiteral("人工智能");
        QCOMPARE(engine.linkMentionInMarkdown(md, codeMention, QStringLiteral("人工智能")), md);

        UnlinkedMention inlineCodeMention;
        inlineCodeMention.lineNumber = 7;
        inlineCodeMention.matchStart = lines[7].indexOf(QStringLiteral("人工智能"));
        inlineCodeMention.matchLength = 4;
        inlineCodeMention.matchedTerm = QStringLiteral("人工智能");
        QCOMPARE(engine.linkMentionInMarkdown(md, inlineCodeMention, QStringLiteral("人工智能")),
                 md);

        UnlinkedMention existingLinkMention;
        existingLinkMention.lineNumber = 7;
        existingLinkMention.matchStart = lines[7].lastIndexOf(QStringLiteral("人工智能"));
        existingLinkMention.matchLength = 4;
        existingLinkMention.matchedTerm = QStringLiteral("人工智能");
        QCOMPARE(engine.linkMentionInMarkdown(md, existingLinkMention, QStringLiteral("人工智能")),
                 md);

        UnlinkedMention invalidMention = mention;
        invalidMention.lineNumber = 999;
        QCOMPARE(engine.linkMentionInMarkdown(md, invalidMention, QStringLiteral("人工智能")), md);
        UnlinkedMention mismatchedMention = mention;
        mismatchedMention.matchedTerm = QStringLiteral("其他词");
        QCOMPARE(engine.linkMentionInMarkdown(md, mismatchedMention, QStringLiteral("人工智能")),
                 md);

        auto resolve = [](const QString& target) -> QString {
            return target == QStringLiteral("已存在") ? QStringLiteral("已存在.md") : QString();
        };
        const QString hoverSource = QStringLiteral(
            "---\ntitle: 卡片\n---\n"
            "第一段 [[已存在|显示]] 与文字。\n"
            "```\n"
            "这是代码块里的文字不应被劈开\n"
            "```\n"
            "第二段 [[悬空]] 后面的内容足够长用于触发安全截断逻辑。\n");
        const QString hover = engine.toHoverPreviewMarkdown(hoverSource, resolve, 45);
        QVERIFY(!hover.contains(QStringLiteral("title: 卡片")));
        QVERIFY(hover.contains(QStringLiteral("[显示](wikilink://已存在)")));
        QCOMPARE(hover.count(QStringLiteral("```")) % 2, 0);
        QVERIFY(!hover.contains(QStringLiteral("[[已存在")));
        const QString fullHover = engine.toHoverPreviewMarkdown(
            QStringLiteral("短正文 [[已存在]]"), resolve, 500);
        QCOMPARE(fullHover, QStringLiteral("短正文 [已存在](wikilink://已存在)"));
    }

    void testAttachmentEmbedsExcludedFromLinksAndPreservedInPreview()
    {
        DefaultKnowledgeEngine engine;
        const QString md = QStringLiteral(
            "# 图文笔记\n"
            "图片嵌入 ![[assets/Pasted image 1.png|420]] 与 ![[paper.pdf]]。\n"
            "普通双链 [[已存在笔记]] 和笔记嵌入 ![[嵌入小节]]。\n");
        const ParsedNote parsed = engine.parseNote(QStringLiteral("图文笔记.md"), md);
        QCOMPARE(parsed.outgoingLinks.size(), 2);
        QCOMPARE(parsed.outgoingLinks[0].targetTitle, QStringLiteral("已存在笔记"));
        QCOMPARE(parsed.outgoingLinks[1].targetTitle, QStringLiteral("嵌入小节"));

        auto resolve = [](const QString& target) -> QString {
            return target == QStringLiteral("已存在笔记") ? QStringLiteral("已存在笔记.md") : QString();
        };
        const QString preview = engine.toPreviewMarkdown(md, resolve);
        QVERIFY(preview.contains(QStringLiteral("![[assets/Pasted image 1.png|420]]")));
        QVERIFY(preview.contains(QStringLiteral("![[paper.pdf]]")));
        QVERIFY(preview.contains(QStringLiteral("[已存在笔记](wikilink://已存在笔记)")));
        QVERIFY(!preview.contains(QStringLiteral("wikilink://assets/Pasted")));
    }

    void testTemplaterJsAndMove()
    {
        DefaultKnowledgeEngine engine;

        // 1. Ebbinghaus review script matching local 04. 日记模版.md
        const QString dailyTpl = QStringLiteral(
            "---\n"
            "journal-date: <% tp.file.title %>\n"
            "---\n"
            "## 复习区\n"
            "<%*\n"
            "const days = [1, 2, 4, 7, 15, 30];\n"
            "const baseDate = tp.file.title;\n"
            "let reviewList = [];\n"
            "if (/\\d{4}-\\d{2}-\\d{2}/.test(baseDate)) {\n"
            "  days.forEach(day => {\n"
            "    const reviewDate = tp.date.now(\"YYYY-MM-DD\", -day, baseDate);\n"
            "    const linkedNote = `[[${reviewDate}]]`;\n"
            "    reviewList.push(`- [ ] 复习 ${linkedNote} 的内容`);\n"
            "  });\n"
            "  tR += reviewList.join(\"\\n\");\n"
            "}\n"
            "%>\n");
        const auto dailyRes = engine.renderTemplateEx(
            dailyTpl, QStringLiteral("2026-12-29"), QDateTime(QDate(2026, 12, 29), QTime(9, 0)));
        QVERIFY(dailyRes.targetRelPath.isEmpty());
        QVERIFY(!dailyRes.content.contains(QStringLiteral("<%")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("journal-date: 2026-12-29")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("- [ ] 复习 [[2026-12-28]] 的内容")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("- [ ] 复习 [[2026-12-27]] 的内容")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("- [ ] 复习 [[2026-12-25]] 的内容")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("- [ ] 复习 [[2026-12-22]] 的内容")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("- [ ] 复习 [[2026-12-14]] 的内容")));
        QVERIFY(dailyRes.content.contains(QStringLiteral("- [ ] 复习 [[2026-11-29]] 的内容")));

        // 2. tp.file.move auto-archiving template matching local 01. 采集笔记模版.md
        const QString captureTpl = QStringLiteral(
            "---\n"
            "时间: <% tp.date.now(\"YYYY-MM-DD\")%>\n"
            "---\n"
            "<% await tp.file.move (\"/01. 🟣 采集 Grasp/所有采集/\"+tp.file.title) %>\n"
            "# {{title}}\n");
        const auto captureRes = engine.renderTemplateEx(
            captureTpl, QStringLiteral("测试采集"), QDateTime(QDate(2026, 12, 29), QTime(18, 0)));
        QCOMPARE(captureRes.targetRelPath,
                 QStringLiteral("01. 🟣 采集 Grasp/所有采集/测试采集"));
        QVERIFY(!captureRes.content.contains(QStringLiteral("<%")));
        QVERIFY(!captureRes.content.contains(QStringLiteral("tp.file.move")));
        QVERIFY(captureRes.content.contains(QStringLiteral("时间: 2026-12-29")));
        QVERIFY(captureRes.content.contains(QStringLiteral("# 测试采集")));
        QVERIFY(!captureRes.content.contains(QStringLiteral("---\n\n# 测试采集")));
    }

    void graphShowTagsAndForceTuning()
    {
        DefaultKnowledgeEngine engine;
        NoteMeta n1;
        n1.relPath = QStringLiteral("a.md");
        n1.title = QStringLiteral("A");
        n1.tags = {QStringLiteral("项目"), QStringLiteral("Qt")};
        NoteMeta n2;
        n2.relPath = QStringLiteral("b.md");
        n2.title = QStringLiteral("B");
        n2.tags = {QStringLiteral("Qt")};

        GraphFilterOptions withoutTags;
        withoutTags.showTags = false;
        const GraphData g0 = engine.computeGraphLayoutEx({n1, n2}, {}, withoutTags);
        QCOMPARE(g0.nodes.size(), 2);
        QCOMPARE(g0.edges.size(), 0);

        GraphFilterOptions withTags;
        withTags.showTags = true;
        withTags.linkDistance = 1.6;
        withTags.repelStrength = 1.8;
        withTags.centerStrength = 0.8;
        const GraphData g1 = engine.computeGraphLayoutEx({n1, n2}, {}, withTags);
        QCOMPARE(g1.nodes.size(), 4);
        QCOMPARE(g1.edges.size(), 3);
        bool hasMultiTagNote = false;
        bool hasQtTagNode = false;
        for (const GraphNode& node : g1.nodes) {
            if (node.id == QLatin1String("a.md")) {
                hasMultiTagNote = node.tags.contains(QStringLiteral("项目"))
                    && node.tags.contains(QStringLiteral("Qt"));
            }
            if (node.id == QLatin1String("tag:Qt")) {
                hasQtTagNode = true;
                QCOMPARE(node.title, QStringLiteral("#Qt"));
                QCOMPARE(node.degree, 2);
            }
        }
        QVERIFY(hasMultiTagNote);
        QVERIFY(hasQtTagNode);
    }

    void testPhaseDPropertySearchOperators()
    {
        DefaultKnowledgeEngine engine;
        const QString q = QStringLiteral(
            "[评分:>=4] [状态：未整理] -[状态:已整理] -[journal] 关键词");
        const SearchQuerySpec spec = engine.parseSearchQuery(q);
        QCOMPARE(spec.includeTerms, QStringList({QStringLiteral("关键词")}));
        QCOMPARE(spec.propertyFilters.size(), 2);
        QCOMPARE(spec.propertyFilters.at(0), qMakePair(QStringLiteral("评分"), QStringLiteral(">=4")));
        QCOMPARE(spec.propertyFilters.at(1), qMakePair(QStringLiteral("状态"), QStringLiteral("未整理")));
        QCOMPARE(spec.excludedPropertyFilters.size(), 2);
        QCOMPARE(spec.excludedPropertyFilters.at(0), qMakePair(QStringLiteral("状态"), QStringLiteral("已整理")));
        QCOMPARE(spec.excludedPropertyFilters.at(1), qMakePair(QStringLiteral("journal"), QString()));
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
