#include "ui/NoteTab.h"

#include "ui/FuzzyMatch.h"
#include "ui/Icons.h"
#include "ui/MarkdownHighlighter.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScreen>
#include <QShortcut>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextTable>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace miniobsidian {

namespace {

struct AnchorInfo {
    QString target;
    QString anchor;
    bool dangling = false;
};

AnchorInfo parseWikilink(const QUrl& url)
{
    AnchorInfo info;
    const QString scheme = url.scheme();
    if (scheme != QLatin1String("wikilink") && scheme != QLatin1String("wikilink-dangling")) {
        return info;
    }

    // QUrl stores non-ASCII hosts as punycode, so decode the host back to the
    // original note title, then append the (fully decoded) path part.
    const QString host = url.host();
    if (!host.isEmpty()) {
        info.target = QUrl::fromAce(host.toUtf8(), QUrl::IgnoreIDNWhitelist);
    }
    info.target += url.path(QUrl::FullyDecoded);
    info.dangling = (scheme == QLatin1String("wikilink-dangling"))
        || url.query().contains(QStringLiteral("dangling=1"));

    // [[笔记#标题]] keeps the anchor in the URL fragment.
    const QString fragment = url.fragment(QUrl::FullyDecoded);
    if (!fragment.isEmpty()) {
        info.anchor = fragment;
    }
    return info;
}

int countCharacters(const QString& text)
{
    int count = 0;
    for (const QChar character : text) {
        if (!character.isSpace()) {
            ++count;
        }
    }
    return count;
}

bool isBlankOrStubNote(const QString& content)
{
    const QString trimmed = content.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    const QStringList lines = trimmed.split(QLatin1Char('\n'));
    return lines.size() == 1 && lines.first().trimmed().startsWith(QLatin1Char('#'));
}

QString calloutDisplayTitle(const QString& rawType)
{
    const QString key = rawType.trimmed().toLower();
    if (key == QLatin1String("note")) {
        return QStringLiteral("笔记");
    }
    if (key == QLatin1String("tip") || key == QLatin1String("hint")) {
        return QStringLiteral("提示");
    }
    if (key == QLatin1String("warning") || key == QLatin1String("caution")) {
        return QStringLiteral("注意");
    }
    if (key == QLatin1String("important")) {
        return QStringLiteral("重点");
    }
    if (key == QLatin1String("info")) {
        return QStringLiteral("信息");
    }
    if (key == QLatin1String("example")) {
        return QStringLiteral("示例");
    }
    if (key == QLatin1String("quote")) {
        return QStringLiteral("引用");
    }
    return rawType.trimmed();
}

QString formatMarkdownForPreview(const QString& markdown, const QString& noteTitle)
{
    QString normalized = markdown;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList rawLines = normalized.split(QLatin1Char('\n'));

    // Strip leading YAML frontmatter so metadata never renders as raw dashes.
    QStringList metaChips;
    int startLine = 0;
    if (!rawLines.isEmpty() && rawLines.first().trimmed() == QLatin1String("---")) {
        int endLine = -1;
        for (int i = 1; i < rawLines.size() && i < 60; ++i) {
            const QString t = rawLines.at(i).trimmed();
            if (t == QLatin1String("---") || t == QLatin1String("...")) {
                endLine = i;
                break;
            }
        }
        if (endLine > 0) {
            QString activeKey;
            for (int i = 1; i < endLine; ++i) {
                const QString& line = rawLines.at(i);
                const QString trimmed = line.trimmed();
                if (trimmed.isEmpty()) {
                    continue;
                }
                if (trimmed.startsWith(QLatin1Char('-')) && !activeKey.isEmpty()) {
                    const QString item = trimmed.mid(1).trimmed();
                    if (!item.isEmpty()) {
                        metaChips.push_back(activeKey == QLatin1String("tags")
                                                ? QStringLiteral("`#%1`").arg(item)
                                                : QStringLiteral("`%1`").arg(item));
                    }
                    continue;
                }
                const int colon = trimmed.indexOf(QLatin1Char(':'));
                if (colon > 0) {
                    activeKey = trimmed.left(colon).trimmed().toLower();
                    QString val = trimmed.mid(colon + 1).trimmed();
                    if (val.startsWith(QLatin1Char('[')) && val.endsWith(QLatin1Char(']'))) {
                        val = val.mid(1, val.size() - 2);
                    }
                    if (!val.isEmpty() && (activeKey == QLatin1String("tags") || activeKey == QLatin1String("aliases"))) {
                        const QStringList parts = val.split(QLatin1Char(','), Qt::SkipEmptyParts);
                        for (const QString& part : parts) {
                            const QString clean = part.trimmed();
                            if (!clean.isEmpty()) {
                                metaChips.push_back(activeKey == QLatin1String("tags")
                                                        ? QStringLiteral("`#%1`").arg(clean)
                                                        : QStringLiteral("`%1`").arg(clean));
                            }
                        }
                    }
                }
            }
            startLine = endLine + 1;
            while (startLine < rawLines.size() && rawLines.at(startLine).trimmed().isEmpty()) {
                ++startLine;
            }
        }
    }

    QStringList outLines;
    outLines.reserve(rawLines.size() + 4);

    bool inFence = false;
    QChar fenceChar;
    int fenceLen = 0;
    static const QRegularExpression uncheckedTask(QStringLiteral("^([ \\t]*[-*+]\\s+)\\[ \\](.*)$"));
    static const QRegularExpression checkedTask(QStringLiteral("^([ \\t]*[-*+]\\s+)\\[[xX]\\](.*)$"));
    static const QRegularExpression calloutRe(QStringLiteral("^(\\s*>\\s*)\\[!([A-Za-z0-9_-]+)\\](?:[+-])?\\s*(.*)$"));

    for (int idx = startLine; idx < rawLines.size(); ++idx) {
        const QString& line = rawLines.at(idx);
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
                    outLines.push_back(line);
                    continue;
                }
            }
            const QRegularExpressionMatch cmCallout = calloutRe.match(line);
            if (cmCallout.hasMatch()) {
                const QString label = calloutDisplayTitle(cmCallout.captured(2));
                const QString extra = cmCallout.captured(3).trimmed();
                outLines.push_back(cmCallout.captured(1)
                                   + (extra.isEmpty()
                                          ? QStringLiteral("**[%1]**").arg(label)
                                          : QStringLiteral("**[%1] %2**").arg(label, extra)));
                continue;
            }
            const QRegularExpressionMatch um = uncheckedTask.match(line);
            if (um.hasMatch()) {
                outLines.push_back(um.captured(1) + QStringLiteral("☐") + um.captured(2));
                continue;
            }
            const QRegularExpressionMatch cm = checkedTask.match(line);
            if (cm.hasMatch()) {
                outLines.push_back(cm.captured(1) + QStringLiteral("☑") + cm.captured(2));
                continue;
            }
            outLines.push_back(line);
        } else {
            if (trimmed.size() >= fenceLen && trimmed.at(0) == fenceChar) {
                int count = 0;
                while (count < trimmed.size() && trimmed.at(count) == fenceChar) {
                    ++count;
                }
                if (count == trimmed.size()) {
                    inFence = false;
                    fenceChar = QChar();
                    fenceLen = 0;
                }
            }
            outLines.push_back(line);
        }
    }

    QString out = outLines.join(QLatin1Char('\n'));
    const QString trimmed = out.trimmed();
    if (!noteTitle.trimmed().isEmpty() && !trimmed.startsWith(QStringLiteral("# "))) {
        out = QStringLiteral("# %1\n\n").arg(noteTitle.trimmed()) + out;
    }
    if (!metaChips.isEmpty()) {
        const int nl = out.indexOf(QLatin1Char('\n'));
        if (out.startsWith(QStringLiteral("# ")) && nl > 0) {
            out.insert(nl + 1, QStringLiteral("\n%1\n").arg(metaChips.join(QStringLiteral("  "))));
        } else {
            out = metaChips.join(QStringLiteral("  ")) + QStringLiteral("\n\n") + out;
        }
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------- NoteEditor

NoteEditor::NoteEditor(QWidget* parent)
    : QPlainTextEdit(parent)
{
}

void NoteEditor::keyPressEvent(QKeyEvent* event)
{
    // The completion popup and inline find bar get the first look at keys.
    if (m_keyHandler && m_keyHandler(event)) {
        event->accept();
        return;
    }

    // url-into-selection: paste a URL over a selection to get a markdown link.
    if (event->matches(QKeySequence::Paste) && textCursor().hasSelection()) {
        const QString clip = QApplication::clipboard()->text().trimmed();
        if (clip.startsWith(QLatin1String("http://"))
            || clip.startsWith(QLatin1String("https://"))) {
            const QString selected = textCursor().selectedText();
            textCursor().insertText(QStringLiteral("[%1](%2)").arg(selected, clip));
            event->accept();
            return;
        }
    }

    if (event->modifiers() == Qt::ControlModifier) {
        switch (event->key()) {
        case Qt::Key_1:
        case Qt::Key_2:
        case Qt::Key_3:
        case Qt::Key_4:
        case Qt::Key_5:
        case Qt::Key_6:
            applyHeadingLevel(event->key() - Qt::Key_0);
            event->accept();
            return;
        case Qt::Key_Up:
            moveCurrentLine(-1);
            event->accept();
            return;
        case Qt::Key_Down:
            moveCurrentLine(1);
            event->accept();
            return;
        case Qt::Key_D:
            deleteCurrentLine();
            event->accept();
            return;
        default:
            break;
        }
    }

    QPlainTextEdit::keyPressEvent(event);
}

void NoteEditor::inputMethodEvent(QInputMethodEvent* event)
{
    // While a Chinese IME pre-edit is open the popup must not take focus or
    // swallow keys; the commit itself re-opens it through textChanged().
    m_composing = !event->preeditString().isEmpty();
    QPlainTextEdit::inputMethodEvent(event);
}

void NoteEditor::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ControlModifier)) {
        QString target;
        QString anchor;
        if (wikilinkAt(event->pos(), &target, &anchor) && !target.isEmpty()) {
            if (m_wikilinkHandler) {
                m_wikilinkHandler(target, anchor);
            }
            event->accept();
            return;
        }
    }
    QPlainTextEdit::mousePressEvent(event);
}

void NoteEditor::mouseMoveEvent(QMouseEvent* event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        QString target;
        QString anchor;
        const bool onLink = wikilinkAt(event->pos(), &target, &anchor) && !target.isEmpty();
        viewport()->setCursor(onLink ? Qt::PointingHandCursor : Qt::IBeamCursor);
    } else {
        viewport()->setCursor(Qt::IBeamCursor);
    }
    QPlainTextEdit::mouseMoveEvent(event);
}

bool NoteEditor::wikilinkAt(const QPoint& position, QString* target, QString* anchor) const
{
    const int cursorPosition = cursorForPosition(position).position();
    const QString text = toPlainText();
    int open = text.lastIndexOf(QStringLiteral("[["), cursorPosition);
    while (open >= 0) {
        const int close = text.indexOf(QStringLiteral("]]"), open + 2);
        if (close < 0) {
            return false;
        }
        if (cursorPosition > open + 1 && cursorPosition <= close) {
            QString inner = text.mid(open + 2, close - open - 2);
            if (const int pipe = inner.indexOf(QLatin1Char('|')); pipe >= 0) {
                inner = inner.left(pipe);
            }
            if (anchor) {
                anchor->clear();
                if (const int hash = inner.indexOf(QLatin1Char('#')); hash >= 0) {
                    *anchor = inner.mid(hash + 1).trimmed();
                    inner = inner.left(hash);
                }
            } else if (const int hash = inner.indexOf(QLatin1Char('#')); hash >= 0) {
                inner = inner.left(hash);
            }
            if (target) {
                *target = inner.trimmed();
            }
            return true;
        }
        open = text.lastIndexOf(QStringLiteral("[["), open - 1);
    }
    return false;
}

void NoteEditor::applyHeadingLevel(int level)
{
    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    const QString blockText = cursor.selectedText();

    int hashes = 0;
    while (hashes < blockText.size() && blockText.at(hashes) == QLatin1Char('#')) {
        ++hashes;
    }
    QString rest = blockText.mid(hashes);
    if (rest.startsWith(QLatin1Char(' '))) {
        rest = rest.mid(1);
    }

    const QString heading = QString(level, QLatin1Char('#')) + QLatin1Char(' ') + rest;
    cursor.insertText(heading);
    cursor.endEditBlock();
}

void NoteEditor::moveCurrentLine(int direction)
{
    QTextCursor cursor = textCursor();
    QTextDocument* document = this->document();
    const int blockNumber = cursor.blockNumber();
    const int targetNumber = blockNumber + direction;
    if (targetNumber < 0 || targetNumber >= document->blockCount()) {
        return;
    }

    const int column = cursor.positionInBlock();
    const QString currentText = document->findBlockByNumber(blockNumber).text();
    const QString targetText = document->findBlockByNumber(targetNumber).text();

    cursor.beginEditBlock();
    QTextCursor targetCursor(document->findBlockByNumber(targetNumber));
    targetCursor.movePosition(QTextCursor::StartOfBlock);
    targetCursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    targetCursor.insertText(currentText);

    QTextCursor currentCursor(document->findBlockByNumber(blockNumber));
    currentCursor.movePosition(QTextCursor::StartOfBlock);
    currentCursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    currentCursor.insertText(targetText);
    cursor.endEditBlock();

    QTextCursor restore(document->findBlockByNumber(targetNumber));
    restore.movePosition(QTextCursor::StartOfBlock);
    restore.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, column);
    setTextCursor(restore);
}

void NoteEditor::deleteCurrentLine()
{
    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
    cursor.endEditBlock();
}

// ------------------------------------------------------------------- NoteTab

NoteTab::NoteTab(const NoteDocument& doc, const QString& previewMarkdown, QWidget* parent)
    : QWidget(parent)
    , m_relPath(doc.meta.relPath)
    , m_title(doc.meta.title.isEmpty() ? QFileInfo(doc.meta.relPath).completeBaseName()
                                       : doc.meta.title)
    , m_backlinkCount(doc.meta.backlinkCount)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    buildBanner();
    layout->addWidget(m_banner);

    buildTopBar();
    layout->addWidget(m_topBar);

    buildFindBar();
    layout->addWidget(m_findBar);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);

    m_editor = new NoteEditor();
    m_editor->setObjectName(QStringLiteral("NoteEditor"));
    m_editor->setFrameShape(QFrame::NoFrame);
    m_editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_editor->setPlainText(doc.content);
    m_editor->setTabStopDistance(m_editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
    m_editor->setContextMenuPolicy(Qt::CustomContextMenu);
    m_editor->setMouseTracking(true);
    m_editor->installEventFilter(this);

    m_highlighter = new MarkdownHighlighter(m_editor->document());
    m_editor->setKeyHandler([this](QKeyEvent* event) { return handleEditorKey(event); });
    m_editor->setWikilinkHandler(
        [this](const QString& target, const QString& anchor) { activateWikilink(target, anchor); });

    m_preview = new QTextBrowser();
    m_preview->setObjectName(QStringLiteral("NotePreview"));
    m_preview->setFrameShape(QFrame::NoFrame);
    m_preview->setOpenLinks(false);
    m_preview->setOpenExternalLinks(false);
    m_preview->setMouseTracking(true);
    m_preview->viewport()->setMouseTracking(true);
    m_preview->viewport()->installEventFilter(this);
    m_preview->document()->setDocumentMargin(34);

    m_splitter->addWidget(m_editor);
    m_splitter->addWidget(m_preview);
    m_splitter->setSizes({10000, 0});
    layout->addWidget(m_splitter, 1);

    m_hoverTimer = new QTimer(this);
    m_hoverTimer->setSingleShot(true);
    m_hoverTimer->setInterval(300);

    m_liveTimer = new QTimer(this);
    m_liveTimer->setSingleShot(true);
    m_liveTimer->setInterval(150);

    m_flashTimer = new QTimer(this);
    m_flashTimer->setInterval(170);

    buildHoverCard();
    buildCompletionPopup();

    m_loadedContent = m_editor->toPlainText();
    m_liveSnapshot = m_loadedContent;
    m_lastText = m_loadedContent;
    m_previewSource = previewMarkdown;
    m_mode = isBlankOrStubNote(doc.content) ? Mode::Edit : Mode::Preview;
    setTheme(m_colors);
    refreshPreview();
    applyMode();
    updateBreadcrumb();
    updateBadge();

    connect(m_hoverTimer, &QTimer::timeout, this, [this]() {
        if (m_hoverTarget.isEmpty()) {
            return;
        }
        emit hoverPreviewRequested(m_hoverTarget, m_relPath);
        showHoverCard(m_hoverTarget, m_hoverDangling);
    });
    connect(m_liveTimer, &QTimer::timeout, this, [this]() {
        m_liveSnapshot = m_editor->toPlainText();
        emit livePreviewRequested(m_relPath, m_liveSnapshot);
    });
    connect(m_flashTimer, &QTimer::timeout, this, [this]() {
        int ticks = m_flashTimer->property("ticks").toInt();
        ++ticks;
        m_flashOn = !m_flashOn;
        QList<QTextEdit::ExtraSelection> selections;
        if (m_flashOn && m_flashStart >= 0 && m_flashLength > 0) {
            QTextEdit::ExtraSelection selection;
            selection.format.setBackground(m_colors.dark ? QColor(0x4a, 0x3c, 0x1e)
                                                          : QColor(0xf6, 0xe3, 0xa8));
            QTextCursor cursor(m_editor->document());
            cursor.setPosition(m_flashStart);
            cursor.setPosition(m_flashStart + m_flashLength, QTextCursor::KeepAnchor);
            selection.cursor = cursor;
            selections.append(selection);
        }
        m_editor->setExtraSelections(selections);
        m_flashTimer->setProperty("ticks", ticks);
        if (ticks >= 6) {
            m_flashTimer->stop();
            m_flashOn = false;
            m_editor->setExtraSelections({});
        }
    });

    connect(m_modeButton, &QToolButton::clicked, this, [this]() {
        m_mode = (m_mode == Mode::Edit) ? Mode::Preview : Mode::Edit;
        applyMode();
    });
    connect(m_splitButton, &QToolButton::clicked, this, [this](bool checked) {
        m_mode = checked ? Mode::Split : Mode::Edit;
        applyMode();
    });
    connect(m_badgeButton, &QToolButton::clicked, this, &NoteTab::backlinkBadgeClicked);
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_loading) {
            return;
        }
        const QString current = m_editor->toPlainText();
        if (current == m_lastText) {
            // Syntax highlighting re-applies formats, which also lands here;
            // only a real text change counts as an edit.
            return;
        }
        m_lastText = current;
        emit saveRequested(m_relPath, current);
        emitOutline();
        emitStatus();
        if (m_mode != Mode::Edit) {
            refreshPreview();
        }
        m_liveTimer->start();
        maybeShowCompletion();
    });
    connect(m_editor, &QWidget::customContextMenuRequested, this, &NoteTab::showEditorMenu);
    connect(m_preview, &QTextBrowser::anchorClicked, this, &NoteTab::handleAnchor);
}

NoteTab::~NoteTab()
{
    delete m_hoverCard;
    delete m_completionCard;
}

void NoteTab::buildBanner()
{
    m_banner = new QWidget(this);
    m_banner->setObjectName(QStringLiteral("ExternalBanner"));
    m_banner->setFixedHeight(30);
    auto* bannerLayout = new QHBoxLayout(m_banner);
    bannerLayout->setContentsMargins(14, 0, 6, 0);
    bannerLayout->setSpacing(4);

    auto* bannerLabel = new QLabel(QStringLiteral("文件已在外部更新"), m_banner);
    bannerLayout->addWidget(bannerLabel);
    bannerLayout->addStretch();

    auto* reloadButton = new QToolButton(m_banner);
    reloadButton->setObjectName(QStringLiteral("BannerAction"));
    reloadButton->setText(QStringLiteral("重载"));
    auto* ignoreButton = new QToolButton(m_banner);
    ignoreButton->setObjectName(QStringLiteral("BannerAction"));
    ignoreButton->setText(QStringLiteral("忽略"));
    bannerLayout->addWidget(reloadButton);
    bannerLayout->addWidget(ignoreButton);
    m_banner->hide();

    connect(reloadButton, &QToolButton::clicked, this, [this]() {
        emit reloadRequested(m_relPath);
        hideExternalBanner();
    });
    connect(ignoreButton, &QToolButton::clicked, this, &NoteTab::hideExternalBanner);
}

void NoteTab::buildTopBar()
{
    auto* bar = new QWidget(this);
    m_topBar = bar;
    bar->setObjectName(QStringLiteral("EditorToolbar"));
    bar->setFixedHeight(32);
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(14, 2, 10, 2);
    layout->setSpacing(6);

    m_breadcrumb = new QLabel(bar);
    m_breadcrumb->setObjectName(QStringLiteral("Breadcrumb"));
    layout->addWidget(m_breadcrumb);

    m_badgeButton = new QToolButton(bar);
    m_badgeButton->setObjectName(QStringLiteral("BacklinkBadge"));
    m_badgeButton->setCursor(Qt::PointingHandCursor);
    m_badgeButton->setFixedHeight(18);
    layout->addWidget(m_badgeButton);
    layout->addStretch();

    m_moreButton = new QToolButton(bar);
    m_moreButton->setObjectName(QStringLiteral("ModeToggle"));
    m_moreButton->setIconSize(QSize(16, 16));
    m_moreButton->setFixedSize(24, 24);
    m_moreButton->setToolTip(QStringLiteral("更多"));
    connect(m_moreButton, &QToolButton::clicked, this, [this]() {
        QMenu menu(this);
        QAction* localGraph = menu.addAction(QStringLiteral("打开局部图谱"));
        QAction* rename = menu.addAction(QStringLiteral("重命名"));
        menu.addSeparator();
        QAction* remove = menu.addAction(QStringLiteral("删除笔记"));
        QAction* chosen = menu.exec(QCursor::pos());
        if (!chosen) {
            return;
        }
        if (chosen == localGraph) {
            emit localGraphRequested(m_relPath);
        } else if (chosen == rename) {
            bool confirmed = false;
            const QString newTitle =
                QInputDialog::getText(this, QStringLiteral("重命名"), QStringLiteral("标题"),
                                      QLineEdit::Normal, m_title, &confirmed);
            if (confirmed && !newTitle.trimmed().isEmpty() && newTitle.trimmed() != m_title) {
                emit renameRequested(m_relPath, newTitle.trimmed());
            }
        } else if (chosen == remove) {
            emit deleteRequested(m_relPath);
        }
    });
    layout->addWidget(m_moreButton);

    m_splitButton = new QToolButton(bar);
    m_splitButton->setObjectName(QStringLiteral("SplitToggle"));
    m_splitButton->setCheckable(true);
    m_splitButton->setIcon(makeIcon(UiIcon::Split));
    m_splitButton->setIconSize(QSize(15, 15));
    m_splitButton->setText(QStringLiteral("分栏"));
    m_splitButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_splitButton->setToolTip(QStringLiteral("编辑与预览分栏对照"));
    m_splitButton->setFixedHeight(24);
    m_splitButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_splitButton);

    m_modeButton = new QToolButton(bar);
    m_modeButton->setObjectName(QStringLiteral("ModeToggle"));
    m_modeButton->setIconSize(QSize(15, 15));
    m_modeButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_modeButton->setFixedHeight(24);
    m_modeButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_modeButton);
}

void NoteTab::buildFindBar()
{
    m_findBar = new QWidget(this);
    m_findBar->setObjectName(QStringLiteral("FindBar"));
    m_findBar->setFixedHeight(30);
    auto* layout = new QHBoxLayout(m_findBar);
    layout->setContentsMargins(14, 2, 10, 2);
    layout->setSpacing(4);

    m_findEdit = new QLineEdit(m_findBar);
    m_findEdit->setObjectName(QStringLiteral("FindInput"));
    m_findEdit->setPlaceholderText(QStringLiteral("在笔记内查找"));
    m_findEdit->setFixedHeight(22);
    m_findEdit->setClearButtonEnabled(true);
    m_findEdit->installEventFilter(this);

    m_findCount = new QLabel(m_findBar);
    m_findCount->setObjectName(QStringLiteral("FindCount"));

    auto makeButton = [this](const QString& text, const QString& tooltip) {
        auto* button = new QToolButton(m_findBar);
        button->setObjectName(QStringLiteral("FindButton"));
        button->setText(text);
        button->setToolTip(tooltip);
        button->setFixedSize(22, 22);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };
    auto* prevButton = makeButton(QStringLiteral("↑"), QStringLiteral("上一处（Shift+Enter）"));
    auto* nextButton = makeButton(QStringLiteral("↓"), QStringLiteral("下一处（Enter）"));
    m_findCaseButton = makeButton(QStringLiteral("Aa"), QStringLiteral("区分大小写"));
    m_findCaseButton->setCheckable(true);
    auto* closeButton = makeButton(QStringLiteral("×"), QStringLiteral("关闭（Esc）"));

    layout->addWidget(m_findEdit, 1);
    layout->addWidget(m_findCount);
    layout->addWidget(m_findCaseButton);
    layout->addWidget(prevButton);
    layout->addWidget(nextButton);
    layout->addWidget(closeButton);
    m_findBar->hide();

    connect(m_findEdit, &QLineEdit::textChanged, this, [this]() {
        m_findIndex = -1;
        updateFindState();
    });
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this]() {
        runFind((QApplication::keyboardModifiers() & Qt::ShiftModifier) != 0);
    });
    connect(prevButton, &QToolButton::clicked, this, [this]() { runFind(true); });
    connect(nextButton, &QToolButton::clicked, this, [this]() { runFind(false); });
    connect(m_findCaseButton, &QToolButton::toggled, this, [this](bool) { updateFindState(); });
    connect(closeButton, &QToolButton::clicked, this, [this]() {
        m_findBar->hide();
        m_editor->setFocus();
    });
}

void NoteTab::buildHoverCard()
{
    m_hoverCard = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    m_hoverCard->setObjectName(QStringLiteral("HoverCard"));
    m_hoverCard->setAttribute(Qt::WA_ShowWithoutActivating, true);
    auto* cardLayout = new QVBoxLayout(m_hoverCard);
    cardLayout->setContentsMargins(12, 10, 12, 10);
    cardLayout->setSpacing(4);

    m_hoverTitle = new QLabel(m_hoverCard);
    m_hoverTitle->setObjectName(QStringLiteral("HoverTitle"));

    m_hoverBody = new QTextBrowser(m_hoverCard);
    m_hoverBody->setObjectName(QStringLiteral("HoverBody"));
    m_hoverBody->setFrameShape(QFrame::NoFrame);
    m_hoverBody->setOpenLinks(false);
    m_hoverBody->setOpenExternalLinks(false);
    m_hoverBody->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_hoverBody->setFixedHeight(132);
    m_hoverBody->document()->setDocumentMargin(0);

    m_hoverTags = new QLabel(m_hoverCard);
    m_hoverTags->setObjectName(QStringLiteral("HoverTags"));
    m_hoverTags->setWordWrap(true);

    cardLayout->addWidget(m_hoverTitle);
    cardLayout->addWidget(m_hoverBody);
    cardLayout->addWidget(m_hoverTags);
    m_hoverCard->hide();
}

void NoteTab::buildCompletionPopup()
{
    m_completionCard = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    m_completionCard->setObjectName(QStringLiteral("CompletionCard"));
    m_completionCard->setAttribute(Qt::WA_ShowWithoutActivating, true);
    auto* layout = new QVBoxLayout(m_completionCard);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(0);

    m_completionList = new QListWidget(m_completionCard);
    m_completionList->setObjectName(QStringLiteral("CompletionList"));
    m_completionList->setFrameShape(QFrame::NoFrame);
    m_completionList->setFocusPolicy(Qt::NoFocus);
    m_completionList->setMouseTracking(true);
    m_completionList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(m_completionList);
    m_completionCard->hide();

    connect(m_completionList, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
        acceptCompletion();
    });
}

void NoteTab::updateBreadcrumb()
{
    QString path = m_relPath;
    if (path.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        path.chop(3);
    }
    path.replace(QLatin1Char('/'), QStringLiteral(" / "));
    m_breadcrumb->setText(path);
    m_breadcrumb->setToolTip(m_relPath);
}

void NoteTab::updateBadge()
{
    m_badgeButton->setVisible(m_backlinkCount > 0);
    m_badgeButton->setText(QString::number(m_backlinkCount));
    m_badgeButton->setToolTip(QStringLiteral("%1 篇笔记引用").arg(m_backlinkCount));
}

void NoteTab::updateBacklinkCount(int count)
{
    m_backlinkCount = count;
    updateBadge();
}

QString NoteTab::content() const
{
    return m_editor->toPlainText();
}

QVector<OutlineEntry> NoteTab::outline() const
{
    QVector<OutlineEntry> entries;
    const QStringList lines = m_editor->toPlainText().split(QLatin1Char('\n'));
    for (int index = 0; index < lines.size(); ++index) {
        const QString& line = lines.at(index);
        int hashes = 0;
        while (hashes < line.size() && hashes < 3 && line.at(hashes) == QLatin1Char('#')) {
            ++hashes;
        }
        if (hashes == 0 || line.size() <= hashes || line.at(hashes) != QLatin1Char(' ')) {
            continue;
        }
        const QString text = line.mid(hashes + 1).trimmed();
        if (text.isEmpty()) {
            continue;
        }
        OutlineEntry entry;
        entry.level = hashes;
        entry.line = index;
        entry.text = text;
        entries.append(entry);
    }
    return entries;
}

void NoteTab::emitOutline()
{
    emit outlineChanged(outline());
}

void NoteTab::emitStatus()
{
    emit statusChanged(countCharacters(m_editor->toPlainText()));
}

void NoteTab::goToLine(int lineNumber, const QString& highlightTerm)
{
    if (m_mode == Mode::Preview) {
        m_mode = Mode::Edit;
        applyMode();
    }
    if (lineNumber < 0) {
        m_editor->setFocus();
        return;
    }
    const QTextBlock block = m_editor->document()->findBlockByNumber(lineNumber);
    if (!block.isValid()) {
        return;
    }
    QTextCursor cursor(block);
    m_editor->setTextCursor(cursor);
    m_editor->centerCursor();
    m_editor->setFocus();

    const QString term = highlightTerm.trimmed();
    if (term.isEmpty()) {
        return;
    }
    const QString lineText = block.text();
    int start = lineText.indexOf(term, 0, Qt::CaseInsensitive);
    if (start < 0) {
        return;
    }
    flashRange(block.position() + start, term.size());
}

void NoteTab::showEditorMenu(const QPoint& position)
{
    QMenu* menu = m_editor->createStandardContextMenu();
    menu->addSeparator();
    QAction* extract = menu->addAction(QStringLiteral("提取为新笔记…"));
    extract->setEnabled(m_editor->textCursor().hasSelection());
    QAction* chosen = menu->exec(m_editor->viewport()->mapToGlobal(position));
    const bool extractChosen = (chosen == extract);
    delete menu;

    if (!extractChosen) {
        return;
    }

    const QTextCursor cursor = m_editor->textCursor();
    const int selStart = cursor.selectionStart();
    const int selLength = cursor.selectionEnd() - selStart;
    if (selLength <= 0) {
        return;
    }

    QString suggested = cursor.selectedText().split(QChar(0x2029)).value(0).trimmed();
    if (suggested.size() > 40) {
        suggested = suggested.left(40);
    }
    bool confirmed = false;
    const QString newTitle = QInputDialog::getText(this, QStringLiteral("提取为新笔记"),
                                                   QStringLiteral("标题"), QLineEdit::Normal,
                                                   suggested, &confirmed);
    if (!confirmed || newTitle.trimmed().isEmpty()) {
        return;
    }
    emit refactorRequested(m_relPath, selStart, selLength, newTitle.trimmed());
}

void NoteTab::updateContent(const NoteDocument& doc, const QString& previewMarkdown)
{
    if (!doc.content.isEmpty() && doc.content != m_editor->toPlainText()) {
        m_loading = true;
        m_editor->setPlainText(doc.content);
        m_loading = false;
    }
    // Store what the editor actually holds: QPlainTextEdit normalises line
    // endings, so comparing with the raw file text would look "edited".
    m_loadedContent = m_editor->toPlainText();
    m_liveSnapshot = m_loadedContent;
    m_lastText = m_loadedContent;
    m_previewSource = previewMarkdown;
    updateBacklinkCount(doc.meta.backlinkCount);
    refreshPreview();
    emitOutline();
    emitStatus();
    hideExternalBanner();
}

void NoteTab::showExternalBanner()
{
    m_banner->show();
}

void NoteTab::hideExternalBanner()
{
    m_banner->hide();
}

void NoteTab::setVaultRoot(const QString& vaultRoot)
{
    m_vaultRoot = vaultRoot;
    if (!m_preview || vaultRoot.trimmed().isEmpty()) {
        return;
    }
    const QString fullNotePath = QDir(vaultRoot).filePath(m_relPath);
    const QString baseDir = QFileInfo(fullNotePath).absolutePath();
    m_preview->document()->setBaseUrl(QUrl::fromLocalFile(baseDir + QLatin1Char('/')));
}

void NoteTab::refreshPreview()
{
    const QString current = m_editor->toPlainText();
    // Once the controller echoes a live preview for exactly this snapshot we
    // render it, so [[links]] stay clickable while typing in split view.
    const QString rawMarkdown =
        (!m_previewSource.isEmpty() && current == m_liveSnapshot) ? m_previewSource : current;
    m_preview->setMarkdown(formatMarkdownForPreview(rawMarkdown, m_title));
    styleDanglingLinks();
}

void NoteTab::styleDanglingLinks()
{
    QTextDocument* document = m_preview->document();

    // 1. Style tables with crisp Typewriter borders & padding.
    QTextFrame* root = document->rootFrame();
    for (QTextFrame* child : root->childFrames()) {
        if (auto* table = qobject_cast<QTextTable*>(child)) {
            QTextTableFormat tf = table->format();
            tf.setBorder(1.0);
            tf.setBorderBrush(m_colors.border);
            tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            tf.setCellPadding(7.0);
            tf.setCellSpacing(0.0);
            tf.setTopMargin(10.0);
            tf.setBottomMargin(12.0);
            table->setFormat(tf);

            if (table->rows() > 0) {
                for (int col = 0; col < table->columns(); ++col) {
                    QTextTableCell headerCell = table->cellAt(0, col);
                    QTextCharFormat hcf = headerCell.format();
                    hcf.setBackground(m_colors.tableHeaderBg.isValid()
                                          ? m_colors.tableHeaderBg
                                          : m_colors.surface);
                    headerCell.setFormat(hcf);
                }
            }
        }
    }

    // 2. Style dangling links, blockquote surfaces, and ==highlights==.
    const QColor quoteBg = m_colors.blockquoteBg.isValid() ? m_colors.blockquoteBg
                                                           : m_colors.surface;
    const QColor markBg = m_colors.highlightBg.isValid() ? m_colors.highlightBg
                                                         : m_colors.selection;
    static const QRegularExpression markRe(QStringLiteral("==([^=\\n]+)=="));

    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().leftMargin() > 0.0 && !block.textList()) {
            QTextBlockFormat bf = block.blockFormat();
            bf.setBackground(quoteBg);
            bf.setTopMargin(4.0);
            bf.setBottomMargin(4.0);
            QTextCursor blockCursor(block);
            blockCursor.setBlockFormat(bf);
        }

        const QString blockText = block.text();
        if (blockText.contains(QStringLiteral("=="))) {
            QList<QRegularExpressionMatch> matches;
            auto it = markRe.globalMatch(blockText);
            while (it.hasNext()) {
                matches.push_back(it.next());
            }
            for (int i = matches.size() - 1; i >= 0; --i) {
                const QRegularExpressionMatch& m = matches.at(i);
                const int start = block.position() + m.capturedStart(0);
                const int len = m.capturedLength(0);
                QTextCursor cursor(document);
                cursor.setPosition(start);
                cursor.setPosition(start + len, QTextCursor::KeepAnchor);
                QTextCharFormat fmt = cursor.charFormat();
                fmt.setBackground(markBg);
                cursor.insertText(m.captured(1), fmt);
            }
        }

        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid()) {
                continue;
            }
            const QString href = fragment.charFormat().anchorHref();
            if (!href.contains(QStringLiteral("dangling=1"))
                && !href.startsWith(QStringLiteral("wikilink-dangling"))) {
                continue;
            }
            QTextCursor cursor(document);
            cursor.setPosition(fragment.position());
            cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
            QTextCharFormat format;
            format.setForeground(m_colors.danglingLink);
            format.setUnderlineStyle(QTextCharFormat::DotLine);
            format.setUnderlineColor(m_colors.danglingLink);
            cursor.mergeCharFormat(format);
        }
    }
}

void NoteTab::handleAnchor(const QUrl& url)
{
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https")) {
        QDesktopServices::openUrl(url);
        return;
    }
    const AnchorInfo info = parseWikilink(url);
    if (info.target.isEmpty() && info.anchor.isEmpty()) {
        return;
    }
    if (!info.anchor.isEmpty()) {
        emit wikilinkClickedWithAnchor(info.target, info.anchor);
    } else {
        emit wikilinkClicked(info.target);
    }
}

void NoteTab::activateWikilink(const QString& target, const QString& anchor)
{
    if (target.isEmpty() && anchor.isEmpty()) {
        return;
    }
    if (!anchor.isEmpty()) {
        emit wikilinkClickedWithAnchor(target, anchor);
    } else {
        emit wikilinkClicked(target);
    }
}

void NoteTab::showHoverCard(const QString& target, bool dangling)
{
    m_hoverTitle->setText(target);
    const auto cached = m_hoverCache.constFind(target);
    if (cached != m_hoverCache.constEnd() && cached->exists) {
        m_hoverBody->setMarkdown(cached->previewMarkdown);
        if (cached->tags.isEmpty()) {
            m_hoverTags->clear();
            m_hoverTags->hide();
        } else {
            QStringList tags;
            for (const QString& tag : cached->tags) {
                tags.append(QLatin1Char('#') + tag);
            }
            m_hoverTags->setText(tags.join(QStringLiteral("  ")));
            m_hoverTags->show();
        }
    } else {
        m_hoverBody->setPlainText(dangling ? QStringLiteral("尚未创建，点击新建")
                                           : QStringLiteral("点击打开"));
        m_hoverTags->hide();
    }

    m_hoverCard->setMinimumWidth(280);
    m_hoverCard->setMaximumWidth(340);
    m_hoverCard->adjustSize();

    QPoint position = QCursor::pos() + QPoint(16, 20);
    const QScreen* screen = QApplication::screenAt(QCursor::pos());
    if (screen) {
        const QRect available = screen->availableGeometry();
        if (position.x() + m_hoverCard->width() > available.right()) {
            position.setX(available.right() - m_hoverCard->width() - 8);
        }
        if (position.y() + m_hoverCard->height() > available.bottom()) {
            position.setY(available.bottom() - m_hoverCard->height() - 8);
        }
    }
    m_hoverCard->move(position);
    m_hoverCard->show();
}

void NoteTab::hideHoverCard()
{
    m_hoverTarget.clear();
    m_hoverCard->hide();
}

void NoteTab::setNoteTitles(const QSet<QString>& titles)
{
    m_noteTitles = titles;
    if (m_highlighter) {
        m_highlighter->setKnownTitles(titles);
    }
}

void NoteTab::setCompletionItems(const QVector<CompletionItem>& items)
{
    m_completionItems = items;
}

void NoteTab::setHeadings(const QString& targetTitle, const QStringList& headings)
{
    m_headingTarget = targetTitle;
    m_headingCache = headings;
    maybeShowCompletion();
}

void NoteTab::setLivePreviewMarkdown(const QString& previewMarkdown)
{
    m_previewSource = previewMarkdown;
    refreshPreview();
}

void NoteTab::setHoverPreviewData(const HoverPreviewData& data)
{
    m_hoverCache.insert(data.targetTitle, data);
    if (m_hoverTarget == data.targetTitle && m_hoverCard->isVisible()) {
        showHoverCard(m_hoverTarget, m_hoverDangling);
    }
}

void NoteTab::showPageFind()
{
    if (m_mode == Mode::Preview) {
        m_mode = Mode::Edit;
        applyMode();
    }
    m_findBar->show();
    if (m_findEdit->text().isEmpty()) {
        const QTextCursor cursor = m_editor->textCursor();
        if (cursor.hasSelection()) {
            m_findEdit->setText(cursor.selectedText());
        }
    }
    m_findEdit->setFocus();
    m_findEdit->selectAll();
    updateFindState();
}

void NoteTab::updateFindState()
{
    if (!m_findBar || m_findBar->isHidden()) {
        return;
    }
    const QString term = m_findEdit->text();
    m_findPositions.clear();
    if (term.isEmpty()) {
        m_findCount->clear();
        if (!m_flashTimer->isActive()) {
            m_editor->setExtraSelections({});
        }
        return;
    }

    const Qt::CaseSensitivity sensitivity = m_findCaseButton->isChecked() ? Qt::CaseSensitive
                                                                          : Qt::CaseInsensitive;
    const QString text = m_editor->toPlainText();
    int index = 0;
    while ((index = text.indexOf(term, index, sensitivity)) >= 0 && m_findPositions.size() < 2000) {
        m_findPositions.append(index);
        index += term.size();
    }

    if (m_findPositions.isEmpty()) {
        m_findCount->setText(QStringLiteral("无"));
        m_editor->setExtraSelections({});
        return;
    }

    QList<QTextEdit::ExtraSelection> selections;
    const QColor allColor = m_colors.dark ? QColor(0x3b, 0x33, 0x1d) : QColor(0xf6, 0xec, 0xcf);
    for (const int position : m_findPositions) {
        QTextEdit::ExtraSelection selection;
        selection.format.setBackground(allColor);
        QTextCursor cursor(m_editor->document());
        cursor.setPosition(position);
        cursor.setPosition(position + term.size(), QTextCursor::KeepAnchor);
        selection.cursor = cursor;
        selections.append(selection);
    }
    m_editor->setExtraSelections(selections);
    m_findCount->setText(QStringLiteral("%1 处").arg(m_findPositions.size()));
}

void NoteTab::runFind(bool backwards)
{
    if (!m_findBar || m_findBar->isHidden()) {
        return;
    }
    const QString term = m_findEdit->text();
    if (term.isEmpty()) {
        return;
    }
    if (m_findPositions.isEmpty()) {
        updateFindState();
    }
    if (m_findPositions.isEmpty()) {
        return;
    }

    const int cursorPosition = m_editor->textCursor().position();
    int target = -1;
    if (backwards) {
        for (int i = 0; i < m_findPositions.size(); ++i) {
            if (m_findPositions.at(i) < cursorPosition) {
                target = i;
            }
        }
        if (target < 0) {
            target = m_findPositions.size() - 1;
        }
    } else {
        for (int i = m_findPositions.size() - 1; i >= 0; --i) {
            if (m_findPositions.at(i) > cursorPosition) {
                target = i;
            }
        }
        if (target < 0) {
            target = 0;
        }
    }

    m_findIndex = target;
    const int position = m_findPositions.at(target);
    QTextCursor cursor(m_editor->document());
    cursor.setPosition(position);
    cursor.setPosition(position + term.size(), QTextCursor::KeepAnchor);
    m_editor->setTextCursor(cursor);
    m_editor->centerCursor();
    m_findCount->setText(QStringLiteral("%1/%2").arg(target + 1).arg(m_findPositions.size()));
}

void NoteTab::flashRange(int start, int length)
{
    m_flashStart = start;
    m_flashLength = length;
    m_flashOn = true;
    m_flashTimer->setProperty("ticks", 0);
    m_flashTimer->start();
    QList<QTextEdit::ExtraSelection> selections;
    QTextEdit::ExtraSelection selection;
    selection.format.setBackground(m_colors.dark ? QColor(0x4a, 0x3c, 0x1e)
                                                  : QColor(0xf6, 0xe3, 0xa8));
    QTextCursor cursor(m_editor->document());
    cursor.setPosition(start);
    cursor.setPosition(start + length, QTextCursor::KeepAnchor);
    selection.cursor = cursor;
    selections.append(selection);
    m_editor->setExtraSelections(selections);
}

void NoteTab::clearFlash()
{
    m_flashTimer->stop();
    m_flashStart = -1;
    m_flashLength = 0;
    m_editor->setExtraSelections({});
}

// --------------------------------------------------------------- completion

bool NoteTab::handleEditorKey(QKeyEvent* event)
{
    if (m_completionCard->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Escape:
            closeCompletion();
            return true;
        case Qt::Key_Up:
            moveCompletion(-1);
            return true;
        case Qt::Key_Down:
            moveCompletion(1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Tab:
            if (m_completionHasItems) {
                acceptCompletion();
                return true;
            }
            break;
        default:
            break;
        }
    }
    if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_F) {
        showPageFind();
        return true;
    }
    return false;
}

void NoteTab::maybeShowCompletion()
{
    if (!m_editor || m_completionCard == nullptr || m_editor->isComposing() || m_loading) {
        closeCompletion();
        return;
    }
    if (m_mode == Mode::Preview) {
        closeCompletion();
        return;
    }

    const QTextCursor cursor = m_editor->textCursor();
    const int position = cursor.position();
    const QString text = m_editor->toPlainText();
    const int open = text.lastIndexOf(QStringLiteral("[["), position);
    if (open < 0) {
        closeCompletion();
        return;
    }

    const QString between = text.mid(open + 2, position - open - 2);
    if (between.contains(QLatin1Char('\n')) || between.contains(QLatin1Char(']'))) {
        closeCompletion();
        return;
    }
    const int existingClose = text.indexOf(QStringLiteral("]]"), open + 2);
    if (existingClose >= 0 && existingClose < position) {
        closeCompletion();
        return;
    }

    QString query = between;
    QString headingQuery;
    bool headingMode = false;
    const int hash = query.indexOf(QLatin1Char('#'));
    if (hash >= 0) {
        headingMode = true;
        headingQuery = query.mid(hash + 1);
        query = query.left(hash);
    }
    if (const int pipe = query.indexOf(QLatin1Char('|')); pipe >= 0) {
        query = query.left(pipe);
    }
    query = query.trimmed();
    headingQuery = headingQuery.trimmed();

    m_completionAnchorStart = open + 2;
    m_completionAnchorEnd = position;
    m_completionHeadingMode = headingMode;

    QVector<QPair<int, int>> scored;  // score, row index
    m_completionList->clear();
    m_completionReplace.clear();

    if (headingMode) {
        QStringList headings;
        if (query.isEmpty()) {
            for (const OutlineEntry& entry : outline()) {
                headings.append(entry.text);
            }
        } else {
            if (m_headingTarget != query) {
                // Ask the controller once per target; the popup re-opens when
                // setNoteHeadings() arrives.
                m_headingTarget = query;
                m_headingCache.clear();
                emit noteHeadingsRequested(query);
                closeCompletion();
                return;
            }
            headings = m_headingCache;
        }

        for (const QString& heading : headings) {
            const QString trimmedHeading = heading.trimmed();
            if (trimmedHeading.isEmpty()) {
                continue;
            }
            const int score = headingQuery.isEmpty() ? 1 : fuzzyScore(headingQuery, trimmedHeading);
            if (score <= 0) {
                continue;
            }
            const int row = m_completionReplace.size();
            m_completionReplace.append(query.isEmpty()
                                           ? trimmedHeading
                                           : query + QStringLiteral("#") + trimmedHeading);
            m_completionList->addItem(trimmedHeading);
            scored.append({score, row});
        }
    } else {
        for (const CompletionItem& item : m_completionItems) {
            const QString trimmedInsert = item.insert.trimmed();
            if (trimmedInsert.isEmpty()) {
                continue;
            }
            int score = 1;
            if (!query.isEmpty()) {
                score = qMax(fuzzyScore(query, item.label), fuzzyScore(query, item.search));
                score = qMax(score, fuzzyScore(query, trimmedInsert));
                if (score <= 0) {
                    continue;
                }
            }
            const int row = m_completionReplace.size();
            m_completionReplace.append(trimmedInsert);
            m_completionList->addItem(item.label);
            scored.append({score, row});
        }
        std::sort(scored.begin(), scored.end(), [](const QPair<int, int>& left,
                                                   const QPair<int, int>& right) {
            return left.first > right.first;
        });
    }

    if (scored.isEmpty()) {
        closeCompletion();
        return;
    }

    // Trim to the top eight while keeping label/insert order aligned.
    QStringList labels;
    QStringList inserts;
    const int keep = qMin(8, scored.size());
    for (int i = 0; i < keep; ++i) {
        const int row = scored.at(i).second;
        labels.append(m_completionList->item(row)->text());
        inserts.append(m_completionReplace.at(row));
    }
    m_completionList->clear();
    m_completionList->addItems(labels);
    m_completionReplace = inserts;
    m_completionList->setCurrentRow(0);

    m_completionHasItems = true;
    m_completionCard->setFixedWidth(260);
    m_completionCard->setFixedHeight(qMin(180, keep * 22 + 8));

    const QRect cursorRect = m_editor->cursorRect();
    QPoint popupPos = m_editor->viewport()->mapToGlobal(cursorRect.bottomLeft());
    popupPos += QPoint(0, 4);
    const QScreen* screen = QApplication::screenAt(popupPos);
    if (screen) {
        const QRect available = screen->availableGeometry();
        if (popupPos.x() + 260 > available.right()) {
            popupPos.setX(available.right() - 260 - 8);
        }
        if (popupPos.y() + m_completionCard->height() > available.bottom()) {
            popupPos.setY(popupPos.y() - m_completionCard->height() - cursorRect.height() - 8);
        }
    }
    m_completionCard->move(popupPos);
    m_completionCard->show();
    m_completionCard->raise();
}

void NoteTab::moveCompletion(int delta)
{
    if (!m_completionHasItems || m_completionList->count() == 0) {
        return;
    }
    int row = m_completionList->currentRow() + delta;
    if (row < 0) {
        row = m_completionList->count() - 1;
    } else if (row >= m_completionList->count()) {
        row = 0;
    }
    m_completionList->setCurrentRow(row);
}

void NoteTab::acceptCompletion()
{
    if (!m_completionHasItems || m_completionCard->isHidden()) {
        return;
    }
    const int row = m_completionList->currentRow();
    if (row < 0 || row >= m_completionReplace.size()) {
        return;
    }

    QTextCursor cursor(m_editor->document());
    cursor.setPosition(m_completionAnchorStart);
    cursor.setPosition(m_completionAnchorEnd, QTextCursor::KeepAnchor);
    cursor.insertText(m_completionReplace.at(row) + QStringLiteral("]]"));
    m_editor->setTextCursor(cursor);
    closeCompletion();
}

void NoteTab::closeCompletion()
{
    m_completionHasItems = false;
    if (m_completionCard) {
        m_completionCard->hide();
    }
    if (m_completionList) {
        m_completionList->clear();
    }
    m_completionReplace.clear();
}

// --------------------------------------------------------------------- theme

void NoteTab::setTheme(const ThemeColors& colors)
{
    m_colors = colors;

    const QColor codeBg = colors.codeBg.isValid() ? colors.codeBg : colors.surface;
    const QColor codeText = colors.codeText.isValid() ? colors.codeText : colors.link;
    const QColor quoteBg = colors.blockquoteBg.isValid() ? colors.blockquoteBg : colors.surface;
    const QColor thBg = colors.tableHeaderBg.isValid() ? colors.tableHeaderBg : colors.surface;

    QString css = QStringLiteral(
        "body { font-family: \"iA Writer Quattro S\", \"Microsoft YaHei UI\", \"Segoe UI\", sans-serif; "
        "font-size: 15px; line-height: 165%; color: %4; }\n"
        "h1 { font-size: 27px; font-weight: 600; color: %1; margin-top: 4px; "
        "margin-bottom: 14px; }\n"
        "h2 { font-size: 22px; font-weight: 600; color: %1; margin-top: 22px; "
        "margin-bottom: 8px; }\n"
        "h3 { font-size: 18px; font-weight: 600; color: %1; margin-top: 16px; "
        "margin-bottom: 6px; }\n"
        "h4 { font-size: 15.5px; font-weight: 600; color: %1; margin-top: 12px; "
        "margin-bottom: 4px; }\n"
        "p { line-height: 165%; margin-top: 6px; margin-bottom: 9px; }\n"
        "li { line-height: 162%; margin-top: 3px; margin-bottom: 4px; }\n"
        "a { color: %2; text-decoration: underline; }\n"
        "code { background-color: %7; color: %8; font-family: \"JetBrains Mono\", \"Cascadia Mono\", Consolas, monospace; "
        "font-size: 13px; padding: 1px 4px; }\n"
        "pre { background-color: %7; color: %4; font-family: \"JetBrains Mono\", \"Cascadia Mono\", Consolas, monospace; "
        "font-size: 13px; border: 1px solid %6; padding: 10px 14px; margin-top: 8px; margin-bottom: 10px; }\n"
        "blockquote { background-color: %9; color: %5; margin-left: 12px; padding: 6px 12px; }\n"
        "table { border-collapse: collapse; margin-top: 10px; margin-bottom: 12px; }\n"
        "th { background-color: %10; color: %1; font-weight: 600; "
        "border: 1px solid %6; padding: 6px 10px; }\n"
        "td { border: 1px solid %6; padding: 6px 10px; }\n"
        "hr { color: %6; }\n")
                      .arg(colors.titleColor().name(), colors.link.name(), colors.surface.name(),
                           colors.text.name(), colors.muted.name(), colors.border.name(),
                           codeBg.name(), codeText.name(), quoteBg.name(), thBg.name());
    m_preview->document()->setDefaultStyleSheet(css);
    refreshPreview();

    if (m_highlighter) {
        m_highlighter->setTheme(colors);
    }
    if (m_findBar != nullptr && !m_findBar->isHidden()) {
        updateFindState();
    } else if (m_editor != nullptr) {
        // Drop stale find highlights painted with the previous palette.
        m_editor->setExtraSelections({});
    }

    const QColor iconColor = colors.dark ? QColor(0xac, 0xac, 0xb2) : QColor(0x4b, 0x4b, 0x52);
    if (m_splitButton) {
        m_splitButton->setIcon(makeIcon(UiIcon::Split, iconColor));
    }
    if (m_moreButton) {
        m_moreButton->setIcon(makeIcon(UiIcon::More, iconColor));
    }
    if (m_modeButton) {
        m_modeButton->setIcon(makeIcon(m_mode == Mode::Edit ? UiIcon::Book : UiIcon::Pencil,
                                       iconColor));
    }
    if (m_hoverCard) {
        m_hoverCard->setStyleSheet(
            QStringLiteral("QFrame#HoverCard { background-color: %1; border: 1px solid %2; "
                           "border-radius: 8px; }"
                           "QLabel#HoverTitle { color: %3; font-size: 13px; font-weight: 600; }"
                           "QTextBrowser#HoverBody { background: transparent; border: none; "
                           "color: %4; font-size: 11px; }"
                           "QLabel#HoverTags { color: %5; font-size: 10px; }")
                .arg(colors.surface.name(), colors.border.name(), colors.text.name(),
                     colors.muted.name(), colors.link.name()));
    }
    if (m_completionCard) {
        m_completionCard->setStyleSheet(
            QStringLiteral("QFrame#CompletionCard { background-color: %1; border: 1px solid %2; "
                           "border-radius: 6px; }"
                           "QListWidget#CompletionList { background: transparent; color: %3; "
                           "font-size: 12px; outline: 0; }"
                           "QListWidget#CompletionList::item { padding: 2px 8px; border-radius: 4px; }"
                           "QListWidget#CompletionList::item:selected { background-color: %4; "
                           "color: %5; }")
                .arg(colors.surface.name(), colors.border.name(), colors.text.name(),
                     colors.selection.name(), colors.titleColor().name()));
    }
}

void NoteTab::applyMode()
{
    const bool showEditor = (m_mode != Mode::Preview);
    const bool showPreview = (m_mode != Mode::Edit);

    m_editor->setVisible(showEditor);
    m_preview->setVisible(showPreview);
    m_splitButton->setChecked(m_mode == Mode::Split);
    m_modeButton->setVisible(m_mode != Mode::Split);

    if (m_mode != Mode::Edit) {
        closeCompletion();
    }

    if (m_mode == Mode::Split) {
        refreshPreview();
        const int half = qMax(240, m_splitter->width() / 2);
        m_splitter->setSizes({half, half});
    } else if (m_mode == Mode::Preview) {
        refreshPreview();
        m_splitter->setSizes({0, 10000});
    } else {
        m_splitter->setSizes({10000, 0});
    }

    const QColor iconColor = m_colors.dark ? QColor(0xac, 0xac, 0xb2) : QColor(0x4b, 0x4b, 0x52);
    m_modeButton->setIcon(makeIcon(m_mode == Mode::Edit ? UiIcon::Book : UiIcon::Pencil,
                                   iconColor));
    m_modeButton->setText(m_mode == Mode::Edit ? QStringLiteral("预览")
                                               : QStringLiteral("编辑"));
    m_modeButton->setToolTip(m_mode == Mode::Edit ? QStringLiteral("切换到渲染阅读视图")
                                                  : QStringLiteral("切换到源码编辑视图"));
}

bool NoteTab::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_findEdit && event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            m_findBar->hide();
            m_editor->setFocus();
            return true;
        }
    }
    if (m_editor != nullptr && watched == m_editor && event->type() == QEvent::FocusOut) {
        closeCompletion();
    }
    if (m_preview != nullptr && watched == m_preview->viewport()) {
        if (event->type() == QEvent::MouseButtonDblClick) {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            if (mouseEvent->button() == Qt::LeftButton
                && m_preview->anchorAt(mouseEvent->pos()).isEmpty()
                && m_mode == Mode::Preview) {
                m_mode = Mode::Edit;
                applyMode();
                m_editor->setFocus();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove) {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            const QString href = m_preview->anchorAt(mouseEvent->pos());
            if (href.startsWith(QStringLiteral("wikilink"))) {
                const AnchorInfo info = parseWikilink(QUrl(href));
                if (!info.target.isEmpty()) {
                    if (info.target != m_hoverTarget || m_hoverCard->isHidden()) {
                        m_hoverTarget = info.target;
                        m_hoverDangling = info.dangling;
                        m_hoverTimer->start();
                    }
                    return QWidget::eventFilter(watched, event);
                }
            }
            m_hoverTimer->stop();
            hideHoverCard();
        } else if (event->type() == QEvent::Leave) {
            m_hoverTimer->stop();
            hideHoverCard();
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace miniobsidian
