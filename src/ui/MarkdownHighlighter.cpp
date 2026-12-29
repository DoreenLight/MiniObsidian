#include "ui/MarkdownHighlighter.h"

#include <QFont>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>

namespace miniobsidian {

MarkdownHighlighter::MarkdownHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
    setTheme(ThemeColors::lightTheme());
}

void MarkdownHighlighter::setTheme(const ThemeColors& colors)
{
    m_hiddenSyntax = QTextCharFormat();
    m_hiddenSyntax.setForeground(colors.editorBg);
    m_hiddenSyntax.setFontPointSize(1.0);

    m_mutedSyntax = QTextCharFormat();
    m_mutedSyntax.setForeground(colors.muted);

    m_heading = QTextCharFormat();
    m_heading.setForeground(colors.titleColor());
    m_heading.setFontWeight(QFont::DemiBold);

    m_h1 = m_heading;
    m_h1.setFontWeight(QFont::Bold);
    m_h1.setFontPointSize(20.0);

    m_h2 = m_heading;
    m_h2.setFontWeight(QFont::Bold);
    m_h2.setFontPointSize(16.5);

    m_h3 = m_heading;
    m_h3.setFontWeight(QFont::Bold);
    m_h3.setFontPointSize(14.2);

    m_bold = QTextCharFormat();
    m_bold.setForeground(colors.titleColor());
    m_bold.setFontWeight(QFont::Bold);

    m_italic = QTextCharFormat();
    m_italic.setFontItalic(true);

    m_strike = QTextCharFormat();
    m_strike.setForeground(colors.muted);
    m_strike.setFontStrikeOut(true);

    m_highlight = QTextCharFormat();
    m_highlight.setForeground(colors.titleColor());
    m_highlight.setBackground(colors.highlightBg.isValid() ? colors.highlightBg : colors.selection);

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
    m_link.setUnderlineStyle(QTextCharFormat::SingleUnderline);
    m_link.setUnderlineColor(colors.link);

    m_dangling = QTextCharFormat();
    m_dangling.setForeground(colors.danglingLink);
    m_dangling.setUnderlineStyle(QTextCharFormat::DotLine);
    m_dangling.setUnderlineColor(colors.danglingLink);

    rehighlight();
}

void MarkdownHighlighter::setLivePreviewEnabled(bool enabled)
{
    if (m_livePreview == enabled) {
        return;
    }
    m_livePreview = enabled;
    rehighlight();
}

void MarkdownHighlighter::setActiveBlockNumber(int blockNumber)
{
    if (m_activeBlockNumber == blockNumber) {
        return;
    }
    const int oldBlock = m_activeBlockNumber;
    m_activeBlockNumber = blockNumber;
    if (!m_livePreview || !document()) {
        return;
    }
    if (oldBlock >= 0) {
        const QTextBlock prev = document()->findBlockByNumber(oldBlock);
        if (prev.isValid()) {
            rehighlightBlock(prev);
        }
    }
    if (blockNumber >= 0) {
        const QTextBlock cur = document()->findBlockByNumber(blockNumber);
        if (cur.isValid()) {
            rehighlightBlock(cur);
        }
    }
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

    // YAML frontmatter (state == 3): skip body markdown/wikilink rules inside frontmatter.
    if (currentBlock().blockNumber() == 0 && trimmed == QLatin1String("---")) {
        setFormat(0, text.length(), m_mutedSyntax);
        setCurrentBlockState(3);
        return;
    }
    if (prevState == 3) {
        setFormat(0, text.length(), m_mutedSyntax);
        if (trimmed == QLatin1String("---") || trimmed == QLatin1String("...")) {
            setCurrentBlockState(0);
        } else {
            setCurrentBlockState(3);
        }
        return;
    }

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
    setCurrentBlockState(0);

    const bool hideSyntax = m_livePreview
        && (currentBlock().blockNumber() != m_activeBlockNumber);
    const QTextCharFormat& delFmt = hideSyntax ? m_hiddenSyntax : m_mutedSyntax;

    // Collect inline code spans first so **, *, [[...]], and #tags inside code are never mangled.
    struct CodeSpan {
        int start = 0;
        int end = 0;
        int tickLen = 1;
    };
    QVector<CodeSpan> codeSpans;
    {
        int i = 0;
        const int n = text.size();
        while (i < n) {
            if (text.at(i) == QLatin1Char('`')) {
                int ticks = 0;
                while (i + ticks < n && text.at(i + ticks) == QLatin1Char('`')) {
                    ++ticks;
                }
                const QString fence(ticks, QLatin1Char('`'));
                const int close = text.indexOf(fence, i + ticks);
                if (close > i + ticks) {
                    codeSpans.push_back(CodeSpan{i, close + ticks, ticks});
                    i = close + ticks;
                    continue;
                }
                i += ticks;
            } else {
                ++i;
            }
        }
    }
    auto overlapsCode = [&codeSpans](int start, int length) {
        const int end = start + length;
        for (const CodeSpan& cs : codeSpans) {
            if (start < cs.end && end > cs.start) {
                return true;
            }
        }
        return false;
    };

    static const QRegularExpression heading(QStringLiteral("^(#{1,6}\\s+)"));
    const QRegularExpressionMatch hMatch = heading.match(text);
    if (hMatch.hasMatch()) {
        const int level = hMatch.captured(1).trimmed().size();
        const QTextCharFormat& fmt = (level == 1) ? m_h1
            : (level == 2) ? m_h2
            : (level == 3) ? m_h3
            : m_heading;
        setFormat(0, text.length(), fmt);
        if (hideSyntax) {
            setFormat(0, hMatch.capturedLength(1), m_hiddenSyntax);
        } else {
            QTextCharFormat prefixFmt = fmt;
            prefixFmt.setForeground(m_mutedSyntax.foreground());
            setFormat(0, hMatch.capturedLength(1), prefixFmt);
        }
    } else if (trimmed.startsWith(QStringLiteral(">"))) {
        setFormat(0, text.length(), m_quote);
    }

    static const QRegularExpression taskRe(QStringLiteral("^\\s*[-*+]\\s+\\[[ xX]\\]"));
    const QRegularExpressionMatch taskMatch = taskRe.match(text);
    if (taskMatch.hasMatch()) {
        setFormat(taskMatch.capturedStart(), taskMatch.capturedLength(), m_task);
    }

    static const QRegularExpression boldRe(QStringLiteral("(\\*\\*)([^\\*\\n]+)(\\*\\*)"));
    auto iterator = boldRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(), match.capturedLength())) {
            continue;
        }
        setFormat(match.capturedStart(1), match.capturedLength(1), delFmt);
        setFormat(match.capturedStart(2), match.capturedLength(2), m_bold);
        setFormat(match.capturedStart(3), match.capturedLength(3), delFmt);
    }

    static const QRegularExpression italicRe(QStringLiteral("(?<!\\*)(\\*)([^\\*\\n]+)(\\*)(?!\\*)"));
    iterator = italicRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(), match.capturedLength())) {
            continue;
        }
        setFormat(match.capturedStart(1), match.capturedLength(1), delFmt);
        setFormat(match.capturedStart(2), match.capturedLength(2), m_italic);
        setFormat(match.capturedStart(3), match.capturedLength(3), delFmt);
    }

    static const QRegularExpression strikeRe(QStringLiteral("(~~)([^~\\n]+)(~~)"));
    iterator = strikeRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(), match.capturedLength())) {
            continue;
        }
        setFormat(match.capturedStart(1), match.capturedLength(1), delFmt);
        setFormat(match.capturedStart(2), match.capturedLength(2), m_strike);
        setFormat(match.capturedStart(3), match.capturedLength(3), delFmt);
    }

    static const QRegularExpression highlightRe(QStringLiteral("(==)([^=\\n]+)(==)"));
    iterator = highlightRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(), match.capturedLength())) {
            continue;
        }
        setFormat(match.capturedStart(1), match.capturedLength(1), delFmt);
        setFormat(match.capturedStart(2), match.capturedLength(2), m_highlight);
        setFormat(match.capturedStart(3), match.capturedLength(3), delFmt);
    }

    static const QRegularExpression wikilink(QStringLiteral("(!?\\[\\[)([^\\]\\n]+)(\\]\\])"));
    iterator = wikilink.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(), match.capturedLength())) {
            continue;
        }
        const bool isEmbed = match.captured(1).startsWith(QLatin1Char('!'));
        QString inner = match.captured(2);
        if (const int pipe = inner.indexOf(QLatin1Char('|')); pipe >= 0) {
            inner = inner.left(pipe);
        }
        if (const int hash = inner.indexOf(QLatin1Char('#')); hash >= 0) {
            inner = inner.left(hash);
        }
        inner = inner.trimmed();
        bool known = inner.isEmpty() || m_titles.contains(inner.toCaseFolded());
        if (!known && isEmbed) {
            const QString lower = inner.toLower();
            known = lower.endsWith(QLatin1String(".png")) || lower.endsWith(QLatin1String(".jpg"))
                || lower.endsWith(QLatin1String(".jpeg")) || lower.endsWith(QLatin1String(".gif"))
                || lower.endsWith(QLatin1String(".webp")) || lower.endsWith(QLatin1String(".svg"))
                || lower.endsWith(QLatin1String(".bmp")) || lower.endsWith(QLatin1String(".pdf"))
                || lower.endsWith(QLatin1String(".mp3")) || lower.endsWith(QLatin1String(".mp4"));
        }
        setFormat(match.capturedStart(1), match.capturedLength(1), delFmt);
        setFormat(match.capturedStart(2), match.capturedLength(2), known ? m_link : m_dangling);
        setFormat(match.capturedStart(3), match.capturedLength(3), delFmt);
    }

    static const QRegularExpression mdLinkRe(
        QStringLiteral("(?<!!)(\\[)([^\\]\\n]+)(\\]\\([^\\)\\s]+\\))"));
    iterator = mdLinkRe.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(), match.capturedLength())) {
            continue;
        }
        setFormat(match.capturedStart(1), match.capturedLength(1), delFmt);
        setFormat(match.capturedStart(2), match.capturedLength(2), m_link);
        setFormat(match.capturedStart(3), match.capturedLength(3), delFmt);
    }

    // '#tag' only counts when the hash opens the block or follows a space, so
    // markdown headings are never mistaken for tags.
    static const QRegularExpression tag(QStringLiteral("(?:^|[\\s(])#([\\p{L}\\p{N}_/-]+)"));
    iterator = tag.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        if (overlapsCode(match.capturedStart(1) - 1, match.capturedLength(1) + 1)) {
            continue;
        }
        setFormat(match.capturedStart(1) - 1, match.capturedLength(1) + 1, m_tag);
    }

    for (const CodeSpan& cs : codeSpans) {
        setFormat(cs.start, cs.tickLen, delFmt);
        setFormat(cs.start + cs.tickLen, cs.end - cs.start - 2 * cs.tickLen, m_code);
        setFormat(cs.end - cs.tickLen, cs.tickLen, delFmt);
    }
}

} // namespace miniobsidian
