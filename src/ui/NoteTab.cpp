#include "ui/NoteTab.h"
#include "contracts/Frontmatter.h"

#include "ui/FuzzyMatch.h"
#include "ui/Icons.h"
#include "ui/MarkdownHighlighter.h"
#include "ui/MarkdownRenderer.h"
#include "ui/ThemeManager.h"
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
#include "ui/WebNoteEditor.h"
#include <QJsonArray>
#include <QJsonObject>
#endif

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextFrame>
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

QString extractFrontmatterHeader(const QString& raw)
{
    return parseFrontmatter(raw).headerText;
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

    // Paste handling: URL-into-selection first, then clipboard image -> vault attachment.
    if (event->matches(QKeySequence::Paste)) {
        if (textCursor().hasSelection()) {
            const QString clip = QApplication::clipboard()->text().trimmed();
            if (clip.startsWith(QLatin1String("http://"))
                || clip.startsWith(QLatin1String("https://"))) {
                const QString selected = textCursor().selectedText();
                textCursor().insertText(QStringLiteral("[%1](%2)").arg(selected, clip));
                event->accept();
                return;
            }
        }
        const QMimeData* mime = QApplication::clipboard()->mimeData();
        if (mime && mime->hasImage() && m_pasteImageHandler) {
            const QImage img = qvariant_cast<QImage>(mime->imageData());
            if (!img.isNull() && m_pasteImageHandler(img)) {
                event->accept();
                return;
            }
        }
    }

    const QString editorCmd = m_hotkeys.matchEditorCommand(event);
    if (!editorCmd.isEmpty()) {
        if (editorCmd.startsWith(QStringLiteral("editor:set-heading-"))) {
            const int lvl = editorCmd.mid(19).toInt();
            if (lvl >= 1 && lvl <= 6) {
                applyHeadingLevel(lvl);
                event->accept();
                return;
            }
        } else if (editorCmd == QLatin1String("editor:toggle-bold")) {
            wrapSelection(QStringLiteral("**"), QStringLiteral("**"));
            event->accept();
            return;
        } else if (editorCmd == QLatin1String("editor:toggle-italics")) {
            wrapSelection(QStringLiteral("*"), QStringLiteral("*"));
            event->accept();
            return;
        } else if (editorCmd == QLatin1String("editor:insert-link")) {
            QTextCursor cursor = textCursor();
            if (cursor.hasSelection()) {
                const QString sel = cursor.selectedText();
                const int start = cursor.selectionStart();
                cursor.insertText(QStringLiteral("[%1](url)").arg(sel));
                cursor.setPosition(start + sel.size() + 3);
                cursor.setPosition(start + sel.size() + 6, QTextCursor::KeepAnchor);
                setTextCursor(cursor);
            } else {
                const int pos = cursor.position();
                cursor.insertText(QStringLiteral("[](url)"));
                cursor.setPosition(pos + 1);
                setTextCursor(cursor);
            }
            event->accept();
            return;
        } else if (editorCmd == QLatin1String("editor:swap-line-up")) {
            moveCurrentLine(-1);
            event->accept();
            return;
        } else if (editorCmd == QLatin1String("editor:swap-line-down")) {
            moveCurrentLine(1);
            event->accept();
            return;
        } else if (editorCmd == QLatin1String("editor:delete-paragraph")) {
            deleteCurrentLine();
            event->accept();
            return;
        } else if (editorCmd == QLatin1String("editor:toggle-highlight")) {
            wrapSelection(QStringLiteral("=="), QStringLiteral("=="));
            event->accept();
            return;
        }
    }

    if (!m_composing && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        && event->modifiers() == Qt::NoModifier && handleListReturn()) {
        event->accept();
        return;
    }

    if (!m_composing && (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab)
        && handleListIndent(event->key() == Qt::Key_Backtab
                            || (event->modifiers() & Qt::ShiftModifier))) {
        event->accept();
        return;
    }

    if (!m_composing && handleAutoPair(event)) {
        event->accept();
        return;
    }

    QPlainTextEdit::keyPressEvent(event);
}

void NoteEditor::wrapSelection(const QString& prefix,
                               const QString& suffix,
                               const QString& placeholder)
{
    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();
    if (cursor.hasSelection()) {
        const QString sel = cursor.selectedText();
        if (sel.size() >= prefix.size() + suffix.size()
            && sel.startsWith(prefix) && sel.endsWith(suffix)) {
            const QString inner = sel.mid(prefix.size(), sel.size() - prefix.size() - suffix.size());
            const int start = cursor.selectionStart();
            cursor.insertText(inner);
            cursor.setPosition(start);
            cursor.setPosition(start + inner.size(), QTextCursor::KeepAnchor);
        } else {
            const int start = cursor.selectionStart();
            cursor.insertText(prefix + sel + suffix);
            cursor.setPosition(start + prefix.size());
            cursor.setPosition(start + prefix.size() + sel.size(), QTextCursor::KeepAnchor);
        }
    } else {
        const int pos = cursor.position();
        cursor.insertText(prefix + placeholder + suffix);
        cursor.setPosition(pos + prefix.size());
        if (!placeholder.isEmpty()) {
            cursor.setPosition(pos + prefix.size() + placeholder.size(), QTextCursor::KeepAnchor);
        }
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
}

bool NoteEditor::handleListReturn()
{
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) {
        return false;
    }
    const QString blockText = cursor.block().text();
    const int col = cursor.positionInBlock();
    if (col < blockText.size()) {
        return false;
    }

    static const QRegularExpression taskRe(
        QStringLiteral("^([ \\t]*(?:[-*+]|\\d+\\.)[ \\t]+)\\[[ xX]\\]([ \\t]+)(.*)$"));
    const QRegularExpressionMatch tm = taskRe.match(blockText);
    if (tm.hasMatch()) {
        if (tm.captured(3).trimmed().isEmpty()) {
            cursor.beginEditBlock();
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            cursor.endEditBlock();
            return true;
        }
        QString nextPrefix = tm.captured(1);
        static const QRegularExpression olPrefixRe(QStringLiteral("^([ \\t]*)(\\d+)(\\.[ \\t]+)$"));
        const QRegularExpressionMatch olm = olPrefixRe.match(nextPrefix);
        if (olm.hasMatch()) {
            nextPrefix = olm.captured(1)
                + QString::number(olm.captured(2).toInt() + 1)
                + olm.captured(3);
        }
        cursor.insertText(QStringLiteral("\n") + nextPrefix + QStringLiteral("[ ]") + tm.captured(2));
        return true;
    }

    static const QRegularExpression ulRe(QStringLiteral("^([ \\t]*[-*+][ \\t]+)(.*)$"));
    const QRegularExpressionMatch ulm = ulRe.match(blockText);
    if (ulm.hasMatch()) {
        if (ulm.captured(2).trimmed().isEmpty()) {
            cursor.beginEditBlock();
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            cursor.endEditBlock();
            return true;
        }
        cursor.insertText(QStringLiteral("\n") + ulm.captured(1));
        return true;
    }

    static const QRegularExpression olRe(QStringLiteral("^([ \\t]*)(\\d+)(\\.[ \\t]+)(.*)$"));
    const QRegularExpressionMatch olm = olRe.match(blockText);
    if (olm.hasMatch()) {
        if (olm.captured(4).trimmed().isEmpty()) {
            cursor.beginEditBlock();
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            cursor.endEditBlock();
            return true;
        }
        cursor.insertText(QStringLiteral("\n") + olm.captured(1)
                          + QString::number(olm.captured(2).toInt() + 1)
                          + olm.captured(3));
        return true;
    }
    return false;
}

bool NoteEditor::handleListIndent(bool dedent)
{
    QTextCursor cursor = textCursor();
    QTextDocument* doc = document();
    const int startBlock = doc->findBlock(cursor.selectionStart()).blockNumber();
    const int endPos = cursor.hasSelection() ? qMax(cursor.selectionStart(), cursor.selectionEnd() - 1)
                                             : cursor.position();
    const int endBlock = doc->findBlock(endPos).blockNumber();

    static const QRegularExpression listStartRe(QStringLiteral("^[ \\t]*(?:[-*+]|\\d+\\.)\\s"));
    const bool isMultiBlock = (endBlock > startBlock);
    if (!isMultiBlock && !listStartRe.match(cursor.block().text()).hasMatch() && !dedent) {
        return false;
    }

    cursor.beginEditBlock();
    for (int b = startBlock; b <= endBlock; ++b) {
        const QTextBlock blk = doc->findBlockByNumber(b);
        if (!blk.isValid()) {
            continue;
        }
        QTextCursor bc(blk);
        const QString line = blk.text();
        if (!dedent) {
            bc.movePosition(QTextCursor::StartOfBlock);
            bc.insertText(QStringLiteral("  "));
        } else if (line.startsWith(QLatin1Char('\t'))) {
            bc.movePosition(QTextCursor::StartOfBlock);
            bc.deleteChar();
        } else if (line.startsWith(QStringLiteral("  "))) {
            bc.movePosition(QTextCursor::StartOfBlock);
            bc.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 2);
            bc.removeSelectedText();
        } else if (line.startsWith(QLatin1Char(' '))) {
            bc.movePosition(QTextCursor::StartOfBlock);
            bc.deleteChar();
        }
    }
    cursor.endEditBlock();
    return true;
}

bool NoteEditor::handleAutoPair(QKeyEvent* event)
{
    const QString text = event->text();
    if (text.size() != 1 || (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        return false;
    }
    const QChar ch = text.at(0);
    static const QHash<QChar, QChar> kPairs{
        {QLatin1Char('['), QLatin1Char(']')},
        {QLatin1Char('('), QLatin1Char(')')},
        {QLatin1Char('"'), QLatin1Char('"')},
        {QLatin1Char('`'), QLatin1Char('`')},
        {QLatin1Char('*'), QLatin1Char('*')},
        {QLatin1Char('~'), QLatin1Char('~')},
        {QLatin1Char('='), QLatin1Char('=')},
    };
    if (!kPairs.contains(ch)) {
        return false;
    }

    QTextCursor cursor = textCursor();
    if (cursor.hasSelection()) {
        wrapSelection(QString(ch), QString(kPairs.value(ch)));
        return true;
    }

    if (ch == QLatin1Char('[')) {
        const QString docText = toPlainText();
        const int pos = cursor.position();
        if (pos > 0 && docText.at(pos - 1) == QLatin1Char('[')
            && docText.mid(pos, 2) != QStringLiteral("]]")) {
            cursor.insertText(QStringLiteral("[]]"));
            cursor.setPosition(pos + 1);
            setTextCursor(cursor);
            return true;
        }
    }
    return false;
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

    buildPropertiesPanel();
    layout->addWidget(m_propsContainer);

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
    m_editor->setPasteImageHandler(
        [this](const QImage& image) { return handlePasteImage(image); });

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

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (WebNoteEditor::isRuntimeEnabled()) {
        m_webEditor = new WebNoteEditor(this);
        layout->addWidget(m_webEditor, 1);

        m_webSyncTimer = new QTimer(this);
        m_webSyncTimer->setSingleShot(true);
        m_webSyncTimer->setInterval(260);
        connect(m_webSyncTimer, &QTimer::timeout, this, &NoteTab::flushPendingWebSync);

        connect(m_webEditor, &WebNoteEditor::contentChanged, this, [this](const QString& text) {
            if (m_loading || text == m_lastText) {
                return;
            }
            m_lastText = text;
            m_pendingWebText = text;
            if (m_webSyncTimer) {
                m_webSyncTimer->start();
            }
            emit saveRequested(m_relPath, m_lastText);
        });
        connect(m_webEditor, &WebNoteEditor::wikilinkClicked, this,
                [this](const QString& target, const QString& anchor) {
                    activateWikilink(target, anchor);
                });
        connect(m_webEditor, &WebNoteEditor::externalUrlClicked, this,
                [](const QUrl& url) { QDesktopServices::openUrl(url); });
        connect(m_webEditor, &WebNoteEditor::hoverPreviewRequested, this,
                [this](const QString& target, const QString& fromRel, const QPoint& pos) {
                    if (target.trimmed().isEmpty()) {
                        return;
                    }
                    const bool dangling = !m_noteTitles.contains(target.trimmed().toCaseFolded());
                    m_hoverTarget = target;
                    m_hoverDangling = dangling;
                    emit hoverPreviewRequested(target, fromRel.isEmpty() ? m_relPath : fromRel);
                    showHoverCard(target, dangling, pos);
                });
        connect(m_webEditor, &WebNoteEditor::hoverPreviewHidden, this, &NoteTab::hideHoverCard);
        connect(m_webEditor, &WebNoteEditor::noteHeadingsRequested, this,
                &NoteTab::noteHeadingsRequested);
        connect(m_webEditor, &WebNoteEditor::embedRequested, this,
                [this](const QString& key, const QString& target, const QString& anchor) {
                    emit embedRequested(m_relPath, key, target, anchor);
                });
        connect(m_webEditor, &WebNoteEditor::pasteImageRequested, this,
                [this](const QImage& image) { handlePasteImage(image); });
        connect(m_webEditor, &WebNoteEditor::zoomChanged, this, [this](double scale) {
            const double clamped = qBound(0.6, scale, 2.2);
            if (!qFuzzyCompare(m_zoomScale, clamped)) {
                m_zoomScale = clamped;
                emit zoomChanged(clamped);
            }
        });
        connect(m_webEditor, &WebNoteEditor::renameRequested, this, [this](const QString& newTitle) {
            const QString trimmed = newTitle.trimmed();
            if (!trimmed.isEmpty() && trimmed != m_title) {
                emit renameRequested(m_relPath, trimmed);
            }
        });
        connect(m_webEditor, &WebNoteEditor::journalDateClicked, this, [this](const QString& isoDate) {
            const QDate dt = QDate::fromString(isoDate.trimmed(), QStringLiteral("yyyy-MM-dd"));
            if (dt.isValid()) {
                emit journalDateRequested(dt);
            }
        });
        connect(m_webEditor, &WebNoteEditor::activeLineChanged, this, [this](int lineNumber) {
            emit cursorLineChanged(lineNumber);
        });
        connect(m_webEditor, &WebNoteEditor::propertyTypeChanged, this,
                [this](const QString& key, const QString& type) {
                    setPropertyType(key, type);
                });
        connect(m_webEditor, &WebNoteEditor::contextMenuRequested, this,
                [this](const QString& selectedText,
                       int selStart,
                       int selLength,
                       bool canRefactor,
                       const QPoint& globalPos) {
                    QMenu menu(this);
                    QAction* copyAct = menu.addAction(QStringLiteral("复制"));
                    copyAct->setEnabled(!selectedText.isEmpty());

                    const QClipboard* cb = QApplication::clipboard();
                    const QMimeData* mime = cb ? cb->mimeData() : nullptr;
                    const bool hasPasteData = mime && (mime->hasImage() || (cb && !cb->text().isEmpty()));
                    QAction* pasteAct = menu.addAction(QStringLiteral("粘贴"));
                    pasteAct->setEnabled(m_mode != Mode::Preview && hasPasteData);

                    menu.addSeparator();
                    QAction* sendToAi = menu.addAction(QStringLiteral("发送到 Claudian…"));
                    sendToAi->setEnabled(!selectedText.trimmed().isEmpty());
                    QAction* extract = menu.addAction(QStringLiteral("提取为新笔记…"));
                    extract->setEnabled(canRefactor && selLength > 0);

                    const QPoint popupPos = globalPos.isNull() ? QCursor::pos() : globalPos;
                    QAction* chosen = menu.exec(popupPos);
                    if (!chosen) {
                        return;
                    }
                    if (chosen == copyAct) {
                        if (QClipboard* writeCb = QApplication::clipboard()) {
                            writeCb->setText(selectedText);
                        }
                    } else if (chosen == pasteAct) {
                        if (mime && mime->hasImage()) {
                            const QImage img = qvariant_cast<QImage>(mime->imageData());
                            if (!img.isNull() && handlePasteImage(img)) {
                                return;
                            }
                        }
                        if (cb && !cb->text().isEmpty()) {
                            m_webEditor->insertText(cb->text());
                        }
                    } else if (chosen == sendToAi) {
                        if (!selectedText.trimmed().isEmpty()) {
                            emit sendSelectionToAiRequested(m_relPath, selectedText);
                        }
                    } else if (chosen == extract && canRefactor && selLength > 0) {
                        QString suggested = selectedText.split(QLatin1Char('\n')).value(0).trimmed();
                        if (suggested.size() > 40) {
                            suggested = suggested.left(40);
                        }
                        bool confirmed = false;
                        const QString newTitle = QInputDialog::getText(
                            this, QStringLiteral("提取为新笔记"), QStringLiteral("标题"),
                            QLineEdit::Normal, suggested, &confirmed);
                        if (confirmed && !newTitle.trimmed().isEmpty()) {
                            emit refactorRequested(m_relPath, selStart, selLength, newTitle.trimmed());
                        }
                    }
                });
    }
#endif

    auto makeSingleShot = [this](int ms) {
        auto* t = new QTimer(this);
        t->setSingleShot(true);
        t->setInterval(ms);
        return t;
    };
    m_hoverTimer = makeSingleShot(300);
    m_liveTimer = makeSingleShot(150);
    m_flashTimer = new QTimer(this);
    m_flashTimer->setInterval(170);

    buildHoverCard();
    buildCompletionPopup();

    m_loadedContent = m_editor->toPlainText();
    m_liveSnapshot = m_loadedContent;
    m_lastText = m_loadedContent;
    m_previewSource = previewMarkdown;
    m_mode = isBlankOrStubNote(doc.content) ? Mode::Edit : Mode::Preview;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setDocument(m_relPath, m_title, m_loadedContent,
                                 m_mode == Mode::Preview ? QStringLiteral("reading")
                                                         : QStringLiteral("live"));
    }
#endif
    setTheme(m_colors);
    refreshPropertiesPanel();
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
        refreshPropertiesPanel();
        emit saveRequested(m_relPath, current);
        emitOutline();
        emitStatus();
        if (m_mode != Mode::Edit) {
            m_liveTimer->start();
        } else {
            m_liveTimer->stop();
        }
        maybeShowCompletion();
    });
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, [this]() {
        const int block = m_editor->textCursor().blockNumber();
        if (m_highlighter) {
            m_highlighter->setActiveBlockNumber(block);
        }
        emit cursorLineChanged(block);
    });
    connect(m_editor, &QWidget::customContextMenuRequested, this, &NoteTab::showEditorMenu);
    connect(m_preview, &QTextBrowser::anchorClicked, this, &NoteTab::handleAnchor);

    if (QScrollBar* esb = m_editor->verticalScrollBar()) {
        connect(esb, &QScrollBar::valueChanged, this, [this](int val) {
            if (m_mode != Mode::Split || m_syncingScroll) {
                return;
            }
            QScrollBar* psb = m_preview ? m_preview->verticalScrollBar() : nullptr;
            if (!psb || psb->maximum() <= 0) {
                return;
            }
            QScrollBar* selfBar = m_editor->verticalScrollBar();
            const qreal ratio = (selfBar && selfBar->maximum() > 0)
                ? static_cast<qreal>(val) / static_cast<qreal>(selfBar->maximum())
                : 0.0;
            m_syncingScroll = true;
            psb->setValue(qRound(ratio * psb->maximum()));
            m_syncingScroll = false;
        });
    }
    if (QScrollBar* psb = m_preview->verticalScrollBar()) {
        connect(psb, &QScrollBar::valueChanged, this, [this](int val) {
            if (m_mode != Mode::Split || m_syncingScroll) {
                return;
            }
            QScrollBar* esb = m_editor ? m_editor->verticalScrollBar() : nullptr;
            if (!esb || esb->maximum() <= 0) {
                return;
            }
            QScrollBar* selfBar = m_preview->verticalScrollBar();
            const qreal ratio = (selfBar && selfBar->maximum() > 0)
                ? static_cast<qreal>(val) / static_cast<qreal>(selfBar->maximum())
                : 0.0;
            m_syncingScroll = true;
            esb->setValue(qRound(ratio * esb->maximum()));
            m_syncingScroll = false;
        });
    }
}

void NoteTab::setHotkeys(const HotkeyManager& hotkeys)
{
    m_hotkeys = hotkeys;
    if (m_editor) {
        m_editor->setHotkeys(hotkeys);
    }
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setHotkeys(hotkeys.toWebEditorKeymap());
    }
#endif
}

void NoteTab::setZoomScale(double scale)
{
    const double clamped = qBound(0.6, scale, 2.2);
    m_zoomScale = clamped;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setZoom(clamped);
    }
#endif
    if (m_editor) {
        QFont f = m_editor->font();
        f.setPointSizeF(11.5 * clamped);
        m_editor->setFont(f);
        m_editor->setTabStopDistance(
            m_editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * m_tabSize);
    }
    if (m_preview && m_preview->document()) {
        QFont pf = m_preview->document()->defaultFont();
        pf.setPointSizeF(11.5 * clamped);
        m_preview->document()->setDefaultFont(pf);
    }
}

void NoteTab::setReadableLineLength(bool enabled)
{
    m_readableLineLength = enabled;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setReadableLineLength(enabled);
    }
#endif
    updateEditorMargins();
    updatePreviewMargins();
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
    layout->setContentsMargins(10, 2, 10, 2);
    layout->setSpacing(4);

    auto makeBarBtn = [bar](const QString& objName, int iconSz, int boxSz, const QString& tip) {
        auto* b = new QToolButton(bar);
        b->setObjectName(objName);
        b->setIconSize(QSize(iconSz, iconSz));
        b->setFixedSize(boxSz, boxSz);
        if (!tip.isEmpty()) { b->setToolTip(tip); }
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_backButton = makeBarBtn(QStringLiteral("ModeToggle"), 14, 22, QStringLiteral("后退 (Alt+Left)"));
    m_backButton->setIcon(makeIcon(UiIcon::ArrowLeft));
    connect(m_backButton, &QToolButton::clicked, this, &NoteTab::navigateBackRequested);
    layout->addWidget(m_backButton);

    m_forwardButton = makeBarBtn(QStringLiteral("ModeToggle"), 14, 22, QStringLiteral("前进 (Alt+Right)"));
    m_forwardButton->setIcon(makeIcon(UiIcon::ArrowRight));
    connect(m_forwardButton, &QToolButton::clicked, this, &NoteTab::navigateForwardRequested);
    layout->addWidget(m_forwardButton);

    m_breadcrumb = new QLabel(bar);
    m_breadcrumb->setObjectName(QStringLiteral("Breadcrumb"));
    m_breadcrumb->setTextFormat(Qt::RichText);
    m_breadcrumb->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
    m_breadcrumb->setOpenExternalLinks(false);
    connect(m_breadcrumb, &QLabel::linkActivated, this, [this](const QString& folderRel) {
        if (!folderRel.isEmpty()) { emit folderBreadcrumbClicked(folderRel); }
    });
    layout->addWidget(m_breadcrumb);

    m_badgeButton = new QToolButton(bar);
    m_badgeButton->setObjectName(QStringLiteral("BacklinkBadge"));
    m_badgeButton->setCursor(Qt::PointingHandCursor);
    m_badgeButton->setFixedHeight(18);
    layout->addWidget(m_badgeButton);
    layout->addStretch();

    m_moreButton = makeBarBtn(QStringLiteral("ModeToggle"), 16, 24, QStringLiteral("更多"));
    connect(m_moreButton, &QToolButton::clicked, this, [this]() {
        QMenu menu(this);
        auto addModeAct = [&](const QString& label, bool checked) {
            QAction* a = menu.addAction(label);
            a->setCheckable(true);
            a->setChecked(checked);
            return a;
        };
        const bool isLive = m_mode == Mode::Edit && (!m_highlighter || m_highlighter->isLivePreviewEnabled());
        const bool isSource = m_mode == Mode::Source || (m_mode == Mode::Edit && m_highlighter && !m_highlighter->isLivePreviewEnabled());
        QAction* liveAct = addModeAct(QStringLiteral("实时预览模式"), isLive);
        QAction* sourceAct = addModeAct(QStringLiteral("源码模式"), isSource);
        QAction* readingAct = addModeAct(QStringLiteral("阅读模式"), m_mode == Mode::Preview);
        menu.addSeparator();
        QAction* localGraph = menu.addAction(QStringLiteral("打开局部图谱"));
        QAction* rename = menu.addAction(QStringLiteral("重命名"));
        menu.addSeparator();
        QAction* remove = menu.addAction(QStringLiteral("删除笔记"));
        QAction* chosen = menu.exec(QCursor::pos());
        if (!chosen) { return; }
        if (chosen == liveAct || chosen == sourceAct || chosen == readingAct) {
            if (m_highlighter && chosen != readingAct) {
                m_highlighter->setLivePreviewEnabled(chosen == liveAct);
            }
            m_mode = (chosen == readingAct) ? Mode::Preview : (chosen == sourceAct ? Mode::Source : Mode::Edit);
            applyMode();
        } else if (chosen == localGraph) {
            emit localGraphRequested(m_relPath);
        } else if (chosen == rename) {
            bool confirmed = false;
            const QString newTitle = QInputDialog::getText(this, QStringLiteral("重命名"), QStringLiteral("标题"),
                                                           QLineEdit::Normal, m_title, &confirmed).trimmed();
            if (confirmed && !newTitle.isEmpty() && newTitle != m_title) {
                emit renameRequested(m_relPath, newTitle);
            }
        } else if (chosen == remove) {
            emit deleteRequested(m_relPath);
        }
    });
    layout->addWidget(m_moreButton);

    m_splitButton = makeBarBtn(QStringLiteral("SplitToggle"), 15, 24, QStringLiteral("编辑与预览分栏对照"));
    m_splitButton->setCheckable(true);
    m_splitButton->setIcon(makeIcon(UiIcon::Split));
    m_splitButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    layout->addWidget(m_splitButton);

    m_modeButton = makeBarBtn(QStringLiteral("ModeToggle"), 15, 24, {});
    m_modeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    layout->addWidget(m_modeButton);
}

void NoteTab::buildFindBar()
{
    m_findBar = new QWidget(this);
    m_findBar->setObjectName(QStringLiteral("FindBar"));
    auto* outerLayout = new QVBoxLayout(m_findBar);
    outerLayout->setContentsMargins(14, 4, 10, 4);
    outerLayout->setSpacing(4);

    auto* findRow = new QHBoxLayout();
    findRow->setContentsMargins(0, 0, 0, 0);
    findRow->setSpacing(4);

    auto makeButton = [this](const QString& text, const QString& tooltip) {
        auto* button = new QToolButton(m_findBar);
        button->setObjectName(QStringLiteral("FindButton"));
        button->setText(text);
        button->setToolTip(tooltip);
        button->setFixedSize(22, 22);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };

    m_replaceToggle = makeButton(QStringLiteral("▸"), QStringLiteral("展开/收起替换（Ctrl+H）"));
    m_replaceToggle->setCheckable(true);

    auto makeFindEdit = [this](QWidget* parent, const QString& placeholder) {
        auto* edit = new QLineEdit(parent);
        edit->setObjectName(QStringLiteral("FindInput"));
        edit->setPlaceholderText(placeholder);
        edit->setFixedHeight(22);
        edit->setClearButtonEnabled(true);
        edit->installEventFilter(this);
        return edit;
    };
    m_findEdit = makeFindEdit(m_findBar, QStringLiteral("在笔记内查找"));

    m_findCount = new QLabel(m_findBar);
    m_findCount->setObjectName(QStringLiteral("FindCount"));

    auto* prevButton = makeButton(QStringLiteral("↑"), QStringLiteral("上一处（Shift+Enter）"));
    auto* nextButton = makeButton(QStringLiteral("↓"), QStringLiteral("下一处（Enter）"));
    m_findCaseButton = makeButton(QStringLiteral("Aa"), QStringLiteral("区分大小写"));
    m_findCaseButton->setCheckable(true);
    auto* closeButton = makeButton(QStringLiteral("×"), QStringLiteral("关闭（Esc）"));

    findRow->addWidget(m_replaceToggle);
    findRow->addWidget(m_findEdit, 1);
    findRow->addWidget(m_findCount);
    findRow->addWidget(m_findCaseButton);
    findRow->addWidget(prevButton);
    findRow->addWidget(nextButton);
    findRow->addWidget(closeButton);
    outerLayout->addLayout(findRow);

    m_replaceRow = new QWidget(m_findBar);
    auto* replaceLayout = new QHBoxLayout(m_replaceRow);
    replaceLayout->setContentsMargins(26, 0, 0, 0);
    replaceLayout->setSpacing(4);
    m_replaceEdit = makeFindEdit(m_replaceRow, QStringLiteral("替换为…"));

    auto makeRepBtn = [](QWidget* p, const QString& text) {
        auto* b = new QToolButton(p);
        b->setObjectName(QStringLiteral("FindButton"));
        b->setText(text);
        b->setFixedHeight(22);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto* replaceOneBtn = makeRepBtn(m_replaceRow, QStringLiteral("替换"));
    auto* replaceAllBtn = makeRepBtn(m_replaceRow, QStringLiteral("全部替换"));

    replaceLayout->addWidget(m_replaceEdit, 1);
    replaceLayout->addWidget(replaceOneBtn);
    replaceLayout->addWidget(replaceAllBtn);
    m_replaceRow->hide();
    outerLayout->addWidget(m_replaceRow);
    m_findBar->hide();

    connect(m_replaceToggle, &QToolButton::toggled, this, [this](bool open) {
        m_replaceRow->setVisible(open);
        m_replaceToggle->setText(open ? QStringLiteral("▾") : QStringLiteral("▸"));
    });
    connect(m_findEdit, &QLineEdit::textChanged, this, [this]() {
        m_findIndex = -1;
        updateFindState();
    });
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this]() {
        runFind((QApplication::keyboardModifiers() & Qt::ShiftModifier) != 0);
    });
    connect(m_replaceEdit, &QLineEdit::returnPressed, this, &NoteTab::replaceCurrentMatch);
    connect(prevButton, &QToolButton::clicked, this, [this]() { runFind(true); });
    connect(nextButton, &QToolButton::clicked, this, [this]() { runFind(false); });
    connect(replaceOneBtn, &QToolButton::clicked, this, &NoteTab::replaceCurrentMatch);
    connect(replaceAllBtn, &QToolButton::clicked, this, &NoteTab::replaceAllMatches);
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
    connect(m_completionList, &QListWidget::itemClicked, this, [this](QListWidgetItem*) { acceptCompletion(); });
}

void NoteTab::updateBreadcrumb()
{
    QString path = m_relPath;
    if (path.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        path.chop(3);
    }
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        m_breadcrumb->clear();
        m_breadcrumb->setToolTip(QString());
        return;
    }
    QStringList htmlParts;
    QString accFolder;
    for (int i = 0; i < parts.size() - 1; ++i) {
        const QString& seg = parts.at(i);
        accFolder = accFolder.isEmpty() ? seg : (accFolder + QLatin1Char('/') + seg);
        const QString disp = (parts.size() >= 3 && i > 0 && seg.size() > 14)
            ? (seg.left(12) + QStringLiteral("…"))
            : seg;
        htmlParts.append(QStringLiteral("<a href=\"%1\" style=\"color:inherit; text-decoration:none;\">%2</a>")
                             .arg(accFolder.toHtmlEscaped(), disp.toHtmlEscaped()));
    }
    htmlParts.append(parts.last().toHtmlEscaped());
    m_breadcrumb->setText(htmlParts.join(QStringLiteral(" / ")));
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
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && m_mode != Mode::Split) {
        return m_lastText;
    }
#endif
    return m_editor->toPlainText();
}

QVector<OutlineEntry> NoteTab::outline() const
{
    QVector<OutlineEntry> entries;
    const QString sourceText = content();
    const QStringList lines = sourceText.split(QLatin1Char('\n'));
    int index = 0;

    // Skip leading YAML frontmatter block
    if (!lines.isEmpty() && lines.first().trimmed() == QLatin1String("---")) {
        for (int i = 1; i < lines.size() && i < 512; ++i) {
            const QString t = lines.at(i).trimmed();
            if (t == QLatin1String("---") || t == QLatin1String("...")) {
                index = i + 1;
                break;
            }
        }
    }

    bool inFence = false;
    QChar fenceChar;
    int fenceLen = 0;
    for (; index < lines.size(); ++index) {
        const QString& line = lines.at(index);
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
                    continue;
                }
            }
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
            continue;
        }

        int hashes = 0;
        while (hashes < line.size() && hashes < 6 && line.at(hashes) == QLatin1Char('#')) {
            ++hashes;
        }
        if (hashes == 0 || line.size() <= hashes || !line.at(hashes).isSpace()) {
            continue;
        }
        QString text = line.mid(hashes + 1).trimmed();
        while (text.endsWith(QLatin1Char('#')) && text.size() > 1
               && text.at(text.size() - 2).isSpace()) {
            text.chop(1);
            text = text.trimmed();
        }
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
    const QString term = highlightTerm.trimmed();
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && m_mode != Mode::Split) {
        if (m_mode == Mode::Preview && !term.isEmpty()) {
            m_mode = Mode::Edit;
            applyMode();
        }
        m_webEditor->goToLine(lineNumber, term);
        return;
    }
#endif
    if (m_mode == Mode::Preview && term.isEmpty() && lineNumber >= 0 && m_preview) {
        m_preview->scrollToAnchor(QStringLiteral("heading-line-%1").arg(lineNumber));
        return;
    }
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
    if (m_mode == Mode::Split && m_preview) {
        m_preview->scrollToAnchor(QStringLiteral("heading-line-%1").arg(lineNumber));
    }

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
    const bool hasSel = m_editor->textCursor().hasSelection();
    QAction* sendToAi = menu->addAction(QStringLiteral("发送到 Claudian…"));
    sendToAi->setEnabled(hasSel);
    QAction* extract = menu->addAction(QStringLiteral("提取为新笔记…"));
    extract->setEnabled(hasSel);
    QAction* chosen = menu->exec(m_editor->viewport()->mapToGlobal(position));
    const bool sendAiChosen = (chosen == sendToAi);
    const bool extractChosen = (chosen == extract);
    delete menu;

    if (sendAiChosen) {
        QString selected = m_editor->textCursor().selectedText();
        selected.replace(QChar(0x2029), QLatin1Char('\n'));
        if (!selected.trimmed().isEmpty()) {
            emit sendSelectionToAiRequested(m_relPath, selected);
        }
        return;
    }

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
    flushPendingWebSync();
    const QString existingText = m_editor->toPlainText();
    const bool textChanged = (doc.content != existingText);
    if (textChanged) {
        const QTextCursor prevCursor = m_editor->textCursor();
        const int prevBlock = prevCursor.blockNumber();
        const int prevCol = prevCursor.positionInBlock();
        const int prevScroll = m_editor->verticalScrollBar()
            ? m_editor->verticalScrollBar()->value()
            : 0;

        m_loading = true;
        m_editor->setPlainText(doc.content);
        m_loading = false;

        const QTextBlock targetBlock = m_editor->document()->findBlockByNumber(
            qBound(0, prevBlock, qMax(0, m_editor->document()->blockCount() - 1)));
        if (targetBlock.isValid()) {
            QTextCursor restored(targetBlock);
            const int maxCol = qMax(0, targetBlock.text().size());
            restored.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qMin(prevCol, maxCol));
            m_editor->setTextCursor(restored);
        }
        if (m_editor->verticalScrollBar()) {
            m_editor->verticalScrollBar()->setValue(prevScroll);
        }
    }

    // Store what the editor actually holds: QPlainTextEdit normalises line
    // endings, so comparing with the raw file text would look "edited".
    m_loadedContent = m_editor->toPlainText();
    m_liveSnapshot = m_loadedContent;
    m_lastText = m_loadedContent;
    const bool previewChanged = (previewMarkdown != m_previewSource);
    m_previewSource = previewMarkdown;
    updateBacklinkCount(doc.meta.backlinkCount);
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && textChanged) {
        const QString webMode = (m_mode == Mode::Preview)
            ? QStringLiteral("reading")
            : ((m_mode == Mode::Source) ? QStringLiteral("source") : QStringLiteral("live"));
        m_webEditor->setDocument(m_relPath, m_title, m_loadedContent, webMode);
    }
#endif
    if ((textChanged || previewChanged) && m_mode != Mode::Edit && m_mode != Mode::Source) {
        refreshPreview();
    }
    if (textChanged) {
        refreshPropertiesPanel();
        emitOutline();
        emitStatus();
    }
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
    if (m_vaultRoot == vaultRoot) {
        return;
    }
    m_vaultRoot = vaultRoot;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setVaultRoot(vaultRoot);
        m_webEditor->setCustomCss(ThemeManager::instance().loadVaultCustomCss(vaultRoot));
    }
#endif
    if (vaultRoot.trimmed().isEmpty()) {
        return;
    }
    loadObsidianThemeFonts(vaultRoot);
    loadPropertyTypes(vaultRoot);
    refreshPropertiesPanel();
    if (m_editor) {
        m_tabSize = 4;
        QFile appJson(QDir(vaultRoot).filePath(QStringLiteral(".obsidian/app.json")));
        if (appJson.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(appJson.readAll());
            if (doc.isObject() && doc.object().contains(QStringLiteral("tabSize"))) {
                m_tabSize = qBound(2, doc.object().value(QStringLiteral("tabSize")).toInt(4), 8);
            }
        }
        m_editor->setTabStopDistance(
            m_editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * m_tabSize);
    }
    if (!m_preview) {
        return;
    }
    const QString fullNotePath = QDir(vaultRoot).filePath(m_relPath);
    const QString baseDir = QFileInfo(fullNotePath).absolutePath();
    m_preview->document()->setBaseUrl(QUrl::fromLocalFile(baseDir + QLatin1Char('/')));
    refreshPreview();
}

void NoteTab::insertTextAtCursor(const QString& text)
{
    if (text.isEmpty() || !m_editor) {
        return;
    }
    if (m_mode == Mode::Preview) {
        m_mode = Mode::Edit;
        applyMode();
    }
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && m_mode != Mode::Split) {
        m_webEditor->insertText(text);
        return;
    }
#endif
    QTextCursor cursor = m_editor->textCursor();
    cursor.insertText(text);
    m_editor->setTextCursor(cursor);
    m_editor->setFocus();
}

void NoteTab::togglePreviewEditMode()
{
    m_mode = (m_mode == Mode::Preview) ? Mode::Edit : Mode::Preview;
    applyMode();
    if (m_mode != Mode::Preview && m_editor) {
        m_editor->setFocus();
    }
}

void NoteTab::toggleSplitMode()
{
    m_mode = (m_mode == Mode::Split) ? Mode::Edit : Mode::Split;
    applyMode();
    if (m_editor) {
        m_editor->setFocus();
    }
}

bool NoteTab::handlePasteImage(const QImage& image)
{
    if (image.isNull() || m_vaultRoot.trimmed().isEmpty() || !m_editor) {
        return false;
    }

    QString attachSetting = QStringLiteral("./assets");
    QFile appJson(QDir(m_vaultRoot).filePath(QStringLiteral(".obsidian/app.json")));
    if (appJson.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(appJson.readAll());
        if (doc.isObject()) {
            const QString val = doc.object().value(QStringLiteral("attachmentFolderPath")).toString().trimmed();
            if (!val.isEmpty()) {
                attachSetting = val;
            }
        }
    }
    attachSetting.replace(QLatin1Char('\\'), QLatin1Char('/'));

    const QDir vaultDir(m_vaultRoot);
    const QString noteAbs = m_relPath.isEmpty() ? QString() : vaultDir.filePath(m_relPath);
    const QDir noteDir = noteAbs.isEmpty() ? vaultDir : QFileInfo(noteAbs).dir();
    QDir targetDir;
    if (attachSetting == QLatin1String(".") || attachSetting == QLatin1String("./")) {
        targetDir = noteDir;
    } else if (attachSetting.startsWith(QStringLiteral("./"))) {
        targetDir = QDir(noteDir.filePath(attachSetting.mid(2)));
    } else {
        targetDir = QDir(vaultDir.filePath(attachSetting));
    }

    if (!QDir().mkpath(targetDir.absolutePath())) {
        return false;
    }

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMddHHmmss"));
    QString fileName = QStringLiteral("Pasted image %1.png").arg(stamp);
    int suffix = 1;
    while (QFileInfo::exists(targetDir.filePath(fileName))) {
        fileName = QStringLiteral("Pasted image %1-%2.png").arg(stamp).arg(suffix++);
    }

    const QString fullPath = targetDir.filePath(fileName);
    if (!image.save(fullPath, "PNG")) {
        return false;
    }

    invalidateVaultRenderCache(m_vaultRoot);
    const QString wiki = QStringLiteral("![[%1]]").arg(fileName);
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && m_mode != Mode::Split) {
        m_webEditor->insertText(wiki);
        return true;
    }
#endif
    m_editor->textCursor().insertText(wiki);
    return true;
}

void NoteTab::updateEditorMargins()
{
    if (!m_editor) {
        return;
    }
    const int avail = m_editor->width();
    const int hPad = m_readableLineLength
        ? ((m_mode == Mode::Split) ? qMax(20, (avail - 680) / 2) : qMax(42, (avail - 740) / 2))
        : ((m_mode == Mode::Split) ? 20 : 28);
    m_editor->setEditorMargins(hPad, 18, hPad, 24);
}

void NoteTab::enterEditNearPreviewPos(const QPoint& pos)
{
    if (!m_preview || !m_editor) {
        return;
    }
    const QTextCursor previewCursor = m_preview->cursorForPosition(pos);
    QString needle = previewCursor.block().text().trimmed();
    // Strip leading bullets / markers to locate the source line reliably.
    static const QRegularExpression prefixRe(QStringLiteral("^(?:[☐☑•]|\\d+\\.)\\s*"));
    needle.remove(prefixRe);
    if (needle.size() > 36) {
        needle = needle.left(36);
    }

    qreal ratio = 0.0;
    if (QScrollBar* sb = m_preview->verticalScrollBar(); sb && sb->maximum() > 0) {
        ratio = static_cast<qreal>(sb->value()) / static_cast<qreal>(sb->maximum());
    }

    const int totalBlocks = qMax(1, m_editor->document()->blockCount());
    const int approxLine = qBound(0, qRound(ratio * (totalBlocks - 1)), totalBlocks - 1);
    int targetLine = -1;
    if (needle.size() >= 3) {
        const QStringList lines = m_editor->toPlainText().split(QLatin1Char('\n'));
        int bestDist = totalBlocks + 1;
        for (int i = 0; i < lines.size(); ++i) {
            if (lines.at(i).contains(needle, Qt::CaseInsensitive)) {
                const int dist = qAbs(i - approxLine);
                if (dist < bestDist) {
                    bestDist = dist;
                    targetLine = i;
                }
            }
        }
    }
    if (targetLine < 0) {
        targetLine = approxLine;
    }

    m_mode = Mode::Edit;
    applyMode();

    const QTextBlock block = m_editor->document()->findBlockByNumber(targetLine);
    if (block.isValid()) {
        QTextCursor cursor(block);
        m_editor->setTextCursor(cursor);
        m_editor->centerCursor();
    }
    if (m_highlighter) {
        m_highlighter->setActiveBlockNumber(m_editor->textCursor().blockNumber());
    }
    m_editor->setFocus();
}

void NoteTab::updatePreviewMargins()
{
    if (!m_preview || !m_preview->document()) {
        return;
    }
    const int avail = m_preview->viewport() ? m_preview->viewport()->width() : m_preview->width();
    const int hPad = m_readableLineLength
        ? ((m_mode == Mode::Split) ? qMax(24, (avail - 680) / 2) : qMax(42, (avail - 740) / 2))
        : ((m_mode == Mode::Split) ? 20 : 28);
    QTextFrameFormat rootFmt = m_preview->document()->rootFrame()->frameFormat();
    rootFmt.setLeftMargin(hPad);
    rootFmt.setRightMargin(hPad);
    rootFmt.setTopMargin(22);
    rootFmt.setBottomMargin(48);
    m_preview->document()->rootFrame()->setFrameFormat(rootFmt);
}

void NoteTab::refreshPreview()
{
    const QString current = m_editor->toPlainText();
    // Once the controller echoes a live preview for exactly this snapshot we
    // render it, so [[links]] stay clickable while typing in split view.
    const bool usingPreviewSource = (!m_previewSource.isEmpty() && current == m_liveSnapshot);
    QString rawMarkdown = usingPreviewSource ? m_previewSource : current;
    if (usingPreviewSource) {
        const QString fmHeader = extractFrontmatterHeader(current);
        if (!fmHeader.isEmpty()) {
            rawMarkdown.prepend(fmHeader);
        }
    }
    const int avail = (m_preview && m_preview->viewport()) ? m_preview->viewport()->width() : 760;
    const int hPad = m_readableLineLength
        ? ((m_mode == Mode::Split) ? qMax(24, (avail - 680) / 2) : qMax(42, (avail - 740) / 2))
        : ((m_mode == Mode::Split) ? 20 : 28);
    const int maxImgW = m_readableLineLength
        ? qBound(260, avail - hPad * 2 - 28, 720)
        : qMax(260, avail - hPad * 2 - 28);
    const int scrollVal = m_preview->verticalScrollBar() ? m_preview->verticalScrollBar()->value() : 0;
    m_preview->setHtml(renderMarkdownToHtml(rawMarkdown, m_title, m_colors,
                                            m_vaultRoot, m_relPath, maxImgW));
    m_lastRenderedRaw = current;
    m_lastRenderedPreview = usingPreviewSource ? m_previewSource : QString();
    updatePreviewMargins();
    styleDanglingLinks();
    if (m_preview->verticalScrollBar()) {
        m_preview->verticalScrollBar()->setValue(scrollVal);
    }
}

void NoteTab::styleDanglingLinks()
{
    QTextDocument* document = m_preview->document();
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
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
    if (scheme == QLatin1String("task")) {
        QString numStr = url.path();
        if (numStr.startsWith(QLatin1Char('/'))) {
            numStr.remove(0, 1);
        }
        bool ok = false;
        const int lineNo = numStr.toInt(&ok);
        if (ok && lineNo >= 0) {
            toggleTaskAtLine(lineNo);
        }
        return;
    }
    if (scheme == QLatin1String("http")
        || scheme == QLatin1String("https")
        || scheme == QLatin1String("file")) {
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

void NoteTab::showHoverCard(const QString& target, bool dangling, const QPoint& anchorPos)
{
    m_hoverTitle->setText(target);
    const auto cached = m_hoverCache.constFind(target);
    if (cached != m_hoverCache.constEnd() && cached->exists) {
        m_hoverBody->setHtml(renderMarkdownToHtml(cached->previewMarkdown, QString(), m_colors));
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

    const QPoint origin = anchorPos.isNull() ? QCursor::pos() : anchorPos;
    QPoint position = origin + QPoint(16, 20);
    const QScreen* screen = QApplication::screenAt(origin);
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
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setKnownTitles(titles);
    }
#endif
}

void NoteTab::setCompletionItems(const QVector<CompletionItem>& items)
{
    m_completionItems = items;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        QJsonArray arr;
        for (const CompletionItem& item : items) {
            QJsonObject obj;
            obj.insert(QStringLiteral("label"), item.label);
            obj.insert(QStringLiteral("insert"), item.insert);
            obj.insert(QStringLiteral("search"), item.search);
            arr.append(obj);
        }
        m_webEditor->setCompletionItems(arr);
    }
#endif
}

void NoteTab::setHeadings(const QString& targetTitle, const QStringList& headings)
{
    m_headingTarget = targetTitle;
    m_headingCache = headings;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setHeadings(targetTitle, headings);
    }
#endif
    maybeShowCompletion();
}

void NoteTab::setEmbedContent(const QString& key, const QString& markdown)
{
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setEmbedContent(key, markdown);
    }
#else
    Q_UNUSED(key);
    Q_UNUSED(markdown);
#endif
}

void NoteTab::invalidateEmbeds(const QString& suffixFilter)
{
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->invalidateEmbeds(suffixFilter);
    }
#else
    Q_UNUSED(suffixFilter);
#endif
}

void NoteTab::setLivePreviewMarkdown(const QString& previewMarkdown)
{
    const bool changed = (m_previewSource != previewMarkdown);
    m_previewSource = previewMarkdown;
    if (m_mode == Mode::Edit || m_mode == Mode::Source) {
        return;
    }
    const QString current = m_editor ? m_editor->toPlainText() : QString();
    if (!changed && current == m_lastRenderedRaw && previewMarkdown == m_lastRenderedPreview) {
        return;
    }
    refreshPreview();
}

void NoteTab::setHoverPreviewData(const HoverPreviewData& preview)
{
    m_hoverCache.insert(preview.targetTitle, preview);
    if (m_hoverTarget == preview.targetTitle && m_hoverCard->isVisible()) {
        showHoverCard(m_hoverTarget, m_hoverDangling);
    }
}

void NoteTab::showPageFind()
{
    if (m_mode == Mode::Preview) {
        m_mode = Mode::Edit;
        applyMode();
    }
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && m_mode != Mode::Split) {
        m_webEditor->openFind();
        return;
    }
#endif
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

void NoteTab::showPageReplace()
{
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor && m_mode != Mode::Split) {
        if (m_mode == Mode::Preview) {
            m_mode = Mode::Edit;
            applyMode();
        }
        m_webEditor->openReplace();
        return;
    }
#endif
    showPageFind();
    if (m_replaceToggle) {
        m_replaceToggle->setChecked(true);
    }
    if (m_replaceRow) {
        m_replaceRow->show();
    }
    if (m_replaceEdit && !m_findEdit->text().isEmpty()) {
        m_replaceEdit->setFocus();
        m_replaceEdit->selectAll();
    }
}

void NoteTab::replaceCurrentMatch()
{
    if (!m_findEdit || !m_replaceEdit || !m_editor) {
        return;
    }
    const QString needle = m_findEdit->text();
    if (needle.isEmpty()) {
        return;
    }
    const Qt::CaseSensitivity sensitivity =
        (m_findCaseButton && m_findCaseButton->isChecked())
            ? Qt::CaseSensitive
            : Qt::CaseInsensitive;
    const QString replacement = m_replaceEdit->text();
    QTextCursor cursor = m_editor->textCursor();
    if (cursor.hasSelection()
        && cursor.selectedText().compare(needle, sensitivity) == 0) {
        cursor.insertText(replacement);
        m_editor->setTextCursor(cursor);
    }
    updateFindState();
    runFind(false);
}

void NoteTab::replaceAllMatches()
{
    if (!m_findEdit || !m_replaceEdit || !m_editor) {
        return;
    }
    const QString needle = m_findEdit->text();
    if (needle.isEmpty()) {
        return;
    }
    const Qt::CaseSensitivity sensitivity =
        (m_findCaseButton && m_findCaseButton->isChecked())
            ? Qt::CaseSensitive
            : Qt::CaseInsensitive;
    const QString replacement = m_replaceEdit->text();
    const QString source = m_editor->toPlainText();
    QString updated;
    updated.reserve(source.size());
    int pos = 0;
    int count = 0;
    while (true) {
        const int hit = source.indexOf(needle, pos, sensitivity);
        if (hit < 0) {
            updated.append(source.mid(pos));
            break;
        }
        updated.append(source.mid(pos, hit - pos));
        updated.append(replacement);
        pos = hit + needle.size();
        ++count;
    }
    if (count > 0) {
        QTextCursor cursor = m_editor->textCursor();
        cursor.beginEditBlock();
        cursor.select(QTextCursor::Document);
        cursor.insertText(updated);
        cursor.endEditBlock();
    }
    updateFindState();
    if (m_findCount && count > 0) {
        m_findCount->setText(QStringLiteral("已替换 %1 处").arg(count));
    }
}

void NoteTab::toggleTaskAtLine(int lineNumber)
{
    if (!m_editor) {
        return;
    }
    const QTextBlock block = m_editor->document()->findBlockByNumber(lineNumber);
    if (!block.isValid()) {
        return;
    }
    static const QRegularExpression taskRe(
        QStringLiteral("^(\\s*(?:[-*+]|\\d+\\.)\\s+\\[)([ xX])(\\])"));
    const QRegularExpressionMatch m = taskRe.match(block.text());
    if (!m.hasMatch()) {
        return;
    }
    const QString nextMark = (m.captured(2) == QLatin1String(" "))
        ? QStringLiteral("x")
        : QStringLiteral(" ");
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + m.capturedStart(2));
    cursor.setPosition(block.position() + m.capturedEnd(2), QTextCursor::KeepAnchor);
    cursor.insertText(nextMark);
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
    const QString cmd = m_hotkeys.matchEditorCommand(event);
    if (cmd == QLatin1String("editor:open-search")) {
        showPageFind();
        return true;
    }
    if (cmd == QLatin1String("editor:open-search-replace")) {
        showPageReplace();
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

    const QString text = m_editor->toPlainText();
    const bool alreadyClosed = (text.mid(m_completionAnchorEnd, 2) == QStringLiteral("]]"));
    QTextCursor cursor(m_editor->document());
    cursor.setPosition(m_completionAnchorStart);
    cursor.setPosition(m_completionAnchorEnd, QTextCursor::KeepAnchor);
    if (alreadyClosed) {
        cursor.insertText(m_completionReplace.at(row));
        cursor.setPosition(cursor.position() + 2);
    } else {
        cursor.insertText(m_completionReplace.at(row) + QStringLiteral("]]"));
    }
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
    refreshPreview();

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setTheme(colors);
    }
#endif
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
    if (m_backButton) {
        m_backButton->setIcon(makeIcon(UiIcon::ArrowLeft, iconColor));
    }
    if (m_forwardButton) {
        m_forwardButton->setIcon(makeIcon(UiIcon::ArrowRight, iconColor));
    }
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
    if (m_propsContainer) {
        m_propsContainer->setStyleSheet(
            QStringLiteral("QWidget#PropsContainer { border-bottom: 1px solid %1; background: %2; }"
                           "QToolButton#PropsHeaderBtn { border: none; color: %3; font-size: 11px; "
                           "font-weight: 600; padding: 3px 10px; text-align: left; }"
                           "QLabel#PropKeyLabel { color: %3; font-size: 11px; }"
                           "QLineEdit#PropValueEdit { background: %4; color: %5; border: 1px solid %1; "
                           "border-radius: 4px; padding: 2px 6px; font-size: 11px; }")
                .arg(colors.border.name(), colors.panelBg.name(), colors.muted.name(),
                     colors.surface.name(), colors.text.name()));
    }
    if (m_hoverCard) {
        m_hoverCard->setStyleSheet(
            QStringLiteral("QFrame#HoverCard { background-color: %1; border: 1px solid %2; "
                           "border-radius: 9px; }"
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
                           "border-radius: 8px; }"
                           "QListWidget#CompletionList { background: transparent; color: %3; "
                           "font-size: 12px; outline: 0; }"
                           "QListWidget#CompletionList::item { padding: 3px 8px; border-radius: 4px; }"
                           "QListWidget#CompletionList::item:selected { background-color: %4; "
                           "color: %5; }")
                .arg(colors.surface.name(), colors.border.name(), colors.text.name(),
                     colors.selection.name(), colors.titleColor().name()));
    }
}

void NoteTab::flushPendingWebSync()
{
    if (!m_webSyncTimer || !m_webSyncTimer->isActive()) {
        return;
    }
    m_webSyncTimer->stop();
    if (m_editor && m_pendingWebText != m_editor->toPlainText()) {
        m_loading = true;
        m_editor->setPlainText(m_pendingWebText);
        m_loading = false;
        m_lastText = m_editor->toPlainText();
    }
    refreshPropertiesPanel();
    emitOutline();
    emitStatus();
}

void NoteTab::applyMode()
{
    flushPendingWebSync();
    const bool showEditor = (m_mode != Mode::Preview);
    const bool showPreview = (m_mode != Mode::Edit && m_mode != Mode::Source);

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        if (m_mode == Mode::Split) {
            if (m_highlighter && m_editor && m_highlighter->document() != m_editor->document()) {
                m_highlighter->setDocument(m_editor->document());
            }
            m_webEditor->hide();
            m_splitter->show();
        } else {
            if (m_highlighter && m_highlighter->document() != nullptr) {
                m_highlighter->setDocument(nullptr);
            }
            m_splitter->hide();
            m_webEditor->show();
            const QString webMode = (m_mode == Mode::Preview)
                ? QStringLiteral("reading")
                : ((m_mode == Mode::Source) ? QStringLiteral("source") : QStringLiteral("live"));
            m_webEditor->setMode(webMode);
        }
    }
#endif

    m_editor->setVisible(showEditor);
    m_preview->setVisible(showPreview);
    m_splitButton->setChecked(m_mode == Mode::Split);
    m_modeButton->setVisible(m_mode != Mode::Split);

    if (m_mode != Mode::Edit && m_mode != Mode::Source) {
        closeCompletion();
    }

    bool usingWeb = false;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    usingWeb = (m_webEditor != nullptr);
#endif
    if (m_propsContainer) {
        m_propsContainer->setVisible(!usingWeb || m_mode == Mode::Split);
    }
    if (m_mode == Mode::Split || (showPreview && !usingWeb)) {
        const QString current = m_editor->toPlainText();
        const bool needPreviewRefresh = (current != m_lastRenderedRaw)
            || (current == m_liveSnapshot && m_previewSource != m_lastRenderedPreview);
        if (needPreviewRefresh) {
            refreshPreview();
        }
        if (current != m_liveSnapshot) {
            m_liveSnapshot = current;
            emit livePreviewRequested(m_relPath, m_liveSnapshot);
        }
    }

    if (m_mode == Mode::Split) {
        const int half = qMax(240, m_splitter->width() / 2);
        m_splitter->setSizes({half, half});
    } else if (m_mode == Mode::Preview) {
        m_splitter->setSizes({0, 10000});
    } else {
        m_splitter->setSizes({10000, 0});
    }

    const QColor iconColor = m_colors.dark ? QColor(0xac, 0xac, 0xb2) : QColor(0x4b, 0x4b, 0x52);
    const bool isEditing = (m_mode == Mode::Edit || m_mode == Mode::Source);
    m_modeButton->setIcon(makeIcon(isEditing ? UiIcon::Book : UiIcon::Pencil, iconColor));
    m_modeButton->setToolTip(isEditing ? QStringLiteral("切换到沉浸阅读视图（Ctrl+E）")
                                       : QStringLiteral("切换到实时预览编辑（Ctrl+E，或双击正文编辑）"));
    updatePreviewMargins();
    updateEditorMargins();
}

void NoteTab::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updatePreviewMargins();
    updateEditorMargins();
}

namespace {

void splitYamlFrontmatter(const QString& raw,
                          QVector<QPair<QString, QString>>* entriesOut,
                          QString* bodyOut)
{
    const FrontmatterDoc doc = parseFrontmatter(raw);
    *entriesOut = doc.entries;
    if (bodyOut) {
        *bodyOut = doc.body;
    }
}

QString formatYamlScalar(const QString& val)
{
    const QString t = val.trimmed();
    if (t.isEmpty()) {
        return {};
    }
    if (t.contains(QStringLiteral(": ")) || t.contains(QStringLiteral("[["))
        || t.contains(u'#') || t.startsWith(u'"') || t.startsWith(u'\'')) {
        QString escaped = t;
        escaped.replace(QStringLiteral("\""), QStringLiteral("\\\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    return t;
}

QString buildYamlFrontmatterBlock(const QVector<QPair<QString, QString>>& entries,
                                  const QHash<QString, QString>& propTypes)
{
    if (entries.isEmpty()) {
        return {};
    }
    QStringList lines;
    lines << QStringLiteral("---");
    for (const auto& entry : entries) {
        const QString& key = entry.first;
        const QString& val = entry.second;
        const QString type = propTypes.value(key);
        const bool isMulti = (type == QStringLiteral("multitext") || type == QStringLiteral("tags")
                              || type == QStringLiteral("aliases"));
        if (type == QStringLiteral("checkbox")) {
            const bool on = (val.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0
                             || val == QStringLiteral("1")
                             || val.compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0);
            lines << QStringLiteral("%1: %2").arg(key, on ? QStringLiteral("true") : QStringLiteral("false"));
        } else if (isMulti) {
            const QStringList parts = val.split(u',', Qt::SkipEmptyParts);
            if (parts.isEmpty()) {
                lines << key + QStringLiteral(":");
            } else {
                QStringList formatted;
                for (const QString& p : parts) {
                    formatted << formatYamlScalar(p);
                }
                lines << QStringLiteral("%1: [%2]").arg(key, formatted.join(QStringLiteral(", ")));
            }
        } else {
            const QString scalar = formatYamlScalar(val);
            lines << (scalar.isEmpty() ? (key + QStringLiteral(":")) : QStringLiteral("%1: %2").arg(key, scalar));
        }
    }
    lines << QStringLiteral("---");
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace

void NoteTab::buildPropertiesPanel()
{
    m_propsContainer = new QWidget(this);
    m_propsContainer->setObjectName(QStringLiteral("PropsContainer"));
    auto* vbox = new QVBoxLayout(m_propsContainer);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);

    m_propsHeaderBtn = new QToolButton(m_propsContainer);
    m_propsHeaderBtn->setObjectName(QStringLiteral("PropsHeaderBtn"));
    m_propsHeaderBtn->setAutoRaise(true);
    m_propsHeaderBtn->setCursor(Qt::PointingHandCursor);
    m_propsHeaderBtn->setText(QStringLiteral("▸ 属性 (0)"));
    connect(m_propsHeaderBtn, &QToolButton::clicked, this, [this]() {
        m_propsExpanded = !m_propsExpanded;
        if (m_propsBody) { m_propsBody->setVisible(m_propsExpanded); }
        m_propsHeaderBtn->setText(QStringLiteral("%1 属性 (%2)")
                                      .arg(m_propsExpanded ? QStringLiteral("▾") : QStringLiteral("▸"))
                                      .arg(m_currentProperties.size()));
    });
    vbox->addWidget(m_propsHeaderBtn);

    m_propsBody = new QWidget(m_propsContainer);
    m_propsBody->setObjectName(QStringLiteral("PropsBody"));
    auto* bodyLayout = new QVBoxLayout(m_propsBody);
    bodyLayout->setContentsMargins(16, 4, 16, 8);
    bodyLayout->setSpacing(4);
    m_propsRowsLayout = new QVBoxLayout();
    m_propsRowsLayout->setContentsMargins(0, 0, 0, 0);
    m_propsRowsLayout->setSpacing(4);
    bodyLayout->addLayout(m_propsRowsLayout);

    auto* addBtn = new QToolButton(m_propsBody);
    addBtn->setText(QStringLiteral("+ 添加属性"));
    addBtn->setAutoRaise(true);
    addBtn->setCursor(Qt::PointingHandCursor);
    connect(addBtn, &QToolButton::clicked, this, [this]() {
        bool ok = false;
        const QString key = QInputDialog::getText(
            this, QStringLiteral("添加 YAML 属性"), QStringLiteral("属性名:"),
            QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || key.isEmpty()) { return; }
        const QString val = QInputDialog::getText(
            this, QStringLiteral("添加 YAML 属性"),
            QStringLiteral("属性 \"%1\" 的值:").arg(key), QLineEdit::Normal, QString(), &ok);
        if (ok) { setPropertyValue(key, val); }
    });
    bodyLayout->addWidget(addBtn, 0, Qt::AlignLeft);
    m_propsBody->hide();
    vbox->addWidget(m_propsBody);
}

void NoteTab::loadPropertyTypes(const QString& vaultRoot)
{
    m_propertyTypes.clear();
    if (vaultRoot.trimmed().isEmpty()) {
        return;
    }
    QFile f(QDir(vaultRoot).filePath(QStringLiteral(".obsidian/types.json")));
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject typesObj = doc.object().value(QStringLiteral("types")).toObject();
    for (auto it = typesObj.constBegin(); it != typesObj.constEnd(); ++it) {
        m_propertyTypes.insert(it.key(), it.value().toString());
    }
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        m_webEditor->setPropertyTypes(typesObj);
    }
#endif
}

void NoteTab::refreshPropertiesPanel(bool forceRebuild)
{
    if (!m_editor || !m_propsHeaderBtn || !m_propsRowsLayout || !m_propsBody) {
        return;
    }
    QVector<QPair<QString, QString>> parsed;
    QString body;
    splitYamlFrontmatter(m_editor->toPlainText(), &parsed, &body);

    const bool unchanged = (!forceRebuild && parsed == m_currentProperties && m_propsRowsLayout->count() > 0);
    m_currentProperties = parsed;
    m_propsHeaderBtn->setText(QStringLiteral("%1 属性 (%2)")
                                  .arg(m_propsExpanded ? QStringLiteral("▾") : QStringLiteral("▸"))
                                  .arg(m_currentProperties.size()));
    m_propsBody->setVisible(m_propsExpanded);
    if (unchanged) {
        return;
    }

    while (QLayoutItem* item = m_propsRowsLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }

    auto glyphForPropType = [](const QString& t) -> QString {
        if (t == QLatin1String("multitext") || t == QLatin1String("tags") || t == QLatin1String("aliases")) {
            return QStringLiteral("☰");
        }
        if (t == QLatin1String("number")) { return QStringLiteral("#"); }
        if (t == QLatin1String("checkbox")) { return QStringLiteral("☑"); }
        if (t == QLatin1String("date")) { return QStringLiteral("◷"); }
        return QStringLiteral("≡");
    };

    for (int i = 0; i < m_currentProperties.size(); ++i) {
        const QString key = m_currentProperties.at(i).first;
        const QString val = m_currentProperties.at(i).second;
        const QString propType = m_propertyTypes.value(key, QStringLiteral("text"));

        auto* rowWidget = new QWidget(m_propsBody);
        auto* rowLayout = new QHBoxLayout(rowWidget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(6);

        auto* typeBtn = new QToolButton(rowWidget);
        typeBtn->setObjectName(QStringLiteral("PropTypeBtn"));
        typeBtn->setText(glyphForPropType(propType));
        typeBtn->setAutoRaise(true);
        typeBtn->setFixedSize(22, 22);
        typeBtn->setCursor(Qt::PointingHandCursor);
        typeBtn->setToolTip(QStringLiteral("属性类型：%1（点击切换）").arg(propType));
        connect(typeBtn, &QToolButton::clicked, this, [this, key, propType, typeBtn]() {
            QMenu menu(typeBtn);
            const QList<QPair<QString, QString>> options = {
                {QStringLiteral("text"), QStringLiteral("≡ 文本")},
                {QStringLiteral("multitext"), QStringLiteral("☰ 列表")},
                {QStringLiteral("number"), QStringLiteral("# 数字")},
                {QStringLiteral("checkbox"), QStringLiteral("☑ 复选框")},
                {QStringLiteral("date"), QStringLiteral("◷ 日期")},
            };
            QAction* chosen = nullptr;
            QHash<QAction*, QString> actionMap;
            for (const auto& opt : options) {
                QAction* act = menu.addAction(opt.second);
                act->setCheckable(true);
                act->setChecked(propType == opt.first);
                actionMap.insert(act, opt.first);
            }
            chosen = menu.exec(typeBtn->mapToGlobal(QPoint(0, typeBtn->height())));
            if (chosen && actionMap.contains(chosen)) {
                const QString nextType = actionMap.value(chosen);
                if (nextType != propType) {
                    setPropertyType(key, nextType);
                    rewriteFrontmatterProperties(m_currentProperties);
                }
            }
        });
        rowLayout->addWidget(typeBtn);

        auto* keyLbl = new QLabel(key, rowWidget);
        keyLbl->setObjectName(QStringLiteral("PropKeyLabel"));
        keyLbl->setFixedWidth(110);
        keyLbl->setToolTip(QStringLiteral("%1 (%2)").arg(key, propType));
        rowLayout->addWidget(keyLbl);

        if (propType == QStringLiteral("checkbox")) {
            auto* cb = new QCheckBox(rowWidget);
            cb->setChecked(val.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0
                           || val == QStringLiteral("1"));
            connect(cb, &QCheckBox::toggled, this, [this, i](bool checked) {
                if (i < m_currentProperties.size()) {
                    m_currentProperties[i].second =
                        checked ? QStringLiteral("true") : QStringLiteral("false");
                    rewriteFrontmatterProperties(m_currentProperties);
                }
            });
            rowLayout->addWidget(cb, 1);
        } else {
            auto* edit = new QLineEdit(val, rowWidget);
            edit->setObjectName(QStringLiteral("PropValueEdit"));
            if (propType == QStringLiteral("date")) { edit->setPlaceholderText(QStringLiteral("YYYY-MM-DD")); }
            else if (propType == QStringLiteral("number")) { edit->setPlaceholderText(QStringLiteral("数值")); }
            else if (propType == QStringLiteral("multitext") || propType == QStringLiteral("tags")
                     || propType == QStringLiteral("aliases")) {
                edit->setPlaceholderText(QStringLiteral("逗号分隔多个值"));
            }
            connect(edit, &QLineEdit::editingFinished, this, [this, i, edit]() {
                if (i < m_currentProperties.size() && edit->text() != m_currentProperties[i].second) {
                    m_currentProperties[i].second = edit->text();
                    rewriteFrontmatterProperties(m_currentProperties);
                }
            });
            rowLayout->addWidget(edit, 1);
        }

        auto* removeBtn = new QToolButton(rowWidget);
        removeBtn->setText(QStringLiteral("×"));
        removeBtn->setAutoRaise(true);
        removeBtn->setToolTip(QStringLiteral("删除属性"));
        connect(removeBtn, &QToolButton::clicked, this, [this, i]() {
            if (i < m_currentProperties.size()) {
                m_currentProperties.removeAt(i);
                rewriteFrontmatterProperties(m_currentProperties);
                refreshPropertiesPanel();
            }
        });
        rowLayout->addWidget(removeBtn);

        m_propsRowsLayout->addWidget(rowWidget);
    }
}

void NoteTab::rewriteFrontmatterProperties(const QVector<QPair<QString, QString>>& entries)
{
    flushPendingWebSync();
    if (!m_editor) {
        return;
    }
    QVector<QPair<QString, QString>> oldEntries;
    QString body;
    splitYamlFrontmatter(m_editor->toPlainText(), &oldEntries, &body);

    const QString yamlBlock = buildYamlFrontmatterBlock(entries, m_propertyTypes);
    const QString updated = yamlBlock + body;
    if (updated == m_editor->toPlainText()) {
        return;
    }

    m_loading = true;
    m_editor->setPlainText(updated);
    m_loading = false;
    m_lastText = m_editor->toPlainText();
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        const QString webMode = (m_mode == Mode::Preview)
            ? QStringLiteral("reading")
            : ((m_mode == Mode::Source) ? QStringLiteral("source") : QStringLiteral("live"));
        m_webEditor->setDocument(m_relPath, m_title, m_lastText, webMode);
    }
#endif
    if (m_propsHeaderBtn) {
        m_propsHeaderBtn->setText(QStringLiteral("%1 属性 (%2)")
                                      .arg(m_propsExpanded ? QStringLiteral("▾") : QStringLiteral("▸"))
                                      .arg(entries.size()));
    }
    emit saveRequested(m_relPath, m_lastText);
    emitOutline();
    emitStatus();
    if (m_mode != Mode::Edit && m_mode != Mode::Source && m_liveTimer) {
        m_liveTimer->start();
    }
}

void NoteTab::setPropertyValue(const QString& key, const QString& value)
{
    const QString cleanKey = key.trimmed();
    if (cleanKey.isEmpty() || !m_editor) {
        return;
    }
    QVector<QPair<QString, QString>> entries;
    QString body;
    splitYamlFrontmatter(m_editor->toPlainText(), &entries, &body);
    bool replaced = false;
    for (auto& entry : entries) {
        if (entry.first == cleanKey) {
            entry.second = value;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        entries.append(qMakePair(cleanKey, value));
    }
    m_currentProperties = entries;
    rewriteFrontmatterProperties(entries);
    refreshPropertiesPanel();
}

void NoteTab::setPropertyType(const QString& key, const QString& type)
{
    const QString cleanKey = key.trimmed();
    const QString cleanType = type.trimmed().toLower();
    if (cleanKey.isEmpty()) {
        return;
    }
    static const QSet<QString> allowed = {
        QStringLiteral("text"), QStringLiteral("multitext"), QStringLiteral("number"),
        QStringLiteral("checkbox"), QStringLiteral("date")
    };
    if (!allowed.contains(cleanType)) {
        return;
    }
    m_propertyTypes.insert(cleanKey, cleanType);

    if (!m_vaultRoot.trimmed().isEmpty()) {
        const QString obsDir = QDir(m_vaultRoot).filePath(QStringLiteral(".obsidian"));
        QDir().mkpath(obsDir);
        const QString typesPath = QDir(obsDir).filePath(QStringLiteral("types.json"));
        QJsonObject rootObj;
        {
            QFile rf(typesPath);
            if (rf.open(QIODevice::ReadOnly)) {
                const QJsonDocument doc = QJsonDocument::fromJson(rf.readAll());
                if (doc.isObject()) {
                    rootObj = doc.object();
                }
            }
        }
        QJsonObject typesObj = rootObj.value(QStringLiteral("types")).toObject();
        typesObj.insert(cleanKey, cleanType);
        rootObj.insert(QStringLiteral("types"), typesObj);
        QFile wf(typesPath);
        if (wf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            wf.write(QJsonDocument(rootObj).toJson(QJsonDocument::Indented));
        }
    }

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    if (m_webEditor) {
        QJsonObject pushObj;
        for (auto it = m_propertyTypes.constBegin(); it != m_propertyTypes.constEnd(); ++it) {
            pushObj.insert(it.key(), it.value());
        }
        m_webEditor->setPropertyTypes(pushObj);
    }
#endif
    refreshPropertiesPanel(true);
    emit propertyTypesChanged();
}

void NoteTab::reloadPropertyTypes()
{
    loadPropertyTypes(m_vaultRoot);
    refreshPropertiesPanel(true);
}

bool NoteTab::eventFilter(QObject* watched, QEvent* event)
{
    if ((watched == m_findEdit || watched == m_replaceEdit) && event->type() == QEvent::KeyPress) {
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
                enterEditNearPreviewPos(mouseEvent->pos());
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
