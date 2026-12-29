#include "ui/MarkdownHighlighter.h"

#include <QFont>
#include <QRegularExpression>
#include <QTextDocument>

namespace miniobsidian {

MarkdownHighlighter::MarkdownHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
    setTheme(ThemeColors::darkTheme());
}

void MarkdownHighlighter::setTheme(const ThemeColors& colors)
{
    m_heading = QTextCharFormat();
    m_heading.setForeground(colors.titleColor());
    m_heading.setFontWeight(QFont::DemiBold);

    m_code = QTextCharFormat();
    m_code.setForeground(colors.dark ? QColor(0xde, 0xd3, 0xff) : QColor(0x5b, 0x21, 0xb6));
    m_code.setBackground(colors.dark ? QColor(0x27, 0x27, 0x2b) : QColor(0xef, 0xec, 0xe6));

    m_fence = m_code;
    m_fence.setForeground(colors.muted);

    m_tag = QTextCharFormat();
    m_tag.setForeground(colors.dark ? colors.accentSoft : colors.accent);
    m_tag.setFontWeight(QFont::DemiBold);

    m_link = QTextCharFormat();
    m_link.setForeground(colors.dark ? QColor(0xc4, 0xb5, 0xfd) : colors.accent);

    m_dangling = QTextCharFormat();
    m_dangling.setForeground(colors.danglingLink);
    m_dangling.setUnderlineStyle(QTextCharFormat::DotLine);
    m_dangling.setUnderlineColor(colors.danglingLink);

    rehighlight();
}

void MarkdownHighlighter::setKnownTitles(const QSet<QString>& titles)
{
    m_titles.clear();
    for (const QString& title : titles) {
        QString normalized = title.trimmed();
        if (normalized.isEmpty()) {
            continue;
        }
        m_titles.insert(normalized.toCaseFolded());
        if (normalized.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
            normalized.chop(3);
            m_titles.insert(normalized.toCaseFolded());
        }
    }
    rehighlight();
}

void MarkdownHighlighter::highlightBlock(const QString& text)
{
    const bool insideFence = (previousBlockState() == 1);
    if (text.trimmed().startsWith(QStringLiteral("```"))) {
        setFormat(0, text.length(), m_fence);
        setCurrentBlockState(insideFence ? 0 : 1);
        return;
    }
    if (insideFence) {
        setFormat(0, text.length(), m_fence);
        setCurrentBlockState(1);
        return;
    }

    static const QRegularExpression heading(QStringLiteral("^#{1,6}\\s"));
    if (heading.match(text).hasMatch()) {
        setFormat(0, text.length(), m_heading);
    }

    static const QRegularExpression wikilink(QStringLiteral("\\[\\[([^\\]\\n]+)\\]\\]"));
    auto iterator = wikilink.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        QString inner = match.captured(1);
        if (const int pipe = inner.indexOf(QLatin1Char('|')); pipe >= 0) {
            inner = inner.left(pipe);
        }
        if (const int hash = inner.indexOf(QLatin1Char('#')); hash >= 0) {
            inner = inner.left(hash);
        }
        inner = inner.trimmed();
        const bool known = inner.isEmpty() || m_titles.contains(inner.toCaseFolded());
        setFormat(match.capturedStart(), match.capturedLength(), known ? m_link : m_dangling);
    }

    // '#tag' only counts when the hash opens the block or follows a space, so
    // markdown headings are never mistaken for tags.
    static const QRegularExpression tag(QStringLiteral("(?:^|[\\s(])#([\\p{L}\\p{N}_/-]+)"));
    iterator = tag.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        setFormat(match.capturedStart(1) - 1, match.capturedLength(1) + 1, m_tag);
    }

    static const QRegularExpression inlineCode(QStringLiteral("`[^`\\n]*`"));
    iterator = inlineCode.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        setFormat(match.capturedStart(), match.capturedLength(), m_code);
    }
}

} // namespace miniobsidian
