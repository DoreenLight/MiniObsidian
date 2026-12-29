#include "MarkdownRewrite.h"

#include <QRegularExpression>

namespace miniobsidian::rewrite {
namespace {
using Regex = QRegularExpression;

// Keep original offsets, including CRLF. An unterminated header is not safe to edit.
qsizetype bodyStart(const QString& text)
{
    static const Regex begin(R"(\A---[ \t]*\r?\n)");
    static const Regex end(R"((?m)^(?:---|\.\.\.)[ \t]*\r?(?:\n|\z))");
    const auto opening = begin.match(text);
    if (!opening.hasMatch())
        return 0;
    const auto closing = end.match(text, opening.capturedEnd());
    return closing.hasMatch() ? closing.capturedEnd() : -1;
}

// Replace only the selected capture. The original line endings, quotes and aliases survive.
template<class Replacement>
QString replaceMatches(const QString& input, const Regex& pattern, Replacement replacement)
{
    QString result;
    qsizetype cursor = 0;
    auto matches = pattern.globalMatch(input);
    while (matches.hasNext()) {
        const auto m = matches.next();
        result += QStringView(input).sliced(cursor, m.capturedStart(1) - cursor);
        result += replacement(m.captured(1));
        cursor = m.capturedEnd(1);
    }
    return result + input.mid(cursor);
}

template<class Edit>
QString editBody(const QString& body, Edit edit, bool maskCode = false)
{
    // A fence closes only with the same marker and at least as many characters.
    static const Regex fence(R"((?m)^[ \t]*(`{3,}|~{3,})[^\n]*(?:\n|\z))");
    static const Regex inlineCode(R"((?<!`)(`+)(?!`)[\s\S]*?(?<!`)\1(?!`))");
    auto code = [maskCode](QString text) {
        if (maskCode)
            for (auto& ch : text)
                if (ch != '\n')
                    ch = ' ';
        return text;
    };
    QString out;
    auto prose = [&](const QString& block) {
        qsizetype cursor = 0;
        auto matches = inlineCode.globalMatch(block);
        while (matches.hasNext()) {
            const auto m = matches.next();
            out += edit(block.mid(cursor, m.capturedStart() - cursor));
            out += code(m.captured());
            cursor = m.capturedEnd();
        }
        out += edit(block.mid(cursor));
    };
    qsizetype cursor = 0;
    while (cursor < body.size()) {
        const auto open = fence.match(body, cursor);
        if (!open.hasMatch())
            break;
        prose(body.mid(cursor, open.capturedStart() - cursor));
        const auto marker = open.captured(1);
        const Regex close(QStringLiteral(R"((?m)^[ \t]*%1{%2,}[ \t]*\r?(?:\n|\z))")
                              .arg(marker.front()).arg(marker.size()));
        const auto end = close.match(body, open.capturedEnd());
        cursor = end.hasMatch() ? end.capturedEnd() : body.size();
        out += code(body.mid(open.capturedStart(), cursor - open.capturedStart()));
    }
    prose(body.mid(cursor));
    return out;
}

QString editYaml(QString header, const QString& oldTag, const QString& newTag)
{
    static const Regex key(R"(^tags[ \t]*:[ \t]*)");
    static const Regex item(R"(^[ \t]*-[ \t]+)");
    static const Regex token(R"((?:^|,|\[)[ \t]*(['"]?#?[\p{L}\p{N}_/-]+['"]?)(?=[ \t]*(?:,|\]|\r?$)))");
    auto lines = header.split('\n');
    bool inList = false;
    for (auto& line : lines) {
        const auto trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith('#'))
            continue;
        auto match = key.match(line);
        if (match.hasMatch())
            inList = true;
        else if (inList)
            match = item.match(line);
        if (!match.hasMatch()) {
            inList = false;
            continue;
        }
        const auto start = match.capturedEnd();
        const auto comment = line.indexOf(Regex(R"([ \t]+#)"), start);
        const auto end = comment < 0 ? line.size() : comment;
        line = line.left(start) + replaceMatches(line.mid(start, end - start), token,
            [&](QString value) {
                auto name = value;
                name.remove('\'').remove('"').remove('#');
                if (name == oldTag)
                    value.replace(value.indexOf(oldTag), oldTag.size(), newTag);
                return value;
            }) + line.mid(end);
    }
    return lines.join('\n');
}
} // namespace

// Keep UTF-16 positions identical to the editor while hiding non-prose spans.
QString proseMask(const QString& text)
{
    const auto start = bodyStart(text);
    if (start < 0)
        return {};
    QString header = text.left(start);
    for (auto& ch : header)
        if (ch != '\n')
            ch = ' ';
    return header + editBody(text.mid(start), [](QString part) {
        static const Regex wiki(R"(\[\[[^\r\n]*?\]\])");
        auto matches = wiki.globalMatch(part);
        while (matches.hasNext()) {
            const auto m = matches.next();
            part.replace(m.capturedStart(), m.capturedLength(), QString(m.capturedLength(), ' '));
        }
        return part;
    }, true);
}

QString links(QString text, const QHash<QString, QString>& targets)
{
    const auto start = bodyStart(text);
    if (start < 0)
        return text;
    static const Regex wiki(R"((?<!\\)\[\[[ \t]*([^#|\[\]\r\n]+?)[ \t]*(?:#[^|\[\]\r\n]*)?(?:\|[^\[\]\r\n]*)?\]\])");
    return text.left(start) + editBody(text.mid(start), [&](const QString& part) {
        return replaceMatches(part, wiki, [&](const QString& name) { return targets.value(name, name); });
    });
}

QString tags(QString text, const QString& oldTag, const QString& newTag)
{
    const auto start = bodyStart(text);
    if (start < 0)
        return text;
    static const Regex tag(R"((?<!\S)#([\p{L}\p{N}_/-]+))");
    return editYaml(text.left(start), oldTag, newTag) + editBody(text.mid(start), [&](const QString& part) {
        return replaceMatches(part, tag, [&](const QString& name) { return name == oldTag ? newTag : name; });
    });
}

QString summary(const QString& text)
{
    return text.mid(qMax<qsizetype>(0, bodyStart(text))).simplified().left(150);
}
} // namespace miniobsidian::rewrite
