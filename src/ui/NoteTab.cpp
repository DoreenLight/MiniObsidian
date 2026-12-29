#include "ui/NoteTab.h"

#include "ui/Icons.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QScreen>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace miniobsidian {

namespace {

struct AnchorInfo {
    QString target;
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
    info.dangling = (scheme == QLatin1String("wikilink-dangling")) || url.query().contains(
        QStringLiteral("dangling=1"));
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

} // namespace

// ---------------------------------------------------------------- NoteEditor

NoteEditor::NoteEditor(QWidget* parent)
    : QPlainTextEdit(parent)
{
}

void NoteEditor::keyPressEvent(QKeyEvent* event)
{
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

    m_preview = new QTextBrowser();
    m_preview->setObjectName(QStringLiteral("NotePreview"));
    m_preview->setFrameShape(QFrame::NoFrame);
    m_preview->setOpenLinks(false);
    m_preview->setOpenExternalLinks(false);
    m_preview->setMouseTracking(true);
    m_preview->viewport()->setMouseTracking(true);
    m_preview->viewport()->installEventFilter(this);
    m_preview->document()->setDocumentMargin(26);

    m_splitter->addWidget(m_editor);
    m_splitter->addWidget(m_preview);
    m_splitter->setSizes({10000, 0});
    layout->addWidget(m_splitter, 1);

    m_hoverTimer = new QTimer(this);
    m_hoverTimer->setSingleShot(true);
    m_hoverTimer->setInterval(350);

    m_hoverCard = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    m_hoverCard->setObjectName(QStringLiteral("HoverCard"));
    m_hoverCard->setAttribute(Qt::WA_ShowWithoutActivating, true);
    auto* cardLayout = new QVBoxLayout(m_hoverCard);
    cardLayout->setContentsMargins(12, 10, 12, 10);
    cardLayout->setSpacing(4);
    m_hoverTitle = new QLabel(m_hoverCard);
    m_hoverTitle->setObjectName(QStringLiteral("HoverTitle"));
    m_hoverBody = new QLabel(m_hoverCard);
    m_hoverBody->setObjectName(QStringLiteral("HoverBody"));
    m_hoverBody->setWordWrap(true);
    cardLayout->addWidget(m_hoverTitle);
    cardLayout->addWidget(m_hoverBody);
    m_hoverCard->hide();

    m_loadedContent = doc.content;
    m_previewSource = previewMarkdown;
    setTheme(m_colors);
    refreshPreview();
    applyMode();
    updateBreadcrumb();
    updateBadge();

    connect(m_hoverTimer, &QTimer::timeout, this, [this]() {
        if (!m_hoverTarget.isEmpty()) {
            showHoverCard(m_hoverTarget, m_hoverDangling);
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
        emit saveRequested(m_relPath, m_editor->toPlainText());
        emitOutline();
        emitStatus();
    });
    connect(m_editor, &QWidget::customContextMenuRequested, this, &NoteTab::showEditorMenu);
    connect(m_preview, &QTextBrowser::anchorClicked, this, &NoteTab::handleAnchor);
}

NoteTab::~NoteTab()
{
    delete m_hoverCard;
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
    m_splitButton->setIconSize(QSize(16, 16));
    m_splitButton->setToolTip(QStringLiteral("分栏"));
    m_splitButton->setFixedSize(24, 24);
    layout->addWidget(m_splitButton);

    m_modeButton = new QToolButton(bar);
    m_modeButton->setObjectName(QStringLiteral("ModeToggle"));
    m_modeButton->setIconSize(QSize(17, 17));
    m_modeButton->setFixedSize(24, 24);
    layout->addWidget(m_modeButton);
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

void NoteTab::goToLine(int lineNumber)
{
    if (m_mode == Mode::Preview) {
        m_mode = Mode::Edit;
        applyMode();
    }
    const QTextBlock block = m_editor->document()->findBlockByNumber(lineNumber);
    if (!block.isValid()) {
        return;
    }
    QTextCursor cursor(block);
    m_editor->setTextCursor(cursor);
    m_editor->centerCursor();
    m_editor->setFocus();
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

void NoteTab::refreshPreview()
{
    const QString current = m_editor->toPlainText();
    const bool edited = (current != m_loadedContent);
    const QString markdown = (edited || m_previewSource.isEmpty()) ? current : m_previewSource;
    m_preview->setMarkdown(markdown);
    styleDanglingLinks();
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
    const AnchorInfo info = parseWikilink(url);
    if (info.target.isEmpty()) {
        return;
    }
    emit wikilinkClicked(info.target);
}

void NoteTab::showHoverCard(const QString& target, bool dangling)
{
    m_hoverTitle->setText(target);
    m_hoverBody->setText(dangling ? QStringLiteral("尚未创建，点击新建")
                                  : QStringLiteral("点击打开"));
    m_hoverCard->setMinimumWidth(220);
    m_hoverCard->setMaximumWidth(300);
    m_hoverCard->adjustSize();

    QPoint position = QCursor::pos() + QPoint(16, 20);
    const QScreen* screen = QApplication::screenAt(QCursor::pos());
    if (screen) {
        const QRect available = screen->availableGeometry();
        if (position.x() + m_hoverCard->width() > available.right()) {
            position.setX(available.right() - m_hoverCard->width() - 8);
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

bool NoteTab::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_preview->viewport()) {
        if (event->type() == QEvent::MouseMove) {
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

void NoteTab::setTheme(const ThemeColors& colors)
{
    m_colors = colors;

    QString css = QStringLiteral(
        "h1 { font-size: 25px; font-weight: 600; color: %1; margin-top: 6px; "
        "margin-bottom: 10px; }\n"
        "h2 { font-size: 19px; font-weight: 600; color: %1; margin-top: 18px; "
        "margin-bottom: 6px; }\n"
        "h3 { font-size: 16px; font-weight: 600; color: %1; margin-top: 14px; "
        "margin-bottom: 4px; }\n"
        "p { line-height: 168%; margin-top: 5px; margin-bottom: 5px; }\n"
        "li { margin-top: 3px; margin-bottom: 3px; }\n"
        "a { color: %2; text-decoration: none; }\n"
        "code { background-color: %3; color: %2; font-family: Consolas, monospace; }\n"
        "pre { background-color: %3; color: %4; }\n"
        "blockquote { color: %5; }\n"
        "hr { color: %6; }\n")
                      .arg(colors.titleColor().name(), colors.link.name(), colors.surface.name(),
                           colors.text.name(), colors.muted.name(), colors.border.name());
    m_preview->document()->setDefaultStyleSheet(css);
    refreshPreview();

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
                           "QLabel#HoverBody { color: %4; font-size: 11px; }")
                .arg(colors.surface.name(), colors.border.name(), colors.text.name(),
                     colors.muted.name()));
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
    m_modeButton->setToolTip(m_mode == Mode::Edit ? QStringLiteral("预览")
                                                  : QStringLiteral("编辑"));
}

} // namespace miniobsidian
