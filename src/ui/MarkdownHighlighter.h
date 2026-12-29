#pragma once

#include "ui/Theme.h"

#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

class QTextDocument;

namespace miniobsidian {

// Editor-side markdown colouring: headings, inline code, fenced blocks, #tags
// and [[wikilinks]]. A link whose target is unknown to the vault paints as a
// dangling (dotted underline) link, exactly like the preview does.
class MarkdownHighlighter : public QSyntaxHighlighter {
public:
    explicit MarkdownHighlighter(QTextDocument* document);

    void setTheme(const ThemeColors& colors);
    void setKnownTitles(const QSet<QString>& titles);
    void setLivePreviewEnabled(bool enabled);
    bool isLivePreviewEnabled() const { return m_livePreview; }
    void setActiveBlockNumber(int blockNumber);

protected:
    void highlightBlock(const QString& text) override;

private:
    QSet<QString> m_titles;
    bool m_livePreview = true;
    int m_activeBlockNumber = -1;
    QTextCharFormat m_hiddenSyntax;
    QTextCharFormat m_mutedSyntax;
    QTextCharFormat m_h1;
    QTextCharFormat m_h2;
    QTextCharFormat m_h3;
    QTextCharFormat m_heading;
    QTextCharFormat m_bold;
    QTextCharFormat m_italic;
    QTextCharFormat m_strike;
    QTextCharFormat m_highlight;
    QTextCharFormat m_quote;
    QTextCharFormat m_task;
    QTextCharFormat m_code;
    QTextCharFormat m_fence;
    QTextCharFormat m_tag;
    QTextCharFormat m_link;
    QTextCharFormat m_dangling;
};

} // namespace miniobsidian
