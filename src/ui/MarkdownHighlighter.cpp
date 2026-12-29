#include "ui/MarkdownHighlighter.h"

#include <QFont>
#include <QRegularExpression>
#include <QTextDocument>

namespace miniobsidian {

MarkdownHighlighter::MarkdownHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
    setTheme(ThemeColors::lightTheme());
}

void MarkdownHighlighter::setTheme(const ThemeColors& colors)
{
    m_heading = QTextCharFormat();
    m_heading.setForeground(colors.titleColor());
    m_heading.setFontWeight(QFont::DemiBold);

    m_h1 = m_heading;
    m_h1.setFontWeight(QFont::Bold);
    m_h1.setFontPointSize(16.0);

    m_h2 = m_heading;
    m_h2.setFontWeight(QFont::Bold);
    m_h2.setFontPointSize(13.5);

    m_h3 = m_heading;
    m_h3.setFontPointSize(12.0);

    m_bold = QTextCharFormat();
    m_bold.setForeground(colors.titleColor());
    m_bold.setFontWeight(QFont::Bold);

    m_italic = QTextCharFormat();
    m_italic.setFontItalic(true);

    m_quote = QTextCharFormat();
    m_quote.setForeground(colors.muted);

    m_task = QTextCharFormat();
    m_task.setForeground(colors.accent);
    m_task.setFontWeight(QFont::Bold);

    m_code = QTextCharFormat();
    m_code.setForeground(colors.codeText.isValid() ? colors.codeText
                                                   : (colors.dark ? QColor(0xde, 0xd3, 0xff) : QColor(0x5b, 0x21, 0xb6)));
    m_code.setBackground(colors.codeBg.isValid() ? colors.codeBg
                                                 : (colors.dark ? QColor(0x27, 0x27, 0x2b) : QColor(0xef, 0xec, 0xe6)));

    m_fence = m_code;
    m_fence.setForeground(colors.muted);

    m_tag = QTextCharFormat();
    m_tag.setForeground(colors.dark ? colors.accentSoft : colors.accent);
    m_tag.setFontWeight(QFont::DemiBold);

    m_link = QTextCharFormat();
    m_link.setForeground(colors.link);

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
    const QString trimmed = text.trimmed();
    const int prevState = previousBlockState();
    const bool inBacktickFence = (prevState == 1);
    const bool inTildeFence = (prevState == 2);
    if (trimmed.startsWith(QStringLiteral("```"))) {
        setFormat(0, text.length(), m_fence);
        setCurrentBlockState(inBacktickFence ? 0 : 1);
        return;
    }
    if (trimmed.startsWith(QStringLiteral("~~~"))) {
        setFormat(0, text.length(), m_fence);
        setCurrentBlockState(inTildeFence ? 0 : 2);
        return;
    }
    if (inBacktickFence || inTildeFence) {
        setFormat(0, text.length(), m_fence);
        setCurrentBlockState(prevState);
        return;
    }

    static const QRegularExpression heading(QStringLiteral("^(#{1,6})\\s"));
    const QRegularExpressionMatch hMatch = heading.match(text);
    if (hMatch.hasMatch()) {
        const int level = hMatch.captured(1).size();
        const QTextCharFormat& fmt = (level == 1) ? m_h1
            : (level == 2) ? m_h2
            : (level == 3) ? m_h3
            : m_heading;
        setFormat(0, text.length(), fmt);
    } else if (trimmed.startsWith(QStringLiteral(">"))) {
        setFormat(0, text.length(), m_quote);
    }

    static const QRegularExpression taskRe(QStringLiteral("^\\s*[-*+]\\s+\\[[ xX]\\]"));
    const QRegularExpressionMatch taskMatch = taskRe.match(text);
    if (taskMatch.hasMatch()) {
        setFormat(taskMatch.capturedStart(), taskMatch.capturedLength(), m_task);
    }

    static const QRegularExpression boldRe(QStringLiteral("\\*\\*([^\\*\\n]+)\\*\\*"));
    auto iterator = boldRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        setFormat(match.capturedStart(), match.capturedLength(), m_bold);
    }

    static const QRegularExpression italicRe(QStringLiteral("(?<!\\*)\\*([^\\*\\n]+)\\*(?!\\*)"));
    iterator = italicRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        setFormat(match.capturedStart(), match.capturedLength(), m_italic);
    }

    static const QRegularExpression wikilink(QStringLiteral("\\[\\[([^\\]\\n]+)\\]\\]"));
    iterator = wikilink.globalMatch(text);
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
