#include "core/DefaultKnowledgeEngine.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QJSEngine>
#include <QJSValue>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

namespace miniobsidian {
namespace {

constexpr int kSummaryMaxChars = 150;

QString normalizeMarkdown(QString text)
{
    if (text.startsWith(QChar(0xFEFF))) {
        text.remove(0, 1);
    }
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QChar(u'\r'), QChar(u'\n'));
    return text;
}

QString unquote(const QString& value)
{
    if (value.size() >= 2 &&
        ((value.front() == QChar(u'"') && value.back() == QChar(u'"')) ||
         (value.front() == QChar(u'\'') && value.back() == QChar(u'\'')))) {
        return value.mid(1, value.size() - 2);
    }
    return value;
}

struct FrontmatterResult {
    QMap<QString, QString> fields;
    QString body;
    bool found = false;
};

// Only a leading "---" fence closed by "---" or "..." is treated as YAML frontmatter.
FrontmatterResult splitFrontmatter(const QString& markdown)
{
    FrontmatterResult result;
    if (!markdown.startsWith(QStringLiteral("---"))) {
        result.body = markdown;
        return result;
    }

    const int firstNewline = markdown.indexOf(QChar(u'\n'));
    const QString firstLine = firstNewline == -1 ? markdown : markdown.left(firstNewline);
    if (firstLine.trimmed() != QStringLiteral("---")) {
        result.body = markdown;
        return result;
    }

    int pos = firstNewline == -1 ? markdown.size() : firstNewline + 1;
    QStringList fmLines;
    bool closed = false;
    while (pos < markdown.size()) {
        const int nl = markdown.indexOf(QChar(u'\n'), pos);
        const int lineEnd = nl == -1 ? markdown.size() : nl;
        const QString line = markdown.mid(pos, lineEnd - pos);
        const QString trimmed = line.trimmed();
        if (trimmed == QStringLiteral("---") || trimmed == QStringLiteral("...")) {
            closed = true;
            pos = nl == -1 ? markdown.size() : nl + 1;
            break;
        }
        fmLines << line;
        if (nl == -1) {
            pos = markdown.size();
            break;
        }
        pos = nl + 1;
    }

    if (!closed) {
        result.body = markdown;
        return result;
    }

    result.found = true;
    result.body = markdown.mid(pos);

    QString lastKey;
    for (const QString& line : fmLines) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QChar(u'#'))) {
            continue;
        }
        if (trimmed.startsWith(QChar(u'-')) && !lastKey.isEmpty()) {
            const QString item = unquote(trimmed.mid(1).trimmed());
            if (!item.isEmpty()) {
                const QString prev = result.fields.value(lastKey);
                result.fields[lastKey] = prev.isEmpty() ? item : prev + QStringLiteral(", ") + item;
            }
            continue;
        }
        const int colon = trimmed.indexOf(QChar(u':'));
        if (colon <= 0) {
            lastKey.clear();
            continue;
        }
        const QString key = trimmed.left(colon).trimmed();
        QString value = unquote(trimmed.mid(colon + 1).trimmed());
        if (value.startsWith(QChar(u'[')) && value.endsWith(QChar(u']'))) {
            QStringList items = value.mid(1, value.size() - 2).split(QChar(u','), Qt::SkipEmptyParts);
            for (QString& item : items) {
                item = unquote(item.trimmed());
            }
            items.removeAll(QString());
            value = items.join(QStringLiteral(", "));
        }
        result.fields[key] = value;
        lastKey = key;
    }
    return result;
}

struct Span {
    int start = 0;
    int len = 0;
    bool code = false;
};

void appendSpan(QVector<Span>& spans, int start, int len, bool code)
{
    if (len <= 0) {
        return;
    }
    if (!spans.isEmpty() && spans.last().code == code &&
        spans.last().start + spans.last().len == start) {
        spans.last().len += len;
        return;
    }
    spans.push_back({start, len, code});
}

// Classifies fenced code blocks (``` / ~~~) and inline code (`...`) as non-prose,
// so wikilinks and tags inside code are ignored by both parser and preview.
QVector<Span> classifySpans(const QString& text)
{
    QVector<Span> spans;
    bool inFence = false;
    QChar fenceChar;
    int fenceLen = 0;

    int pos = 0;
    while (pos < text.size()) {
        const int nl = text.indexOf(QChar(u'\n'), pos);
        const int lineEnd = nl == -1 ? text.size() : nl;
        const int stride = (nl == -1 ? text.size() : nl + 1) - pos;
        const QString line = text.mid(pos, lineEnd - pos);
        const QString trimmed = line.trimmed();

        if (!inFence) {
            if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
                const QChar ch = trimmed.at(0);
                int count = 0;
                while (count < trimmed.size() && trimmed.at(count) == ch) {
                    ++count;
                }
                if (count >= 3) {
                    inFence = true;
                    fenceChar = ch;
                    fenceLen = count;
                    appendSpan(spans, pos, stride, true);
                    pos += stride;
                    continue;
                }
            }
            int cursor = pos;
            int i = 0;
            while (i < line.size()) {
                if (line.at(i) == QChar(u'`')) {
                    const int close = line.indexOf(QChar(u'`'), i + 1);
                    if (close == -1) {
                        break;
                    }
                    appendSpan(spans, cursor, pos + i - cursor, false);
                    appendSpan(spans, pos + i, close - i + 1, true);
                    cursor = pos + close + 1;
                    i = close + 1;
                } else {
                    ++i;
                }
            }
            appendSpan(spans, cursor, pos + stride - cursor, false);
        } else {
            bool isClosing = false;
            if (trimmed.size() >= fenceLen && trimmed.at(0) == fenceChar) {
                int count = 0;
                while (count < trimmed.size() && trimmed.at(count) == fenceChar) {
                    ++count;
                }
                isClosing = (count == trimmed.size() && count >= fenceLen);
            }
            appendSpan(spans, pos, stride, true);
            if (isClosing) {
                inFence = false;
                fenceChar = QChar();
                fenceLen = 0;
            }
        }
        pos += stride;
    }
    return spans;
}

struct WikiMatch {
    int start = 0;
    int len = 0;
    QString target;   // Title / path before an optional #heading
    QString anchor;   // Optional #heading part
    QString alias;    // Explicit |alias when given
    QString display;  // Alias when given, otherwise target (+ anchor)
    bool selfLink = false; // [[#anchor]] refers to the current note
    bool isEmbed = false;  // ![[...]] embed syntax
};

bool isAttachmentTarget(const QString& rawTarget)
{
    QString clean = rawTarget.trimmed();
    if (const int hash = clean.indexOf(QChar(u'#')); hash >= 0) {
        clean = clean.left(hash).trimmed();
    }
    const int dot = clean.lastIndexOf(QChar(u'.'));
    if (dot < 0 || dot + 1 >= clean.size()) {
        return false;
    }
    const QString ext = clean.mid(dot).toLower();
    static const QSet<QString> kAttachmentExts{
        QStringLiteral(".png"), QStringLiteral(".jpg"), QStringLiteral(".jpeg"),
        QStringLiteral(".gif"), QStringLiteral(".webp"), QStringLiteral(".svg"),
        QStringLiteral(".bmp"), QStringLiteral(".ico"), QStringLiteral(".avif"),
        QStringLiteral(".pdf"), QStringLiteral(".mp3"), QStringLiteral(".mp4"),
        QStringLiteral(".wav"), QStringLiteral(".webm"), QStringLiteral(".m4a"),
        QStringLiteral(".ogg"), QStringLiteral(".docx"), QStringLiteral(".xlsx"),
        QStringLiteral(".pptx"), QStringLiteral(".zip"), QStringLiteral(".csv"),
        QStringLiteral(".xmind"), QStringLiteral(".canvas"), QStringLiteral(".base")
    };
    return kAttachmentExts.contains(ext);
}

// selfTarget enables [[#anchor]] resolution for parseNote(); empty leaves such links untouched.
QVector<WikiMatch> findWikiLinks(const QString& text, const QVector<Span>& spans,
                                 const QString& selfTarget = {})
{
    static const QRegularExpression re(QStringLiteral(R"(\[\[([^\[\]\r\n]+?)\]\])"));
    QVector<WikiMatch> matches;
    for (const Span& span : spans) {
        if (span.code) {
            continue;
        }
        const QString segment = text.mid(span.start, span.len);
        QRegularExpressionMatchIterator it = re.globalMatch(segment);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            QString inner = m.captured(1).trimmed();
            if (inner.isEmpty()) {
                continue;
            }
            const int absStart = static_cast<int>(span.start + m.capturedStart(0));
            const bool isEmbed = (absStart > 0 && text.at(absStart - 1) == QChar(u'!'));
            QString alias;
            const int pipe = inner.indexOf(QChar(u'|'));
            if (pipe != -1) {
                alias = inner.mid(pipe + 1).trimmed();
                inner = inner.left(pipe).trimmed();
            }
            QString anchor;
            const int hash = inner.indexOf(QChar(u'#'));
            if (hash != -1) {
                anchor = inner.mid(hash + 1).trimmed();
                inner = inner.left(hash).trimmed();
            }
            const bool isSelf = inner.isEmpty() && !anchor.isEmpty() && !selfTarget.isEmpty();
            if (inner.isEmpty() && !isSelf) {
                continue;
            }
            QString target = isSelf ? selfTarget : inner;
            QString display = alias;
            if (display.isEmpty()) {
                if (isSelf) {
                    display = target + QChar(u'#') + anchor;
                } else {
                    display = anchor.isEmpty() ? inner : inner + QChar(u'#') + anchor;
                }
            }
            matches.push_back({absStart,
                               static_cast<int>(m.capturedLength(0)),
                               target, anchor, alias, display, isSelf, isEmbed});
        }
    }
    return matches;
}

QStringList findTags(const QString& text, const QVector<Span>& spans)
{
    // #tag must start a line or follow whitespace; avoids headings (##) and URL fragments.
    static const QRegularExpression re(
        QStringLiteral(R"((?:^|(?<=\s))#([\p{L}\p{N}_/-]+)(?!\+))"));
    QStringList tags;
    for (const Span& span : spans) {
        if (span.code) {
            continue;
        }
        const QString segment = text.mid(span.start, span.len);
        QRegularExpressionMatchIterator it = re.globalMatch(segment);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            if (m.capturedStart(0) == 0 && span.start > 0) {
                const QChar before = text.at(span.start - 1);
                if (!before.isSpace()) {
                    continue;
                }
            }
            const QString tag = m.captured(1);
            if (!tags.contains(tag)) {
                tags << tag;
            }
        }
    }
    return tags;
}

QString escapeMarkdownLinkText(const QString& text)
{
    QString out;
    out.reserve(text.size());
    for (QChar c : text) {
        if (c == QChar(u'\\') || c == QChar(u']') || c == QChar(u'[')) {
            out.append(QChar(u'\\'));
        }
        out.append(c);
    }
    return out;
}

QString encodeLinkUrl(const QString& text)
{
    QString out;
    out.reserve(text.size());
    for (QChar c : text) {
        if (c == QChar(u' ')) {
            out += QStringLiteral("%20");
        } else if (c == QChar(u'(')) {
            out += QStringLiteral("%28");
        } else if (c == QChar(u')')) {
            out += QStringLiteral("%29");
        } else {
            out.append(c);
        }
    }
    return out;
}

QString titleFromRelPath(const QString& relPath)
{
    return QFileInfo(relPath).completeBaseName();
}

QString truncateContext(const QString& text, int maxChars)
{
    if (text.size() <= maxChars) {
        return text;
    }
    const QString notice = QStringLiteral("\n...[内容已截断，原文共 %1 字符]").arg(text.size());
    return text.left(qMax(0, maxChars - notice.size())) + notice;
}

// Vault paths must be relative to the vault root, use '/', end with ".md", and never escape it.
bool isValidVaultActionPath(const QString& rawPath)
{
    const QString path = rawPath.trimmed();
    if (path.isEmpty() || path.startsWith(QChar(u'/')) || path.startsWith(QChar(u'\\'))) {
        return false;
    }
    if (path.size() >= 2 && path.at(1) == QChar(u':')) {
        return false;
    }
    if (path.contains(QChar(u'\\')) || !path.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        return false;
    }
    const QStringList parts = path.split(QChar(u'/'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return false;
    }
    for (const QString& part : parts) {
        if (part == QStringLiteral("..")) {
            return false;
        }
    }
    return true;
}

// Extract bodies of all ```vault-action blocks. Tolerates an extra nested ```json
// fence that LLMs sometimes add around the payload.
QStringList extractVaultActionBlocks(const QString& text)
{
    QStringList blocks;
    static const QRegularExpression openRe(
        QStringLiteral("```[ \t]{0,3}vault-action[^\n]*\n?"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fenceRe(
        QStringLiteral("^[ \t]*```([ \t]*[A-Za-z0-9_+-]*)[ \t]*$"));

    int pos = 0;
    while (pos < text.size()) {
        const QRegularExpressionMatch open = openRe.match(text, pos);
        if (!open.hasMatch()) {
            break;
        }
        int lineStart = open.capturedEnd();
        QStringList lines;
        bool innerFenceOpen = false;
        bool closed = false;
        while (lineStart <= text.size()) {
            const int nl = text.indexOf(QChar(u'\n'), lineStart);
            const int lineEnd = nl == -1 ? text.size() : nl;
            QString line = text.mid(lineStart, lineEnd - lineStart);
            if (line.endsWith(QChar(u'\r'))) {
                line.chop(1);
            }
            const QRegularExpressionMatch fence = fenceRe.match(line);
            if (fence.hasMatch()) {
                const QString lang = fence.captured(1).trimmed();
                if (!lang.isEmpty() && !innerFenceOpen) {
                    innerFenceOpen = true; // nested ```json / ```JSON opener
                } else if (innerFenceOpen) {
                    innerFenceOpen = false; // nested fence closer
                } else {
                    closed = true; // outer ```vault-action closer
                    break;
                }
            } else {
                lines.push_back(line);
            }
            if (nl == -1) {
                break;
            }
            lineStart = nl + 1;
        }
        const QString body = lines.join(QChar(u'\n')).trimmed();
        if (!body.isEmpty()) {
            blocks.push_back(body);
        }
        if (!closed) {
            break;
        }
        pos = lineStart;
    }
    return blocks;
}

// Repair common LLM JSON slips: trailing commas before '}' / ']' and raw newlines
// inside string literals, while preserving escaped characters.
QString sanitizeLooseJson(const QString& raw)
{
    QString out;
    out.reserve(raw.size());
    bool inString = false;
    bool escaped = false;
    for (int i = 0; i < raw.size(); ++i) {
        const QChar c = raw.at(i);
        if (inString) {
            if (escaped) {
                escaped = false;
                if (c == QChar(u'\r') || c == QChar(u'\n')) {
                    out += QStringLiteral("\\n");
                    continue;
                }
                out.push_back(c);
                continue;
            }
            if (c == QChar(u'\\')) {
                out.push_back(c);
                escaped = true;
                continue;
            }
            if (c == QChar(u'"')) {
                inString = false;
                out.push_back(c);
                continue;
            }
            if (c == QChar(u'\r') || c == QChar(u'\n')) {
                if (c == QChar(u'\r') && i + 1 < raw.size() && raw.at(i + 1) == QChar(u'\n')) {
                    ++i;
                }
                out += QStringLiteral("\\n");
                continue;
            }
            out.push_back(c);
            continue;
        }
        if (c == QChar(u',')) {
            int j = i + 1;
            while (j < raw.size() && raw.at(j).isSpace()) {
                ++j;
            }
            if (j < raw.size() && (raw.at(j) == QChar(u'}') || raw.at(j) == QChar(u']'))) {
                continue;
            }
        }
        if (c == QChar(u'"')) {
            inString = true;
        }
        out.push_back(c);
    }
    return out;
}

QString normalizeActionType(const QString& raw)
{
    QString out;
    for (const QChar c : raw.trimmed()) {
        if (c.isLetterOrNumber()) {
            out.push_back(c.toLower());
        }
    }
    return out;
}

bool mapActionType(const QString& rawType, AiActionType& outType)
{
    const QString type = normalizeActionType(rawType);
    if (type == QStringLiteral("createnote") || type == QStringLiteral("create")
        || type == QStringLiteral("newnote")) {
        outType = AiActionType::CreateNote;
        return true;
    }
    if (type == QStringLiteral("replacenote") || type == QStringLiteral("replace")
        || type == QStringLiteral("overwritenote") || type == QStringLiteral("overwrite")) {
        outType = AiActionType::ReplaceNote;
        return true;
    }
    if (type == QStringLiteral("appendnote") || type == QStringLiteral("append")) {
        outType = AiActionType::AppendNote;
        return true;
    }
    if (type == QStringLiteral("insertlinks") || type == QStringLiteral("insertlink")
        || type == QStringLiteral("insert") || type == QStringLiteral("addlinks")
        || type == QStringLiteral("addlink")) {
        outType = AiActionType::InsertLinks;
        return true;
    }
    return false;
}

QString detectedAiScene(const QString& userPrompt)
{
    const QString p = userPrompt.trimmed();
    if (p.contains(QStringLiteral("生成索引"))
        || (p.contains(QStringLiteral("索引")) && p.contains(QStringLiteral("生成")))) {
        return QStringLiteral("生成索引");
    }
    if (p.contains(QStringLiteral("推荐双链"))
        || (p.contains(QStringLiteral("双链")) && p.contains(QStringLiteral("推荐")))) {
        return QStringLiteral("推荐双链");
    }
    if (p.contains(QStringLiteral("梳理关联"))
        || (p.contains(QStringLiteral("梳理")) && p.contains(QStringLiteral("关联")))) {
        return QStringLiteral("梳理关联");
    }
    if (p.contains(QStringLiteral("总结"))) {
        return QStringLiteral("总结");
    }
    return {};
}

QStringList splitFrontmatterList(const QString& raw)
{
    QStringList out;
    for (const QString& part : raw.split(QChar(u','), Qt::SkipEmptyParts)) {
        const QString item = unquote(part.trimmed());
        if (!item.isEmpty() && !out.contains(item)) {
            out << item;
        }
    }
    return out;
}

QVector<int> computeLineStarts(const QString& text)
{
    QVector<int> starts{0};
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i) == QChar(u'\n')) {
            starts.push_back(i + 1);
        }
    }
    return starts;
}

int lineIndexOfPos(const QVector<int>& lineStarts, int pos)
{
    auto it = std::upper_bound(lineStarts.cbegin(), lineStarts.cend(), pos);
    return static_cast<int>(std::distance(lineStarts.cbegin(), it)) - 1;
}

bool isCodePosition(int pos, const QVector<Span>& spans)
{
    for (const Span& span : spans) {
        if (span.code && pos >= span.start && pos < span.start + span.len) {
            return true;
        }
    }
    return false;
}

bool nodeMatchesSearchFilter(const GraphNode& node,
                             const QString& needle,
                             const QStringList& aliases)
{
    if (needle.isEmpty()) {
        return true;
    }
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
    if (node.title.contains(needle, cs) || node.relPath.contains(needle, cs)
        || node.primaryTag.contains(needle, cs)) {
        return true;
    }
    for (const QString& alias : aliases) {
        if (alias.contains(needle, cs)) {
            return true;
        }
    }
    for (const QString& tag : node.tags) {
        if (tag.contains(needle, cs)) {
            return true;
        }
    }
    return false;
}

// Shared topology builder for v1 and v2 graph layouts.
GraphData buildGraphTopology(const QVector<NoteMeta>& notes,
                             const QVector<NoteLink>& links,
                             bool undirectedEdgeDedup)
{
    GraphData graph;
    QHash<QString, int> indexOf;

    auto ensureNode = [&](const QString& id, const QString& title, const QString& relPath,
                          const QString& primaryTag, const QStringList& tags, bool dangling) -> int {
        if (indexOf.contains(id)) {
            return indexOf.value(id);
        }
        GraphNode node;
        node.id = id;
        node.title = title;
        node.relPath = relPath;
        node.primaryTag = primaryTag;
        node.tags = tags;
        node.isDangling = dangling;
        indexOf.insert(id, graph.nodes.size());
        graph.nodes.push_back(node);
        return graph.nodes.size() - 1;
    };

    for (const NoteMeta& meta : notes) {
        if (meta.relPath.isEmpty()) {
            continue;
        }
        ensureNode(meta.relPath,
                   meta.title.isEmpty() ? titleFromRelPath(meta.relPath) : meta.title,
                   meta.relPath,
                   meta.tags.isEmpty() ? QString() : meta.tags.first(),
                   meta.tags,
                   false);
    }

    QSet<QString> seenEdges;
    for (const NoteLink& link : links) {
        if (link.sourcePath.isEmpty()) {
            continue;
        }
        const int srcIdx = indexOf.contains(link.sourcePath)
                               ? indexOf.value(link.sourcePath)
                               : ensureNode(link.sourcePath, titleFromRelPath(link.sourcePath),
                                            link.sourcePath, QString(), {}, false);

        int dstIdx = -1;
        bool dangling = false;
        if (link.resolved && !link.targetPath.isEmpty()) {
            const QString targetTitle = indexOf.contains(link.targetPath)
                                            ? graph.nodes[indexOf.value(link.targetPath)].title
                                            : titleFromRelPath(link.targetPath);
            dstIdx = ensureNode(link.targetPath, targetTitle, link.targetPath, QString(), {}, false);
        } else {
            QString title = link.targetTitle.trimmed();
            if (title.isEmpty()) {
                title = titleFromRelPath(link.targetPath);
            }
            if (title.isEmpty()) {
                continue;
            }
            dstIdx = ensureNode(QStringLiteral("dangling:") + title, title, QString(), QString(), {}, true);
            dangling = true;
        }
        if (dstIdx == srcIdx) {
            continue;
        }
        const QString a = graph.nodes[srcIdx].id;
        const QString b = graph.nodes[dstIdx].id;
        const QString edgeKey = undirectedEdgeDedup
                                    ? (a < b ? a + QChar(0x001F) + b : b + QChar(0x001F) + a)
                                    : (a + QChar(0x001F) + b);
        if (seenEdges.contains(edgeKey)) {
            continue;
        }
        seenEdges.insert(edgeKey);

        GraphEdge edge;
        edge.sourceId = a;
        edge.targetId = b;
        edge.isDangling = dangling || graph.nodes[srcIdx].isDangling;
        graph.edges.push_back(edge);
    }
    return graph;
}

void cropLocalSubgraph(GraphData& graph, const QString& centerRelPath, int maxHops)
{
    if (centerRelPath.isEmpty()) {
        return;
    }
    QHash<QString, int> indexOf;
    QHash<QString, QSet<QString>> adjacency;
    for (int i = 0; i < graph.nodes.size(); ++i) {
        indexOf.insert(graph.nodes[i].id, i);
    }
    for (const GraphEdge& edge : graph.edges) {
        adjacency[edge.sourceId].insert(edge.targetId);
        adjacency[edge.targetId].insert(edge.sourceId);
    }
    if (!indexOf.contains(centerRelPath)) {
        graph.nodes.clear();
        graph.edges.clear();
        return;
    }
    QSet<QString> visited{centerRelPath};
    QStringList frontier{centerRelPath};
    const int hops = qBound(1, maxHops, 3);
    for (int hop = 0; hop < hops && !frontier.isEmpty(); ++hop) {
        QStringList nextFrontier;
        for (const QString& current : frontier) {
            for (const QString& neighbor : adjacency.value(current)) {
                if (!visited.contains(neighbor)) {
                    visited.insert(neighbor);
                    nextFrontier << neighbor;
                }
            }
        }
        frontier = nextFrontier;
    }
    QVector<GraphNode> keptNodes;
    for (const GraphNode& node : graph.nodes) {
        if (visited.contains(node.id)) {
            keptNodes.push_back(node);
        }
    }
    QVector<GraphEdge> keptEdges;
    for (const GraphEdge& edge : graph.edges) {
        if (visited.contains(edge.sourceId) && visited.contains(edge.targetId)) {
            keptEdges.push_back(edge);
        }
    }
    graph.nodes = keptNodes;
    graph.edges = keptEdges;
}

// Flat quadtree for Barnes-Hut repulsion approximation (theta = 0.7).
constexpr double kBhTheta = 0.7;
constexpr int kBhMaxDepth = 24;

struct BhCell {
    double cx = 0.0;
    double cy = 0.0;
    double half = 0.0;
    double mass = 0.0;
    double comX = 0.0;
    double comY = 0.0;
    int body = -1;
    bool split = false;
    int child[4] = {-1, -1, -1, -1};
};

class BarnesHutTree {
public:
    explicit BarnesHutTree(int reserveCapacity = 0)
    {
        if (reserveCapacity > 0) {
            m_cells.reserve(static_cast<std::size_t>(reserveCapacity));
        }
    }

    void build(const double* xs, const double* ys, int count, double padding)
    {
        m_xs = xs;
        m_ys = ys;
        m_cells.clear();
        if (count <= 0) {
            return;
        }
        const std::size_t minCap = static_cast<std::size_t>(std::max(16, count * 4));
        if (m_cells.capacity() < minCap) {
            m_cells.reserve(minCap);
        }
        double extent = std::max(1.0, padding);
        for (int i = 0; i < count; ++i) {
            extent = std::max(extent, std::max(std::abs(xs[i]), std::abs(ys[i])) + padding);
        }
        m_cells.push_back(makeCell(0.0, 0.0, extent));
        for (int i = 0; i < count; ++i) {
            placeBody(0, i, 0);
        }
    }

    void forceOn(int body, double strength, double& fx, double& fy) const
    {
        if (!m_cells.empty()) {
            accumulate(m_cells.data(), 0, body, strength, fx, fy);
        }
    }

private:
    static BhCell makeCell(double cx, double cy, double half)
    {
        BhCell cell;
        cell.cx = cx;
        cell.cy = cy;
        cell.half = half;
        return cell;
    }

    static int quadrant(double cx, double cy, double x, double y)
    {
        return (x >= cx ? 1 : 0) | (y >= cy ? 2 : 0);
    }

    static void childBounds(const BhCell& c, int q, double& cx, double& cy, double& half)
    {
        half = c.half * 0.5;
        cx = c.cx + ((q & 1) ? half : -half);
        cy = c.cy + ((q & 2) ? half : -half);
    }

    void addMass(int idx, double x, double y)
    {
        BhCell& c = m_cells[static_cast<std::size_t>(idx)];
        const double newMass = c.mass + 1.0;
        c.comX = (c.comX * c.mass + x) / newMass;
        c.comY = (c.comY * c.mass + y) / newMass;
        c.mass = newMass;
    }

    void placeBody(int idx, int body, int depth)
    {
        const std::size_t uidx = static_cast<std::size_t>(idx);
        addMass(idx, m_xs[body], m_ys[body]);
        if (!m_cells[uidx].split && m_cells[uidx].body == -1) {
            m_cells[uidx].body = body;
            return;
        }
        if (depth >= kBhMaxDepth) {
            return;
        }
        if (!m_cells[uidx].split) {
            const int old = m_cells[uidx].body;
            const double cx = m_cells[uidx].cx;
            const double cy = m_cells[uidx].cy;
            const int q = quadrant(cx, cy, m_xs[old], m_ys[old]);
            double ccx = 0.0, ccy = 0.0, chalf = 0.0;
            childBounds(m_cells[uidx], q, ccx, ccy, chalf);
            m_cells[uidx].body = -1;
            m_cells[uidx].split = true;
            const int newIdx = static_cast<int>(m_cells.size());
            m_cells.push_back(makeCell(ccx, ccy, chalf));
            m_cells[uidx].child[q] = newIdx;
            placeBody(newIdx, old, depth + 1);
        }
        const double cx = m_cells[uidx].cx;
        const double cy = m_cells[uidx].cy;
        const int q = quadrant(cx, cy, m_xs[body], m_ys[body]);
        if (m_cells[uidx].child[q] == -1) {
            double ccx = 0.0, ccy = 0.0, chalf = 0.0;
            childBounds(m_cells[uidx], q, ccx, ccy, chalf);
            const int newIdx = static_cast<int>(m_cells.size());
            m_cells.push_back(makeCell(ccx, ccy, chalf));
            m_cells[uidx].child[q] = newIdx;
        }
        placeBody(m_cells[uidx].child[q], body, depth + 1);
    }

    void accumulate(const BhCell* cells,
                    int idx,
                    int body,
                    double strength,
                    double& fx,
                    double& fy) const
    {
        const BhCell& c = cells[idx];
        if (c.mass <= 0.0) {
            return;
        }
        if (!c.split && c.body == body) {
            return; // self cell
        }
        const double dx = m_xs[body] - c.comX;
        const double dy = m_ys[body] - c.comY;
        const double d2 = dx * dx + dy * dy + 1e-2;
        const double size = 2.0 * c.half;
        if (!c.split || size * size < kBhTheta * kBhTheta * d2) {
            const double d = std::sqrt(d2);
            const double f = strength * c.mass / d2;
            fx += f * dx / d;
            fy += f * dy / d;
            return;
        }
        for (int q = 0; q < 4; ++q) {
            if (c.child[q] != -1) {
                accumulate(cells, c.child[q], body, strength, fx, fy);
            }
        }
    }

    const double* m_xs = nullptr;
    const double* m_ys = nullptr;
    std::vector<BhCell> m_cells;
};

} // namespace

ParsedNote DefaultKnowledgeEngine::parseNote(const QString& relPath, const QString& rawMarkdown) const
{
    const QString text = normalizeMarkdown(rawMarkdown);
    const FrontmatterResult fm = splitFrontmatter(text);
    const QString& body = fm.body;

    ParsedNote parsed;
    parsed.relPath = relPath;
    parsed.title = titleFromRelPath(relPath);
    parsed.frontmatter = fm.fields;
    parsed.summary = body.simplified().left(kSummaryMaxChars);

    auto addTag = [&parsed](const QString& rawTag) {
        const QString tag = rawTag.trimmed();
        if (!tag.isEmpty() && !parsed.tags.contains(tag)) {
            parsed.tags << tag;
        }
    };

    const QString frontmatterTags = fm.fields.value(QStringLiteral("tags"));
    if (!frontmatterTags.isEmpty()) {
        for (const QString& tag : frontmatterTags.split(QChar(u','), Qt::SkipEmptyParts)) {
            addTag(unquote(tag.trimmed()));
        }
    }

    // [v2.0] YAML aliases: supports aliases: [A, B], aliases: A, B and block-list "- A".
    QString rawAliases = fm.fields.value(QStringLiteral("aliases"));
    if (rawAliases.isEmpty()) {
        rawAliases = fm.fields.value(QStringLiteral("alias"));
    }
    parsed.aliases = splitFrontmatterList(rawAliases);

    const QVector<Span> spans = classifySpans(body);
    for (const QString& tag : findTags(body, spans)) {
        addTag(tag);
    }

    const int frontmatterLines = fm.found
                                     ? text.left(text.size() - body.size()).count(QChar(u'\n'))
                                     : 0;
    const QVector<int> lineStarts = computeLineStarts(body);

    // [v2.0] Headings: 0-based document line numbers, ignoring fenced/inline code.
    static const QRegularExpression headingRe(
        QStringLiteral(R"(^(#{1,6})[ \t]+(.+?)[ \t]*#*[ \t]*$)"));
    for (int li = 0; li < lineStarts.size(); ++li) {
        const int start = lineStarts.at(li);
        const int end = li + 1 < lineStarts.size() ? lineStarts.at(li + 1) - 1 : body.size();
        if (isCodePosition(start, spans)) {
            continue;
        }
        const QString line = body.mid(start, end - start);
        const QRegularExpressionMatch m = headingRe.match(line);
        if (!m.hasMatch()) {
            continue;
        }
        QString headingText = m.captured(2).trimmed();
        while (headingText.endsWith(QChar(u'#')) && headingText.size() > 1
               && headingText.at(headingText.size() - 2).isSpace()) {
            headingText.chop(1);
            headingText = headingText.trimmed();
        }
        if (!headingText.isEmpty()) {
            parsed.headings.push_back({frontmatterLines + li, headingText});
        }
    }

    // [v2.0] Every [[target#anchor|alias]] / [[#anchor]] occurrence is kept with exact
    // 0-based lineNumber and <=120-char contextSnippet; no naive target-based dedup.
    // Attachment embeds (![[img.png]], ![[doc.pdf]]) are excluded from note links/graph.
    for (const WikiMatch& match : findWikiLinks(body, spans, parsed.title)) {
        if (match.isEmbed && isAttachmentTarget(match.target)) {
            continue;
        }
        const int bodyLine = std::max(0, lineIndexOfPos(lineStarts, match.start));
        const int start = lineStarts.at(bodyLine);
        const int end = bodyLine + 1 < lineStarts.size()
                            ? lineStarts.at(bodyLine + 1) - 1
                            : body.size();
        const QString snippet = body.mid(start, end - start).trimmed().left(120);

        NoteLink link;
        link.sourcePath = relPath;
        link.targetTitle = match.target;
        link.alias = match.alias;
        link.anchor = match.anchor;
        link.lineNumber = frontmatterLines + bodyLine;
        link.contextSnippet = snippet;
        link.targetPath.clear(); // Core has no vault index; Data module resolves this field.
        link.resolved = false;
        parsed.outgoingLinks.push_back(link);
    }
    return parsed;
}

QString DefaultKnowledgeEngine::toPreviewMarkdown(
    const QString& rawMarkdown,
    const std::function<QString(const QString&)>& resolveTarget) const
{
    const QString text = normalizeMarkdown(rawMarkdown);
    const FrontmatterResult fm = splitFrontmatter(text);
    const QString& body = fm.body;
    const QVector<Span> spans = classifySpans(body);
    const QVector<WikiMatch> matches = findWikiLinks(body, spans,
                                                     fm.fields.value(QStringLiteral("title")));

    QString out;
    out.reserve(body.size() + matches.size() * 24);
    int cursor = 0;
    for (const WikiMatch& match : matches) {
        if (match.isEmbed) {
            continue;
        }
        out += QStringView(body).mid(cursor, match.start - cursor);

        // Existing target -> [alias](wikilink://target)
        // Dangling target -> [alias](wikilink://target?dangling=1)
        bool dangling = false;
        if (resolveTarget) {
            dangling = resolveTarget(match.target).trimmed().isEmpty();
        }
        QString url = QStringLiteral("wikilink://") + encodeLinkUrl(match.target);
        if (dangling) {
            url += QStringLiteral("?dangling=1");
        }
        if (!match.anchor.isEmpty()) {
            url += QChar(u'#') + encodeLinkUrl(match.anchor);
        }
        out += QChar(u'[') + escapeMarkdownLinkText(match.display) +
               QStringLiteral("](") + url + QChar(u')');
        cursor = match.start + match.len;
    }
    out += QStringView(body).mid(cursor);
    return out;
}

RefactorResult DefaultKnowledgeEngine::refactorSelection(const QString& sourceContent,
                                                         int selStart,
                                                         int selLength,
                                                         const QString& newTitle) const
{
    RefactorResult res;
    res.newNoteTitle = newTitle.trimmed();
    res.insertedWikilink = QStringLiteral("[[%1]]").arg(res.newNoteTitle);
    res.updatedSourceContent = sourceContent;

    if (selStart < 0 || selLength <= 0 || selStart >= sourceContent.size()) {
        return res;
    }
    const int end = static_cast<int>(std::min(qsizetype(selStart + selLength),
                                              sourceContent.size()));
    res.newNoteContent = sourceContent.mid(selStart, end - selStart);
    if (!res.newNoteTitle.isEmpty()) {
        res.updatedSourceContent.replace(selStart, end - selStart, res.insertedWikilink);
    }
    return res;
}

QString DefaultKnowledgeEngine::renderTemplate(const QString& templateContent,
                                               const QString& title,
                                               const QDateTime& now) const
{
    return renderTemplateEx(templateContent, title, now).content;
}

TemplateRenderResult DefaultKnowledgeEngine::renderTemplateEx(const QString& templateContent,
                                                              const QString& title,
                                                              const QDateTime& now) const
{
    TemplateRenderResult result;
    QString out = templateContent;
    out.replace(QStringLiteral("{{title}}"), title);
    out.replace(QStringLiteral("{{date}}"), now.toString(QStringLiteral("yyyy-MM-dd")));
    out.replace(QStringLiteral("{{time}}"), now.toString(QStringLiteral("HH:mm")));
    out.replace(QStringLiteral("{{datetime}}"), now.toString(QStringLiteral("yyyy-MM-dd HH:mm")));

    if (!out.contains(QStringLiteral("<%"))) {
        result.content = out;
        return result;
    }

    QJSEngine js;
    QJSValue global = js.globalObject();
    global.setProperty(QStringLiteral("__title"), title);
    global.setProperty(QStringLiteral("__movedPath"), QString());
    QJSValue nowParts = js.newObject();
    nowParts.setProperty(QStringLiteral("y"), now.date().year());
    nowParts.setProperty(QStringLiteral("M"), now.date().month());
    nowParts.setProperty(QStringLiteral("d"), now.date().day());
    nowParts.setProperty(QStringLiteral("H"), now.time().hour());
    nowParts.setProperty(QStringLiteral("m"), now.time().minute());
    nowParts.setProperty(QStringLiteral("s"), now.time().second());
    global.setProperty(QStringLiteral("__nowParts"), nowParts);

    static const QString kTemplaterBootstrap = QStringLiteral(R"JS(
var tp = {
    file: {
        title: __title,
        move: function(targetPath) {
            __movedPath = (targetPath === undefined || targetPath === null) ? "" : String(targetPath);
            return "";
        }
    },
    date: {
        now: function(format, offset, reference, referenceFormat) {
            var fmt = (format && String(format).length > 0) ? String(format) : "YYYY-MM-DD";
            var dt = new Date(__nowParts.y, __nowParts.M - 1, __nowParts.d,
                              __nowParts.H, __nowParts.m, __nowParts.s);
            if (reference !== undefined && reference !== null && String(reference).length > 0) {
                var m = /(\d{4})[-/.](\d{1,2})[-/.](\d{1,2})(?:[T\s](\d{1,2}):(\d{1,2})(?::(\d{1,2}))?)?/
                    .exec(String(reference));
                if (m) {
                    dt = new Date(
                        parseInt(m[1], 10),
                        parseInt(m[2], 10) - 1,
                        parseInt(m[3], 10),
                        m[4] ? parseInt(m[4], 10) : __nowParts.H,
                        m[5] ? parseInt(m[5], 10) : __nowParts.m,
                        m[6] ? parseInt(m[6], 10) : __nowParts.s
                    );
                }
            }
            if (offset !== undefined && offset !== null && offset !== "") {
                var n = Number(offset);
                if (!isNaN(n) && isFinite(n)) {
                    dt.setDate(dt.getDate() + Math.trunc(n));
                }
            }
            function pad2(v) { return v < 10 ? ("0" + v) : String(v); }
            var map = {
                YYYY: String(dt.getFullYear()),
                YY: String(dt.getFullYear()).slice(-2),
                MM: pad2(dt.getMonth() + 1),
                M: String(dt.getMonth() + 1),
                DD: pad2(dt.getDate()),
                D: String(dt.getDate()),
                HH: pad2(dt.getHours()),
                H: String(dt.getHours()),
                mm: pad2(dt.getMinutes()),
                m: String(dt.getMinutes()),
                ss: pad2(dt.getSeconds()),
                s: String(dt.getSeconds())
            };
            return fmt.replace(/YYYY|YY|MM|M|DD|D|HH|H|mm|m|ss|s/g, function(tok) {
                return map[tok];
            });
        }
    }
};
)JS");
    js.evaluate(kTemplaterBootstrap);

    static const QRegularExpression awaitRe(QStringLiteral(R"(\bawait\s+)"));
    QString rendered;
    rendered.reserve(out.size());
    int pos = 0;
    while (pos < out.size()) {
        const int open = out.indexOf(QStringLiteral("<%"), pos);
        if (open < 0) {
            rendered.append(QStringView(out).mid(pos));
            break;
        }
        const int close = out.indexOf(QStringLiteral("%>"), open + 2);
        if (close < 0) {
            rendered.append(QStringView(out).mid(pos));
            break;
        }

        rendered.append(QStringView(out).mid(pos, open - pos));

        QString body = out.mid(open + 2, close - (open + 2));
        bool isExec = false;
        if (body.startsWith(QLatin1Char('*'))) {
            isExec = true;
            body.remove(0, 1);
        }
        if (body.startsWith(QLatin1Char('-')) || body.startsWith(QLatin1Char('_'))) {
            body.remove(0, 1);
        }
        if (body.endsWith(QLatin1Char('-')) || body.endsWith(QLatin1Char('_'))) {
            const QString withoutLast = body.left(body.size() - 1);
            if (!withoutLast.endsWith(QLatin1Char('-'))) {
                body = withoutLast;
            }
        }
        body = body.trimmed();
        body.replace(awaitRe, QString());

        QString replacement;
        bool evalSucceeded = false;
        if (!body.isEmpty()) {
            const QString script = isExec
                ? QStringLiteral("(function() { var tR = \"\";\n%1\n; return tR; })()").arg(body)
                : QStringLiteral("(function() { return (%1); })()").arg(body);
            const QJSValue val = js.evaluate(script);
            if (!val.isError()) {
                evalSucceeded = true;
                if (!val.isUndefined() && !val.isNull()) {
                    replacement = val.toString();
                }
            } else {
                replacement = out.mid(open, (close + 2) - open);
            }
        } else {
            evalSucceeded = true;
        }

        int nextPos = close + 2;
        if (evalSucceeded && replacement.isEmpty()) {
            // If this silent tag (such as tp.file.move) sits alone on its own line, drop the line break.
            int lineStart = rendered.lastIndexOf(QLatin1Char('\n'));
            lineStart = (lineStart < 0) ? 0 : (lineStart + 1);
            bool onlySpacesBefore = true;
            for (int k = lineStart; k < rendered.size(); ++k) {
                if (rendered.at(k) != QLatin1Char(' ') && rendered.at(k) != QLatin1Char('\t')) {
                    onlySpacesBefore = false;
                    break;
                }
            }
            int afterIdx = nextPos;
            while (afterIdx < out.size()
                   && (out.at(afterIdx) == QLatin1Char(' ')
                       || out.at(afterIdx) == QLatin1Char('\t')
                       || out.at(afterIdx) == QLatin1Char('\r'))) {
                ++afterIdx;
            }
            if (onlySpacesBefore && (afterIdx == out.size() || out.at(afterIdx) == QLatin1Char('\n'))) {
                rendered.truncate(lineStart);
                nextPos = (afterIdx < out.size() && out.at(afterIdx) == QLatin1Char('\n'))
                    ? (afterIdx + 1)
                    : afterIdx;
            }
        } else {
            rendered.append(replacement);
        }
        pos = nextPos;
    }

    result.content = rendered;
    QString moved = global.property(QStringLiteral("__movedPath")).toString().trimmed();
    moved.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (moved.startsWith(QLatin1Char('/'))) {
        moved.remove(0, 1);
    }
    if (!moved.isEmpty()) {
        result.targetRelPath = moved;
    }
    return result;
}

GraphData DefaultKnowledgeEngine::computeGraphLayout(const QVector<NoteMeta>& notes,
                                                       const QVector<NoteLink>& links,
                                                       const QString& centerRelPath,
                                                       int maxHops,
                                                       const QSizeF& canvasSize) const
{
    GraphData graph = buildGraphTopology(notes, links, false);
    cropLocalSubgraph(graph, centerRelPath, maxHops);

    QHash<QString, int> indexOf;
    for (int i = 0; i < graph.nodes.size(); ++i) {
        indexOf.insert(graph.nodes[i].id, i);
    }

    QHash<QString, QSet<QString>> neighbors;
    for (const GraphEdge& edge : graph.edges) {
        neighbors[edge.sourceId].insert(edge.targetId);
        neighbors[edge.targetId].insert(edge.sourceId);
    }
    for (GraphNode& node : graph.nodes) {
        node.degree = neighbors.value(node.id).size();
    }

    const int count = graph.nodes.size();
    if (count == 0) {
        return graph;
    }
    const double w = canvasSize.width() > 0.0 ? canvasSize.width() : 1000.0;
    const double h = canvasSize.height() > 0.0 ? canvasSize.height() : 700.0;
    const double cx = w * 0.5;
    const double cy = h * 0.5;
    if (count == 1) {
        graph.nodes[0].x = cx;
        graph.nodes[0].y = cy;
        return graph;
    }

    // Deterministic ring initialization: high-degree notes near the center.
    QVector<int> order(count);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&graph](int a, int b) {
        if (graph.nodes[a].degree != graph.nodes[b].degree) {
            return graph.nodes[a].degree > graph.nodes[b].degree;
        }
        return graph.nodes[a].id < graph.nodes[b].id;
    });

    graph.nodes[order[0]].x = cx;
    graph.nodes[order[0]].y = cy;
    const double shortSide = std::min(w, h);
    int placed = 1;
    for (int ring = 1; placed < count; ++ring) {
        const int capacity = 6 * ring;
        const double radius = std::min(shortSide * 0.42, ring * shortSide * 0.16);
        const double phase = ring * 0.5235987755982988; // 30 degrees per ring
        for (int slot = 0; slot < capacity && placed < count; ++slot) {
            const double angle = 2.0 * M_PI * slot / capacity + phase;
            const int nodeIndex = order[placed++];
            graph.nodes[nodeIndex].x = cx + radius * std::cos(angle);
            graph.nodes[nodeIndex].y = cy + radius * std::sin(angle);
        }
    }

    // Force-directed refinement with deterministic, bounded steps.
    const double margin = std::min(48.0, shortSide * 0.08);
    const double minDist = qBound(30.0, shortSide / (std::sqrt(double(count)) * 1.7), 96.0);
    const double idealLen = qBound(minDist * 1.6, shortSide * 0.22, 180.0);
    const double repulsion = minDist * minDist * 0.9;
    const double spring = 0.035;
    const double gravity = 0.012;
    const double damping = 0.82;
    QVector<double> vx(count, 0.0);
    QVector<double> vy(count, 0.0);

    for (int iter = 0; iter < 240; ++iter) {
        for (int i = 0; i < count; ++i) {
            for (int j = i + 1; j < count; ++j) {
                double dx = graph.nodes[i].x - graph.nodes[j].x;
                double dy = graph.nodes[i].y - graph.nodes[j].y;
                double d2 = dx * dx + dy * dy;
                if (d2 < 1e-6) {
                    dx = 0.001 * ((i % 7) - 3);
                    dy = 0.001 * ((j % 7) - 3);
                    d2 = dx * dx + dy * dy;
                    if (d2 < 1e-6) {
                        dx = 0.001;
                        dy = 0.0;
                        d2 = dx * dx;
                    }
                }
                const double d = std::sqrt(d2);
                const double f = repulsion / d2;
                const double fx = f * dx / d;
                const double fy = f * dy / d;
                vx[i] += fx;
                vy[i] += fy;
                vx[j] -= fx;
                vy[j] -= fy;
            }
        }
        for (const GraphEdge& edge : graph.edges) {
            const int a = indexOf.value(edge.sourceId, -1);
            const int b = indexOf.value(edge.targetId, -1);
            if (a < 0 || b < 0) {
                continue;
            }
            const double dx = graph.nodes[b].x - graph.nodes[a].x;
            const double dy = graph.nodes[b].y - graph.nodes[a].y;
            const double d = std::max(1e-3, std::sqrt(dx * dx + dy * dy));
            const double f = (d - idealLen) * spring;
            const double fx = f * dx / d;
            const double fy = f * dy / d;
            vx[a] += fx;
            vy[a] += fy;
            vx[b] -= fx;
            vy[b] -= fy;
        }
        for (int i = 0; i < count; ++i) {
            vx[i] = qBound(-12.0, (vx[i] + (cx - graph.nodes[i].x) * gravity) * damping, 12.0);
            vy[i] = qBound(-12.0, (vy[i] + (cy - graph.nodes[i].y) * gravity) * damping, 12.0);
            graph.nodes[i].x = qBound(margin, graph.nodes[i].x + vx[i], w - margin);
            graph.nodes[i].y = qBound(margin, graph.nodes[i].y + vy[i], h - margin);
        }
    }

    // Collision relaxation guarantees a visible gap between nodes.
    for (int pass = 0; pass < 80; ++pass) {
        bool moved = false;
        for (int i = 0; i < count; ++i) {
            for (int j = i + 1; j < count; ++j) {
                double dx = graph.nodes[i].x - graph.nodes[j].x;
                double dy = graph.nodes[i].y - graph.nodes[j].y;
                double d = std::sqrt(dx * dx + dy * dy);
                if (d >= minDist) {
                    continue;
                }
                if (d < 1e-6) {
                    const double angle = 2.0 * M_PI * double(i * count + j) / double(count * count);
                    dx = std::cos(angle);
                    dy = std::sin(angle);
                    d = 1.0;
                }
                const double push = (minDist - d) * 0.5;
                const double ux = dx / d;
                const double uy = dy / d;
                graph.nodes[i].x += ux * push;
                graph.nodes[i].y += uy * push;
                graph.nodes[j].x -= ux * push;
                graph.nodes[j].y -= uy * push;
                moved = true;
            }
        }
        for (GraphNode& node : graph.nodes) {
            node.x = qBound(margin, node.x, w - margin);
            node.y = qBound(margin, node.y, h - margin);
        }
        if (!moved) {
            break;
        }
    }
    return graph;
}

QString DefaultKnowledgeEngine::buildApiSystemPrompt(const AiRequest& request) const
{
    QString prompt;
    prompt += QStringLiteral(
        "你是嵌在 MiniObsidian 本地知识库中的 AI 协作者（类似 Claudian）。"
        "遵循「本地知识库事实优先」原则：回答必须基于下方提供的笔记内容，"
        "不得编造不存在的笔记或事实；资料不足时请明确说明。\n\n");

    prompt += QStringLiteral(
        "【写入沙箱约束】\n"
        "1. 所有目标路径必须是相对知识库根目录的合法 .md 路径，使用正斜杠 \"/\"，"
        "严禁 \"..\"、绝对路径、盘符或 UNC 路径。\n"
        "2. 只允许读写当前笔记及其 1 跳关联笔记，或新建被双链引用的笔记；"
        "不得修改知识库之外的任何文件。\n");
    if (!request.vaultRootPath.trimmed().isEmpty()) {
        prompt += QStringLiteral("当前知识库根目录（仅作定位参考，输出路径仍须相对该根目录）：%1\n")
                      .arg(request.vaultRootPath.trimmed());
    }
    prompt += QChar(u'\n');

    prompt += QStringLiteral("【当前笔记】\n");
    if (!request.activeNote.meta.relPath.trimmed().isEmpty()) {
        const QString title = request.activeNote.meta.title.isEmpty()
                                  ? titleFromRelPath(request.activeNote.meta.relPath)
                                  : request.activeNote.meta.title;
        prompt += QStringLiteral("路径：%1\n标题：%2\n正文：\n%3\n\n")
                      .arg(request.activeNote.meta.relPath.trimmed(),
                           title,
                           truncateContext(request.activeNote.content, 6000));
    } else {
        prompt += QStringLiteral("（未打开当前笔记）\n\n");
    }

    if (!request.linkedNotes.isEmpty()) {
        prompt += QStringLiteral("【1 跳关联笔记】\n");
        for (const NoteDocument& linked : request.linkedNotes) {
            if (linked.meta.relPath.trimmed().isEmpty()) {
                continue;
            }
            prompt += QStringLiteral("- 路径：%1\n  正文：\n%2\n")
                          .arg(linked.meta.relPath.trimmed(),
                               truncateContext(linked.content, 2500));
        }
        prompt += QChar(u'\n');
    }

    if (!request.extraNotes.isEmpty()) {
        prompt += QStringLiteral("【额外检索片段】\n");
        for (const NoteDocument& extra : request.extraNotes) {
            if (extra.meta.relPath.trimmed().isEmpty()) {
                continue;
            }
            prompt += QStringLiteral("- 路径：%1\n  片段：\n%2\n")
                          .arg(extra.meta.relPath.trimmed(),
                               truncateContext(extra.content, 1500));
        }
        prompt += QChar(u'\n');
    }

    const QString scene = detectedAiScene(request.userPrompt);
    if (!scene.isEmpty()) {
        static const QHash<QString, QString> sceneGuidance = {
            {QStringLiteral("总结"),
             QStringLiteral(
                 "优先仅以文字输出结构化总结；确需落盘时用 create_note 新建总结笔记，"
                 "禁止 replace_note 覆盖原笔记。")},
            {QStringLiteral("推荐双链"),
             QStringLiteral(
                 "优先使用 insert_links 或 append_note 在原笔记末尾追加 [[目标]] 双链；"
                 "严禁 replace_note 整篇覆盖原笔记；悬空目标可另用 create_note 新建。")},
            {QStringLiteral("梳理关联"),
             QStringLiteral(
                 "基于当前笔记与 1 跳关联笔记输出关联脉络，并优先用 append_note 追加"
                 "「关联整理」小节，保留原文不变；仅在用户明确要求重写时才用 replace_note。")},
            {QStringLiteral("生成索引"),
             QStringLiteral(
                 "使用 create_note 新建索引笔记，以 Markdown 列表与 [[双链]] 组织条目；"
                 "禁止删除或覆盖任何已有笔记，且索引路径需满足沙箱约束。")},
        };
        prompt += QStringLiteral("【本次任务场景：%1】\n%2\n\n")
                      .arg(scene, sceneGuidance.value(scene));
    }

    prompt += QStringLiteral(
        "【四类常见场景的标准做法】\n"
        "1. 总结：默认只回复结构化总结，不改动磁盘笔记；如用户要求保存，用 create_note "
        "新建「总结」类笔记，不得用 replace_note 覆盖原笔记。\n"
        "2. 推荐双链：优先 insert_links 或 append_note，在原文末尾追加 [[目标]] / "
        "[[目标|别名]] 形式的双链，禁止整篇替换原笔记；被引用但不存在的笔记可另用 "
        "create_note 新建。\n"
        "3. 梳理关联：基于当前笔记与 1 跳关联笔记整理出关联脉络，优先 append_note "
        "追加「关联整理」小节，不改动原有段落；只有用户明确要求重写时才允许 replace_note。\n"
        "4. 生成索引：使用 create_note 新建索引笔记（如 \"索引/知识库索引.md\"），"
        "用 Markdown 标题与列表承载 [[双链]] 条目，禁止删除或覆盖任何已有笔记。\n\n");

    prompt += QStringLiteral(
        "【内容保护与结构约束】\n"
        "1. 最小改动原则：尽量保留原笔记内容、YAML frontmatter、标题层级与已有双链，"
        "不擅自删改正文；除用户明确要求重写外，不使用 replace_note。\n"
        "2. insert_links / append_note 的 content 只写需要插入或追加的片段，不要重复粘贴整篇原文。\n"
        "3. create_note 的 content 必须是完整 Markdown 笔记；目标路径不得与现有笔记冲突。\n"
        "4. JSON 必须合法：字符串换行用 \\n 转义，不要出现尾逗号，不要在 ```vault-action "
        "块内再嵌套 ```json 包裹。\n\n");

    prompt += QStringLiteral(
        "【文件改动输出协议】\n"
        "当需要新建或修改笔记时，在回复末尾附带一个或多个标准 ```vault-action 代码块，"
        "每块内含合法 JSON（单个对象 {...} 或对象数组 [...]）：\n"
        "```json\n"
        "{\n"
        "  \"type\": \"create_note | replace_note | append_note | insert_links\",\n"
        "  \"targetRelPath\": \"相对路径/笔记名.md\",\n"
        "  \"description\": \"一句话说明改动\",\n"
        "  \"content\": \"完整 Markdown 内容或要追加的段落/双链\"\n"
        "}\n"
        "```\n"
        "type 含义：create_note 新建笔记；replace_note 用 content 整体替换目标笔记；"
        "append_note 在目标笔记末尾追加 content；insert_links 向目标笔记插入双链内容。\n"
        "targetRelPath 必须满足沙箱约束；content 不得为空。\n\n"
        "标准示例一（推荐双链 / 梳理关联，保留原文仅追加片段）：\n"
        "```vault-action\n"
        "{\n"
        "  \"type\": \"insert_links\",\n"
        "  \"targetRelPath\": \"笔记/当前笔记.md\",\n"
        "  \"description\": \"在文末追加相关双链\",\n"
        "  \"content\": \"\\n## 相关笔记\\n- [[关联一]]\\n- [[关联二|别名]]\\n\"\n"
        "}\n"
        "```\n"
        "标准示例二（生成索引，新建笔记）：\n"
        "```vault-action\n"
        "{\n"
        "  \"type\": \"create_note\",\n"
        "  \"targetRelPath\": \"索引/知识库索引.md\",\n"
        "  \"description\": \"按主题生成知识库索引\",\n"
        "  \"content\": \"# 知识库索引\\n\\n- [[笔记/当前笔记.md|当前笔记]]\\n\"\n"
        "}\n"
        "```\n");
    return prompt;
}

QVector<AiFileAction> DefaultKnowledgeEngine::parseAiFileActions(const QString& aiResponseText) const
{
    QVector<AiFileAction> actions;

    auto parseObject = [&actions](const QJsonValue& value) {
        if (!value.isObject()) {
            return;
        }
        const QJsonObject obj = value.toObject();
        AiActionType actionType;
        if (!mapActionType(obj.value(QStringLiteral("type")).toString(), actionType)) {
            return;
        }

        QString targetRelPath = obj.value(QStringLiteral("targetRelPath")).toString().trimmed();
        if (targetRelPath.isEmpty()) {
            targetRelPath = obj.value(QStringLiteral("targetPath")).toString().trimmed();
        }
        QString content = obj.value(QStringLiteral("content")).toString();
        if (content.isEmpty()) {
            content = obj.value(QStringLiteral("body")).toString();
        }
        if (!isValidVaultActionPath(targetRelPath) || content.trimmed().isEmpty()) {
            return;
        }
        AiFileAction action;
        action.type = actionType;
        action.targetRelPath = targetRelPath;
        action.content = content;
        action.description = obj.value(QStringLiteral("description")).toString().trimmed();
        actions.push_back(action);
    };

    const QStringList blocks = extractVaultActionBlocks(aiResponseText);
    for (const QString& block : blocks) {
        const QString candidate = sanitizeLooseJson(block);
        QJsonParseError parseError{};
        const QJsonDocument doc = QJsonDocument::fromJson(candidate.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || doc.isNull()) {
            continue;
        }
        if (doc.isObject()) {
            parseObject(doc.object());
        } else if (doc.isArray()) {
            for (const QJsonValue& value : doc.array()) {
                parseObject(value);
            }
        }
    }
    return actions;
}

SearchQuerySpec DefaultKnowledgeEngine::parseSearchQuery(const QString& rawQuery,
                                                         const QString& extraTagFilter) const
{
    SearchQuerySpec spec;
    spec.rawQuery = rawQuery.trimmed();
    const QString text = spec.rawQuery;
    const int n = text.size();

    auto appendUnique = [](QStringList& list, const QString& value) {
        if (!value.isEmpty() && !list.contains(value)) {
            list << value;
        }
    };
    auto cleanTag = [](QString tag) {
        tag = tag.trimmed();
        while (tag.startsWith(QChar(u'#'))) {
            tag.remove(0, 1);
        }
        return tag.trimmed();
    };

    int i = 0;
    while (i < n) {
        while (i < n && text.at(i).isSpace()) {
            ++i;
        }
        if (i >= n) {
            break;
        }
        bool negated = false;
        if (text.at(i) == QChar(u'-') && i + 1 < n && !text.at(i + 1).isSpace()) {
            negated = true;
            ++i;
        }
        QString token;
        const QChar ch = text.at(i);
        if (ch == QChar(u'"') || ch == QChar(u'\'') || ch == QChar(u'[')) {
            const QChar closing = (ch == QChar(u'[')) ? QChar(u']') : ch;
            const int close = text.indexOf(closing, i + 1);
            const int end = close == -1 ? n : close;
            if (ch == QChar(u'[')) {
                const QString inner = text.mid(i + 1, end - i - 1).trimmed();
                i = close == -1 ? n : close + 1;
                if (!inner.isEmpty()) {
                    const int asciiColon = inner.indexOf(QChar(u':'));
                    const int fullColon = inner.indexOf(QChar(0xFF1A));
                    const int colon = (asciiColon > 0 && (fullColon <= 0 || asciiColon < fullColon))
                        ? asciiColon
                        : fullColon;
                    const QString key = (colon > 0 ? inner.left(colon) : inner).trimmed();
                    QString val = (colon > 0 ? inner.mid(colon + 1) : QString()).trimmed();
                    if (val.size() >= 2 && ((val.startsWith('"') && val.endsWith('"'))
                                            || (val.startsWith('\'') && val.endsWith('\'')))) {
                        val = val.mid(1, val.size() - 2);
                    }
                    if (!key.isEmpty()) {
                        if (negated) {
                            spec.excludedPropertyFilters.push_back(qMakePair(key, val));
                        } else {
                            spec.propertyFilters.push_back(qMakePair(key, val));
                        }
                        continue;
                    }
                }
                token = inner;
            } else {
                token = text.mid(i + 1, end - i - 1).trimmed();
                i = close == -1 ? n : close + 1;
            }
        } else {
            const int start = i;
            while (i < n && !text.at(i).isSpace()) {
                ++i;
            }
            token = text.mid(start, i - start);
        }
        if (token.isEmpty() || token == QStringLiteral("-")) {
            continue;
        }

        if (!negated && token.size() >= 3 && token.startsWith(QChar(u'/')) && token.endsWith(QChar(u'/'))) {
            spec.useRegex = true;
            appendUnique(spec.includeTerms, token.mid(1, token.size() - 2));
            continue;
        }

        if (!negated) {
            const int colon = token.indexOf(QChar(u':'));
            if (colon > 0) {
                const QString prefix = token.left(colon).trimmed().toLower();
                const QString value = token.mid(colon + 1).trimmed();
                if (prefix == QStringLiteral("tag") && !value.isEmpty()) {
                    appendUnique(spec.tagFilters, cleanTag(value));
                    continue;
                }
                if (prefix == QStringLiteral("path") && !value.isEmpty()) {
                    spec.pathPrefix = value;
                    continue;
                }
                if (prefix == QStringLiteral("title") && !value.isEmpty()) {
                    spec.titleFilter = value;
                    continue;
                }
                if (prefix == QStringLiteral("tag") || prefix == QStringLiteral("path")
                    || prefix == QStringLiteral("title")) {
                    continue; // empty operator value: safely ignored
                }
            }
            if (token.startsWith(QChar(u'#')) && token.size() > 1) {
                appendUnique(spec.tagFilters, cleanTag(token));
                continue;
            }
        }
        if (negated) {
            appendUnique(spec.excludeTerms, token);
        } else {
            appendUnique(spec.includeTerms, token);
        }
    }
    appendUnique(spec.tagFilters, cleanTag(extraTagFilter));
    return spec;
}

GraphData DefaultKnowledgeEngine::computeGraphLayoutEx(const QVector<NoteMeta>& notes,
                                                       const QVector<NoteLink>& links,
                                                       const GraphFilterOptions& options) const
{
    GraphData graph = buildGraphTopology(notes, links, true);
    QHash<QString, QStringList> aliasesByPath;
    for (const NoteMeta& meta : notes) {
        if (!meta.relPath.isEmpty() && !meta.aliases.isEmpty()) {
            aliasesByPath.insert(meta.relPath, meta.aliases);
        }
    }

    auto refreshDegrees = [&graph]() {
        QHash<QString, QSet<QString>> neighbors;
        for (const GraphEdge& edge : graph.edges) {
            neighbors[edge.sourceId].insert(edge.targetId);
            neighbors[edge.targetId].insert(edge.sourceId);
        }
        for (GraphNode& node : graph.nodes) {
            node.degree = neighbors.value(node.id).size();
        }
    };

    // 1) Search filter on title / relPath / primary tag / YAML aliases.
    const QString needle = options.searchFilter.trimmed();
    if (!needle.isEmpty()) {
        QVector<GraphNode> keptNodes;
        QSet<QString> keptIds;
        for (const GraphNode& node : graph.nodes) {
            if (nodeMatchesSearchFilter(node, needle, aliasesByPath.value(node.relPath))) {
                keptNodes.push_back(node);
                keptIds.insert(node.id);
            }
        }
        graph.nodes = keptNodes;
        QVector<GraphEdge> keptEdges;
        for (const GraphEdge& edge : graph.edges) {
            if (keptIds.contains(edge.sourceId) && keptIds.contains(edge.targetId)) {
                keptEdges.push_back(edge);
            }
        }
        graph.edges = keptEdges;
    }

    // 2) Dangling toggle.
    if (!options.showDangling) {
        QSet<QString> dropped;
        QVector<GraphNode> keptNodes;
        for (const GraphNode& node : graph.nodes) {
            if (node.isDangling) {
                dropped.insert(node.id);
            } else {
                keptNodes.push_back(node);
            }
        }
        graph.nodes = keptNodes;
        QVector<GraphEdge> keptEdges;
        for (const GraphEdge& edge : graph.edges) {
            if (!dropped.contains(edge.sourceId) && !dropped.contains(edge.targetId)) {
                keptEdges.push_back(edge);
            }
        }
        graph.edges = keptEdges;
    }

    refreshDegrees();

    // 3) Orphan toggle.
    if (!options.showOrphans) {
        QVector<GraphNode> keptNodes;
        for (const GraphNode& node : graph.nodes) {
            if (node.degree > 0) {
                keptNodes.push_back(node);
            }
        }
        graph.nodes = keptNodes;
    }

    // 3.5) Optional virtual tag cluster nodes (tag:<name>)
    if (options.showTags) {
        QHash<QString, QStringList> noteTagsByPath;
        noteTagsByPath.reserve(notes.size());
        for (const NoteMeta& meta : notes) {
            if (!meta.relPath.isEmpty() && !meta.tags.isEmpty()) {
                noteTagsByPath.insert(meta.relPath, meta.tags);
            }
        }
        QHash<QString, int> tagNodeIdx;
        const QVector<GraphNode> noteSnapshot = graph.nodes;
        for (const GraphNode& node : noteSnapshot) {
            if (node.isDangling || node.relPath.isEmpty()) {
                continue;
            }
            for (const QString& rawTag : noteTagsByPath.value(node.relPath)) {
                const QString tag = rawTag.trimmed();
                if (tag.isEmpty()) {
                    continue;
                }
                const QString tagId = QStringLiteral("tag:") + tag;
                if (!tagNodeIdx.contains(tagId)) {
                    GraphNode tagNode;
                    tagNode.id = tagId;
                    tagNode.title = QLatin1Char('#') + tag;
                    tagNode.primaryTag = tag;
                    tagNode.tags = {tag};
                    tagNode.isDangling = false;
                    tagNodeIdx.insert(tagId, graph.nodes.size());
                    graph.nodes.push_back(tagNode);
                }
                graph.edges.push_back(GraphEdge{node.id, tagId, false});
            }
        }
    }

    // 4) Local 1..3-hop subgraph around centerRelPath.
    cropLocalSubgraph(graph, options.centerRelPath, options.maxHops);
    refreshDegrees();

    const int count = graph.nodes.size();
    if (count == 0) {
        return graph;
    }
    QHash<QString, int> indexOf;
    for (int i = 0; i < count; ++i) {
        indexOf.insert(graph.nodes[i].id, i);
    }
    QVector<int> edgeA;
    QVector<int> edgeB;
    edgeA.reserve(graph.edges.size());
    edgeB.reserve(graph.edges.size());
    for (const GraphEdge& edge : graph.edges) {
        const int a = indexOf.value(edge.sourceId, -1);
        const int b = indexOf.value(edge.targetId, -1);
        if (a >= 0 && b >= 0 && a != b) {
            edgeA.push_back(a);
            edgeB.push_back(b);
        }
    }

    // Unbounded adaptive scale centered at (0, 0): no 1000x700 clipping wall.
    const double distScale = qBound(0.3, options.linkDistance, 3.0);
    const double repelScale = qBound(0.2, options.repelStrength, 4.0);
    const double centerScale = qBound(0.1, options.centerStrength, 5.0);
    const double minDist = 60.0;
    const double idealLen = (110.0 + 8.0 * std::sqrt(double(count))) * distScale;
    const double repulsion = idealLen * idealLen * 0.75 * repelScale;
    const double spring = 0.055;
    const double gravity = 0.0035 * centerScale;
    const double damping = 0.78;
    const bool localMode = !options.centerRelPath.isEmpty();
    const int pinned = localMode ? indexOf.value(options.centerRelPath, -1) : -1;

    QVector<int> order(count);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&graph](int a, int b) {
        if (graph.nodes[a].degree != graph.nodes[b].degree) {
            return graph.nodes[a].degree > graph.nodes[b].degree;
        }
        return graph.nodes[a].id < graph.nodes[b].id;
    });

    QVector<double> xs(count, 0.0);
    QVector<double> ys(count, 0.0);
    double* px = xs.data();
    double* py = ys.data();

    if (localMode && pinned >= 0) {
        std::rotate(order.begin(), std::find(order.begin(), order.end(), pinned),
                    std::find(order.begin(), order.end(), pinned) + 1);
        px[order[0]] = 0.0;
        py[order[0]] = 0.0;

        QHash<QString, QSet<QString>> adjacency;
        for (const GraphEdge& edge : graph.edges) {
            adjacency[edge.sourceId].insert(edge.targetId);
            adjacency[edge.targetId].insert(edge.sourceId);
        }
        QHash<QString, int> hopOf;
        const QString centerId = graph.nodes[pinned].id;
        hopOf.insert(centerId, 0);
        QStringList frontier{centerId};
        const int maxH = qBound(1, options.maxHops, 3);
        for (int hop = 1; hop <= maxH && !frontier.isEmpty(); ++hop) {
            QStringList nextFrontier;
            for (const QString& current : frontier) {
                for (const QString& neighbor : adjacency.value(current)) {
                    if (!hopOf.contains(neighbor)) {
                        hopOf.insert(neighbor, hop);
                        nextFrontier << neighbor;
                    }
                }
            }
            frontier = nextFrontier;
        }
        QMap<int, QVector<int>> byHop;
        for (int k = 1; k < count; ++k) {
            const int idx = order.at(k);
            byHop[hopOf.value(graph.nodes[idx].id, maxH)].push_back(idx);
        }
        for (auto it = byHop.constBegin(); it != byHop.constEnd(); ++it) {
            const int hop = it.key();
            const QVector<int>& group = it.value();
            const double radius = idealLen * (1.3 + 0.9 * (hop - 1));
            for (int slot = 0; slot < group.size(); ++slot) {
                const double angle = 2.0 * M_PI * slot / group.size() + hop * 0.5235987755982988;
                const int idx = group.at(slot);
                px[idx] = radius * std::cos(angle);
                py[idx] = radius * std::sin(angle);
            }
        }
    } else {
        const double ringStep = minDist * 1.1;
        px[order[0]] = 0.0;
        py[order[0]] = 0.0;
        int placed = 1;
        for (int ring = 1; placed < count; ++ring) {
            const int capacity = 6 * ring;
            const double radius = ring * ringStep;
            const double phase = ring * 0.5235987755982988;
            for (int slot = 0; slot < capacity && placed < count; ++slot) {
                const double angle = 2.0 * M_PI * slot / capacity + phase;
                const int idx = order[placed++];
                px[idx] = radius * std::cos(angle);
                py[idx] = radius * std::sin(angle);
            }
        }
    }

    // Deterministic force-directed refinement with simulated-annealing cooling:
    // Barnes-Hut (theta = 0.7) for N > 60, exact pairwise repulsion otherwise.
    const bool useBh = count > 60;
    const int iterations = useBh ? 40 : 180;
    const double maxStep = 24.0;
    BarnesHutTree tree(useBh ? count * 4 : 0);
    QVector<double> fxVec(count, 0.0);
    QVector<double> fyVec(count, 0.0);
    QVector<double> vx(count, 0.0);
    QVector<double> vy(count, 0.0);
    double* pfx = fxVec.data();
    double* pfy = fyVec.data();
    double* pvx = vx.data();
    double* pvy = vy.data();
    const int edgeCount = edgeA.size();
    const int* peA = edgeA.constData();
    const int* peB = edgeB.constData();

    for (int iter = 0; iter < iterations; ++iter) {
        std::fill(pfx, pfx + count, 0.0);
        std::fill(pfy, pfy + count, 0.0);
        if (useBh) {
            tree.build(px, py, count, idealLen);
            for (int i = 0; i < count; ++i) {
                double fx = 0.0;
                double fy = 0.0;
                tree.forceOn(i, repulsion, fx, fy);
                pfx[i] += fx;
                pfy[i] += fy;
            }
        } else {
            for (int i = 0; i < count; ++i) {
                for (int j = i + 1; j < count; ++j) {
                    double dx = px[i] - px[j];
                    double dy = py[i] - py[j];
                    double d2 = dx * dx + dy * dy + 1e-2;
                    if (d2 < 1e-4) {
                        dx = 0.001 * ((i % 7) - 3);
                        dy = 0.001 * ((j % 7) - 3);
                        d2 = dx * dx + dy * dy + 1e-2;
                    }
                    const double f = repulsion / d2;
                    const double fx = f * dx / std::sqrt(d2);
                    const double fy = f * dy / std::sqrt(d2);
                    pfx[i] += fx;
                    pfy[i] += fy;
                    pfx[j] -= fx;
                    pfy[j] -= fy;
                }
            }
        }
        for (int e = 0; e < edgeCount; ++e) {
            const int a = peA[e];
            const int b = peB[e];
            const double dx = px[b] - px[a];
            const double dy = py[b] - py[a];
            const double d = std::max(1e-2, std::sqrt(dx * dx + dy * dy));
            const double f = (d - idealLen) * spring;
            const double fx = f * dx / d;
            const double fy = f * dy / d;
            pfx[a] += fx;
            pfy[a] += fy;
            pfx[b] -= fx;
            pfy[b] -= fy;
        }
        const double progress = double(iter) / double(iterations);
        const double temp = maxStep * (1.0 - 0.85 * progress);
        double maxDisp = 0.0;
        for (int i = 0; i < count; ++i) {
            if (i == pinned) {
                px[i] = 0.0;
                py[i] = 0.0;
                pvx[i] = 0.0;
                pvy[i] = 0.0;
                continue;
            }
            pvx[i] = pvx[i] * 0.65 + (pfx[i] - px[i] * gravity) * damping;
            pvy[i] = pvy[i] * 0.65 + (pfy[i] - py[i] * gravity) * damping;
            const double speed = std::hypot(pvx[i], pvy[i]);
            if (speed > temp) {
                const double s = temp / speed;
                pvx[i] *= s;
                pvy[i] *= s;
            }
            px[i] += pvx[i];
            py[i] += pvy[i];
            maxDisp = std::max(maxDisp, std::min(speed, temp));
        }
        if (iter >= 10 && maxDisp < 0.25) {
            break;
        }
    }

    // Pre-allocated flat linked-list spatial hash grid (zero per-pass heap allocations).
    int tableSize = 16;
    while (tableSize < count * 4) {
        tableSize <<= 1;
    }
    const uint32_t mask = static_cast<uint32_t>(tableSize - 1);
    auto bucketSlot = [mask](int gx, int gy) -> uint32_t {
        return ((static_cast<uint32_t>(gx) * 73856093u)
                ^ (static_cast<uint32_t>(gy) * 19349663u)) & mask;
    };
    std::vector<int> head(static_cast<std::size_t>(tableSize), -1);
    std::vector<int> next(static_cast<std::size_t>(count), -1);
    std::vector<int> cellX(static_cast<std::size_t>(count));
    std::vector<int> cellY(static_cast<std::size_t>(count));
    const double invMinDist = 1.0 / minDist;
    const double minDistSq = minDist * minDist;

    const int maxPasses = useBh ? 120 : 80;
    for (int pass = 0; pass < maxPasses; ++pass) {
        std::fill(head.begin(), head.end(), -1);
        for (int i = 0; i < count; ++i) {
            const int gx = static_cast<int>(std::floor(px[i] * invMinDist));
            const int gy = static_cast<int>(std::floor(py[i] * invMinDist));
            cellX[static_cast<std::size_t>(i)] = gx;
            cellY[static_cast<std::size_t>(i)] = gy;
            const uint32_t slot = bucketSlot(gx, gy);
            next[static_cast<std::size_t>(i)] = head[slot];
            head[slot] = i;
        }
        double maxMove = 0.0;
        for (int i = 0; i < count; ++i) {
            const int gx = cellX[static_cast<std::size_t>(i)];
            const int gy = cellY[static_cast<std::size_t>(i)];
            for (int ox = -1; ox <= 1; ++ox) {
                for (int oy = -1; oy <= 1; ++oy) {
                    const uint32_t slot = bucketSlot(gx + ox, gy + oy);
                    for (int j = head[slot]; j != -1; j = next[static_cast<std::size_t>(j)]) {
                        if (j <= i) {
                            continue;
                        }
                        double dx = px[i] - px[j];
                        double dy = py[i] - py[j];
                        double d2 = dx * dx + dy * dy;
                        if (d2 >= minDistSq) {
                            continue;
                        }
                        double d = std::sqrt(d2);
                        if (d < 1e-4) {
                            const double angle =
                                2.0 * M_PI * double(i * count + j) / double(count * count + 1);
                            dx = std::cos(angle);
                            dy = std::sin(angle);
                            d = 1.0;
                        }
                        const double overlap = minDist - d;
                        const double ux = dx / d;
                        const double uy = dy / d;
                        if (i == pinned) {
                            px[j] -= ux * overlap;
                            py[j] -= uy * overlap;
                        } else if (j == pinned) {
                            px[i] += ux * overlap;
                            py[i] += uy * overlap;
                        } else {
                            px[i] += ux * overlap * 0.5;
                            py[i] += uy * overlap * 0.5;
                            px[j] -= ux * overlap * 0.5;
                            py[j] -= uy * overlap * 0.5;
                        }
                        maxMove = std::max(maxMove, overlap);
                    }
                }
            }
        }
        if (maxMove < 0.05) {
            break;
        }
    }

    for (int i = 0; i < count; ++i) {
        graph.nodes[i].x = px[i];
        graph.nodes[i].y = py[i];
    }
    return graph;
}

QString DefaultKnowledgeEngine::linkMentionInMarkdown(const QString& rawMarkdown,
                                                      const UnlinkedMention& mention,
                                                      const QString& targetTitle) const
{
    const QString target = targetTitle.trimmed();
    if (target.isEmpty() || mention.lineNumber < 0 || mention.matchStart < 0
        || mention.matchLength <= 0 || mention.matchedTerm.isEmpty()) {
        return rawMarkdown;
    }
    const QString text = normalizeMarkdown(rawMarkdown);
    const QVector<int> lineStarts = computeLineStarts(text);
    if (mention.lineNumber >= lineStarts.size()) {
        return rawMarkdown;
    }
    const int lineStart = lineStarts.at(mention.lineNumber);
    const int lineEnd = mention.lineNumber + 1 < lineStarts.size()
                            ? lineStarts.at(mention.lineNumber + 1) - 1
                            : text.size();
    const int absStart = lineStart + mention.matchStart;
    const int absEnd = absStart + mention.matchLength;
    if (absEnd > lineEnd || text.mid(absStart, mention.matchLength) != mention.matchedTerm) {
        return rawMarkdown;
    }

    const QVector<Span> spans = classifySpans(text);
    if (isCodePosition(absStart, spans) || isCodePosition(absEnd - 1, spans)) {
        return rawMarkdown;
    }
    for (const WikiMatch& match : findWikiLinks(text, spans)) {
        if (absStart < match.start + match.len && absEnd > match.start) {
            return rawMarkdown; // already inside an existing [[...]]
        }
    }
    const int openBefore = text.lastIndexOf(QStringLiteral("[["), absStart);
    if (openBefore != -1 && text.indexOf(QStringLiteral("]]"), openBefore) > absEnd) {
        return rawMarkdown;
    }

    const QString replacement = (mention.matchedTerm.trimmed() == target)
                                    ? QStringLiteral("[[%1]]").arg(target)
                                    : QStringLiteral("[[%1|%2]]").arg(target, mention.matchedTerm);
    QString out = text;
    out.replace(absStart, mention.matchLength, replacement);
    return out;
}

QString DefaultKnowledgeEngine::toHoverPreviewMarkdown(
    const QString& rawMarkdown,
    const std::function<QString(const QString&)>& resolveTarget,
    int maxChars) const
{
    if (maxChars <= 0) {
        return {};
    }
    const QString text = normalizeMarkdown(rawMarkdown);
    const FrontmatterResult fm = splitFrontmatter(text);
    const QString& body = fm.body;
    if (body.size() <= maxChars) {
        return toPreviewMarkdown(body, resolveTarget);
    }

    const QVector<Span> spans = classifySpans(body);
    const QVector<WikiMatch> links =
        findWikiLinks(body, spans, fm.fields.value(QStringLiteral("title")));
    QVector<QPair<int, int>> forbidden;
    for (const Span& span : spans) {
        if (span.code) {
            forbidden.push_back({span.start, span.start + span.len});
        }
    }
    for (const WikiMatch& link : links) {
        forbidden.push_back({link.start, link.start + link.len});
    }
    std::sort(forbidden.begin(), forbidden.end(),
              [](const QPair<int, int>& a, const QPair<int, int>& b) {
                  return a.first < b.first;
              });

    int cut = maxChars;
    for (const QPair<int, int>& interval : forbidden) {
        if (cut <= interval.first) {
            break;
        }
        if (cut < interval.second) {
            cut = interval.first;
        }
    }
    const int lineStart = body.lastIndexOf(QChar(u'\n'), cut - 1) + 1;
    if (cut - lineStart >= 40) {
        cut = lineStart;
    }
    return toPreviewMarkdown(body.left(cut), resolveTarget);
}

} // namespace miniobsidian
