#include "core/DefaultKnowledgeEngine.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <cmath>
#include <numeric>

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
    QString display;  // Alias when given, otherwise target (+ anchor)
};

QVector<WikiMatch> findWikiLinks(const QString& text, const QVector<Span>& spans)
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
            if (inner.isEmpty()) {
                continue;
            }
            QString display = alias;
            if (display.isEmpty()) {
                display = anchor.isEmpty() ? inner : inner + QChar(u'#') + anchor;
            }
            matches.push_back({static_cast<int>(span.start + m.capturedStart(0)),
                               static_cast<int>(m.capturedLength(0)),
                               inner, anchor, display});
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
            addTag(tag);
        }
    }

    const QVector<Span> spans = classifySpans(body);
    for (const QString& tag : findTags(body, spans)) {
        addTag(tag);
    }

    QStringList seenTargets;
    for (const WikiMatch& match : findWikiLinks(body, spans)) {
        if (seenTargets.contains(match.target)) {
            continue;
        }
        seenTargets << match.target;

        NoteLink link;
        link.sourcePath = relPath;
        link.targetTitle = match.target;
        link.alias = (match.display == match.target) ? QString() : match.display;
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
    const QString body = splitFrontmatter(text).body;
    const QVector<Span> spans = classifySpans(body);
    const QVector<WikiMatch> matches = findWikiLinks(body, spans);

    QString out;
    out.reserve(body.size() + matches.size() * 24);
    int cursor = 0;
    for (const WikiMatch& match : matches) {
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
    QString out = templateContent;
    out.replace(QStringLiteral("{{title}}"), title);
    out.replace(QStringLiteral("{{date}}"), now.toString(QStringLiteral("yyyy-MM-dd")));
    out.replace(QStringLiteral("{{time}}"), now.toString(QStringLiteral("HH:mm")));
    out.replace(QStringLiteral("{{datetime}}"), now.toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    return out;
}

GraphData DefaultKnowledgeEngine::computeGraphLayout(const QVector<NoteMeta>& notes,
                                                       const QVector<NoteLink>& links,
                                                       const QString& centerRelPath,
                                                       int maxHops,
                                                       const QSizeF& canvasSize) const
{
    GraphData graph;
    QHash<QString, int> indexOf;

    auto ensureNode = [&](const QString& id, const QString& title, const QString& relPath,
                          const QString& primaryTag, bool dangling) -> int {
        if (indexOf.contains(id)) {
            return indexOf.value(id);
        }
        GraphNode node;
        node.id = id;
        node.title = title;
        node.relPath = relPath;
        node.primaryTag = primaryTag;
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
                                            link.sourcePath, QString(), false);

        int dstIdx = -1;
        bool dangling = false;
        if (link.resolved && !link.targetPath.isEmpty()) {
            const QString targetTitle = indexOf.contains(link.targetPath)
                                            ? graph.nodes[indexOf.value(link.targetPath)].title
                                            : titleFromRelPath(link.targetPath);
            dstIdx = ensureNode(link.targetPath, targetTitle, link.targetPath, QString(), false);
        } else {
            QString title = link.targetTitle.trimmed();
            if (title.isEmpty()) {
                title = titleFromRelPath(link.targetPath);
            }
            if (title.isEmpty()) {
                continue;
            }
            dstIdx = ensureNode(QStringLiteral("dangling:") + title, title, QString(), QString(), true);
            dangling = true;
        }
        if (dstIdx == srcIdx) {
            continue;
        }
        const QString edgeKey = graph.nodes[srcIdx].id + QChar(0x001F) + graph.nodes[dstIdx].id;
        if (seenEdges.contains(edgeKey)) {
            continue;
        }
        seenEdges.insert(edgeKey);

        GraphEdge edge;
        edge.sourceId = graph.nodes[srcIdx].id;
        edge.targetId = graph.nodes[dstIdx].id;
        edge.isDangling = dangling || graph.nodes[srcIdx].isDangling;
        graph.edges.push_back(edge);
    }

    // Local N-hop subgraph when a center note is specified.
    if (!centerRelPath.isEmpty()) {
        if (!indexOf.contains(centerRelPath)) {
            return {};
        }
        QHash<QString, QSet<QString>> adjacency;
        for (const GraphEdge& edge : graph.edges) {
            adjacency[edge.sourceId].insert(edge.targetId);
            adjacency[edge.targetId].insert(edge.sourceId);
        }
        QSet<QString> visited{centerRelPath};
        QStringList frontier{centerRelPath};
        const int hops = qMax(1, maxHops);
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
        indexOf.clear();
        for (int i = 0; i < graph.nodes.size(); ++i) {
            indexOf.insert(graph.nodes[i].id, i);
        }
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

} // namespace miniobsidian
