#include "ui/NoteTab.h"

#include "ui/Icons.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace miniobsidian {

namespace {

const char* kPreviewStyleSheet = R"(
    h1 { font-size: 25px; font-weight: 600; color: #ececf0; margin-top: 6px; margin-bottom: 10px; }
    h2 { font-size: 19px; font-weight: 600; color: #e3e3e7; margin-top: 18px; margin-bottom: 6px; }
    h3 { font-size: 16px; font-weight: 600; color: #d8d8dd; margin-top: 14px; margin-bottom: 4px; }
    p { line-height: 168%; margin-top: 5px; margin-bottom: 5px; }
    li { margin-top: 3px; margin-bottom: 3px; }
    a { color: #a99ee0; text-decoration: none; }
    code { background-color: #26262a; color: #cbb9f0; font-family: Consolas, monospace; }
    pre { background-color: #232327; color: #cfcfd4; }
    blockquote { color: #96969c; }
    hr { color: #2e2e33; }
)";

} // namespace

NoteTab::NoteTab(const NoteDocument& doc, const QString& previewMarkdown, QWidget* parent)
    : QWidget(parent)
    , m_relPath(doc.meta.relPath)
    , m_title(doc.meta.title.isEmpty() ? QFileInfo(doc.meta.relPath).completeBaseName()
                                       : doc.meta.title)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Single-line external change banner (hidden until the controller asks for it)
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
    layout->addWidget(m_banner);

    // Top-right mode controls
    auto* toolbar = new QWidget(this);
    toolbar->setObjectName(QStringLiteral("EditorToolbar"));
    toolbar->setFixedHeight(32);
    auto* toolbarLayout = new QHBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(10, 2, 10, 2);
    toolbarLayout->setSpacing(2);
    toolbarLayout->addStretch();

    m_splitButton = new QToolButton(toolbar);
    m_splitButton->setObjectName(QStringLiteral("SplitToggle"));
    m_splitButton->setCheckable(true);
    m_splitButton->setIcon(makeIcon(UiIcon::Split, QColor(0xac, 0xac, 0xb2)));
    m_splitButton->setIconSize(QSize(16, 16));
    m_splitButton->setToolTip(QStringLiteral("分栏"));
    m_splitButton->setFixedSize(24, 24);
    toolbarLayout->addWidget(m_splitButton);

    m_modeButton = new QToolButton(toolbar);
    m_modeButton->setObjectName(QStringLiteral("ModeToggle"));
    m_modeButton->setIconSize(QSize(17, 17));
    m_modeButton->setFixedSize(24, 24);
    toolbarLayout->addWidget(m_modeButton);
    layout->addWidget(toolbar);

    // Editor | Preview
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);

    m_editor = new QPlainTextEdit();
    m_editor->setObjectName(QStringLiteral("NoteEditor"));
    m_editor->setFrameShape(QFrame::NoFrame);
    m_editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_editor->setPlainText(doc.content);
    m_editor->setTabStopDistance(m_editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);

    m_preview = new QTextBrowser();
    m_preview->setObjectName(QStringLiteral("NotePreview"));
    m_preview->setFrameShape(QFrame::NoFrame);
    m_preview->setOpenLinks(false);
    m_preview->setOpenExternalLinks(false);
    m_preview->document()->setDefaultStyleSheet(QString::fromUtf8(kPreviewStyleSheet));
    m_preview->document()->setDocumentMargin(26);

    m_splitter->addWidget(m_editor);
    m_splitter->addWidget(m_preview);
    m_splitter->setSizes({1, 0});
    layout->addWidget(m_splitter, 1);

    m_loadedContent = doc.content;
    m_previewSource = previewMarkdown;
    refreshPreview();
    applyMode();

    connect(reloadButton, &QToolButton::clicked, this, [this]() {
        emit reloadRequested(m_relPath);
        hideExternalBanner();
    });
    connect(ignoreButton, &QToolButton::clicked, this, &NoteTab::hideExternalBanner);
    connect(m_modeButton, &QToolButton::clicked, this, [this]() {
        m_mode = (m_mode == Mode::Edit) ? Mode::Preview : Mode::Edit;
        applyMode();
    });
    connect(m_splitButton, &QToolButton::clicked, this, [this](bool checked) {
        m_mode = checked ? Mode::Split : Mode::Edit;
        applyMode();
    });
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_loading) {
            return;
        }
        emit saveRequested(m_relPath, m_editor->toPlainText());
    });
    connect(m_preview, &QTextBrowser::anchorClicked, this, &NoteTab::handleAnchor);
}

void NoteTab::updateContent(const NoteDocument& doc, const QString& previewMarkdown)
{
    if (!doc.content.isEmpty() && doc.content != m_editor->toPlainText()) {
        m_loading = true;
        m_editor->setPlainText(doc.content);
        m_loading = false;
    }
    m_loadedContent = doc.content;
    m_previewSource = previewMarkdown;
    refreshPreview();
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
}

void NoteTab::handleAnchor(const QUrl& url)
{
    if (url.scheme() != QStringLiteral("wikilink")) {
        return;
    }

    // QUrl stores non-ASCII hosts as punycode, so decode the host back to the
    // original note title, then append the (fully decoded) path part.
    // IgnoreIDNWhitelist keeps the conversion active for arbitrary titles.
    QString target;
    const QString host = url.host();
    if (!host.isEmpty()) {
        target = QUrl::fromAce(host.toUtf8(), QUrl::IgnoreIDNWhitelist);
    }
    target += url.path(QUrl::FullyDecoded);

    if (target.isEmpty()) {
        return;
    }
    emit wikilinkClicked(target);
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

    m_modeButton->setIcon(makeIcon(m_mode == Mode::Edit ? UiIcon::Book : UiIcon::Pencil,
                                   QColor(0xac, 0xac, 0xb2)));
    m_modeButton->setToolTip(m_mode == Mode::Edit ? QStringLiteral("预览")
                                                  : QStringLiteral("编辑"));
}

} // namespace miniobsidian
