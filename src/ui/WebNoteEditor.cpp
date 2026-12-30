#include "ui/WebNoteEditor.h"

#include <QApplication>
#include <QBuffer>
#include <QByteArray>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWebChannel>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>
#include <QWebEngineView>

static void ensureEditorResourceInitialized()
{
    static bool initialized = false;
    if (!initialized) {
        Q_INIT_RESOURCE(editor);
        initialized = true;
    }
}

namespace miniobsidian {

namespace {

QString& sharedVaultRoot()
{
    static QString root;
    return root;
}

QMutex& assetCacheMutex()
{
    static QMutex mutex;
    return mutex;
}

QHash<QString, QString>& attachmentSettingCache()
{
    static QHash<QString, QString> cache;
    return cache;
}

QHash<QString, QHash<QString, QString>>& vaultAssetIndexCache()
{
    static QHash<QString, QHash<QString, QString>> cache;
    return cache;
}

QString readObsidianAttachmentSetting(const QString& vaultRoot)
{
    if (vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    const QString canonical = QFileInfo(vaultRoot).canonicalFilePath();
    const QString cacheKey = canonical.isEmpty() ? vaultRoot : canonical;
    {
        QMutexLocker lock(&assetCacheMutex());
        if (attachmentSettingCache().contains(cacheKey)) {
            return attachmentSettingCache().value(cacheKey);
        }
    }
    QString val;
    QFile f(QDir(cacheKey).filePath(QStringLiteral(".obsidian/app.json")));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject()) {
            val = doc.object().value(QStringLiteral("attachmentFolderPath")).toString().trimmed();
        }
    }
    QMutexLocker lock(&assetCacheMutex());
    attachmentSettingCache().insert(cacheKey, val);
    return val;
}

QString resolveVaultAssetSafely(const QString& rawTarget, const QString& fromRelPath)
{
    const QString vaultRoot = sharedVaultRoot();
    if (vaultRoot.trimmed().isEmpty() || rawTarget.trimmed().isEmpty()) {
        return {};
    }
    const QString rootCanon = QFileInfo(vaultRoot).canonicalFilePath();
    if (rootCanon.isEmpty()) {
        return {};
    }
    const QDir rootDir(rootCanon);
    const QString noteAbs = fromRelPath.trimmed().isEmpty() ? QString() : rootDir.filePath(fromRelPath);
    const QDir noteDir = noteAbs.isEmpty() ? rootDir : QFileInfo(noteAbs).dir();
    const QString attachSetting = readObsidianAttachmentSetting(rootCanon);

    auto probe = [&rootCanon](const QString& candidate) -> QString {
        const QFileInfo fi(candidate);
        if (!fi.isFile()) {
            return {};
        }
        const QString canon = fi.canonicalFilePath();
        if (!canon.startsWith(rootCanon + QLatin1Char('/'))
            && !canon.startsWith(rootCanon + QLatin1Char('\\'))) {
            return {};
        }
        return canon;
    };

    QString raw = rawTarget.trimmed().section(QLatin1Char('#'), 0, 0).trimmed();
    QStringList variants{raw};
    const QString decoded = QUrl::fromPercentEncoding(raw.toUtf8());
    if (!decoded.isEmpty() && decoded != raw) {
        variants.push_back(decoded);
    }

    for (const QString& variant : variants) {
        QString rel = variant;
        rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (rel.startsWith(QStringLiteral("./"))) {
            rel.remove(0, 2);
        }

        QStringList candidates;
        if (!noteAbs.isEmpty()) {
            candidates << noteDir.filePath(rel);
        }
        if (!attachSetting.isEmpty()) {
            QString cleanAttach = attachSetting;
            cleanAttach.replace(QLatin1Char('\\'), QLatin1Char('/'));
            if (cleanAttach.startsWith(QStringLiteral("./"))) {
                cleanAttach.remove(0, 2);
                if (!noteAbs.isEmpty()) {
                    candidates << QDir(noteDir.filePath(cleanAttach)).filePath(rel);
                }
            }
            candidates << QDir(rootDir.filePath(cleanAttach)).filePath(rel);
        }
        candidates << rootDir.filePath(rel);
        if (!noteAbs.isEmpty()) {
            candidates << QDir(noteDir.filePath(QStringLiteral("assets"))).filePath(rel);
        }
        candidates << QDir(rootDir.filePath(QStringLiteral("assets"))).filePath(rel);

        for (const QString& c : candidates) {
            const QString hit = probe(c);
            if (!hit.isEmpty()) {
                return hit;
            }
        }
    }

    for (const QString& variant : variants) {
        const QString targetFileLower = QFileInfo(variant).fileName().toLower();
        if (targetFileLower.isEmpty()) {
            continue;
        }
        {
            QMutexLocker lock(&assetCacheMutex());
            if (vaultAssetIndexCache().contains(rootCanon)) {
                const QString hit = vaultAssetIndexCache().value(rootCanon).value(targetFileLower);
                if (!hit.isEmpty() && QFileInfo::exists(hit)) {
                    return hit;
                }
                continue;
            }
        }

        QHash<QString, QString> index;
        QDirIterator it(rootCanon, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString next = it.next();
            if (next.contains(QStringLiteral("/.git/"))
                || next.contains(QStringLiteral("/.obsidian/"))
                || next.contains(QStringLiteral("/.miniobsidian/"))
                || next.contains(QStringLiteral("\\.git\\"))
                || next.contains(QStringLiteral("\\.obsidian\\"))
                || next.contains(QStringLiteral("\\.miniobsidian\\"))) {
                continue;
            }
            const QFileInfo fi(next);
            const QString canon = fi.canonicalFilePath();
            if (!canon.startsWith(rootCanon + QLatin1Char('/'))
                && !canon.startsWith(rootCanon + QLatin1Char('\\'))) {
                continue;
            }
            const QString key = fi.fileName().toLower();
            if (!index.contains(key)) {
                index.insert(key, canon);
            }
        }
        const QString hit = index.value(targetFileLower);
        {
            QMutexLocker lock(&assetCacheMutex());
            vaultAssetIndexCache().insert(rootCanon, std::move(index));
        }
        if (!hit.isEmpty()) {
            return hit;
        }
    }
    return {};
}

class VaultAssetSchemeHandler final : public QWebEngineUrlSchemeHandler {
public:
    explicit VaultAssetSchemeHandler(QObject* parent = nullptr)
        : QWebEngineUrlSchemeHandler(parent)
    {
    }

    void requestStarted(QWebEngineUrlRequestJob* job) override
    {
        if (!job) {
            return;
        }
        const QUrlQuery query(job->requestUrl());
        const QString targetPath = query.queryItemValue(QStringLiteral("path"), QUrl::FullyDecoded);
        const QString fromPath = query.queryItemValue(QStringLiteral("from"), QUrl::FullyDecoded);
        const QString absPath = resolveVaultAssetSafely(targetPath, fromPath);
        if (absPath.isEmpty()) {
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        auto* file = new QFile(absPath, job);
        if (!file->open(QIODevice::ReadOnly)) {
            file->deleteLater();
            job->fail(QWebEngineUrlRequestJob::RequestFailed);
            return;
        }
        QByteArray mimeBytes;
        if (absPath.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
            mimeBytes = QByteArrayLiteral("image/svg+xml");
        } else if (absPath.endsWith(QLatin1String(".webp"), Qt::CaseInsensitive)) {
            mimeBytes = QByteArrayLiteral("image/webp");
        } else {
            const QString mime = QMimeDatabase().mimeTypeForFile(absPath).name();
            mimeBytes = mime.isEmpty() ? QByteArray("application/octet-stream") : mime.toUtf8();
        }
        job->reply(mimeBytes, file);
    }
};

void ensureSchemeHandlerInstalled()
{
    static bool installed = false;
    if (installed) {
        return;
    }
    QWebEngineProfile* profile = QWebEngineProfile::defaultProfile();
    if (profile) {
        profile->installUrlSchemeHandler("vault", new VaultAssetSchemeHandler(profile));
        installed = true;
    }
}

QString jsQuote(const QString& text)
{
    const QJsonDocument doc(QJsonArray{text});
    const QString arr = QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
    return arr.mid(1, arr.size() - 2);
}

} // namespace

class WebEditorBridge : public QObject {
    Q_OBJECT
public:
    explicit WebEditorBridge(WebNoteEditor* owner)
        : QObject(owner)
        , m_owner(owner)
    {
    }

    Q_INVOKABLE void onEditorReady()
    {
        if (m_owner) {
            m_owner->onBridgeReady();
        }
    }

    Q_INVOKABLE void onContentChanged(const QString& content)
    {
        if (m_owner) {
            m_owner->m_content = content;
            emit m_owner->contentChanged(content);
        }
    }

    Q_INVOKABLE void onWikilinkClicked(const QString& target, const QString& anchor)
    {
        if (m_owner) {
            emit m_owner->wikilinkClicked(target, anchor);
        }
    }

    Q_INVOKABLE void onExternalUrlClicked(const QString& url)
    {
        if (m_owner && !url.trimmed().isEmpty()) {
            emit m_owner->externalUrlClicked(QUrl(url));
        }
    }

    Q_INVOKABLE void onRequestHoverPreview(const QString& target,
                                             const QString& fromRelPath,
                                             int globalX,
                                             int globalY)
    {
        if (m_owner) {
            emit m_owner->hoverPreviewRequested(target, fromRelPath, QPoint(globalX, globalY));
        }
    }

    Q_INVOKABLE void onHideHoverPreview()
    {
        if (m_owner) {
            emit m_owner->hoverPreviewHidden();
        }
    }

    Q_INVOKABLE void onRequestHeadings(const QString& targetTitle)
    {
        if (m_owner) {
            emit m_owner->noteHeadingsRequested(targetTitle);
        }
    }

    Q_INVOKABLE void onRequestEmbed(const QString& key,
                                    const QString& target,
                                    const QString& anchor)
    {
        if (m_owner) {
            emit m_owner->embedRequested(key, target, anchor);
        }
    }

    Q_INVOKABLE void onPasteImageBase64(const QString& dataUrl)
    {
        if (!m_owner) {
            return;
        }
        const int comma = dataUrl.indexOf(QLatin1Char(','));
        if (comma < 0) {
            return;
        }
        const QByteArray raw = QByteArray::fromBase64(dataUrl.mid(comma + 1).toLatin1());
        QImage img;
        if (img.loadFromData(raw) && !img.isNull()) {
            emit m_owner->pasteImageRequested(img);
        }
    }

    Q_INVOKABLE void onCopyText(const QString& text)
    {
        if (QClipboard* cb = QApplication::clipboard()) {
            cb->setText(text);
        }
    }

    Q_INVOKABLE void onZoomChanged(double scale)
    {
        if (m_owner) {
            m_owner->m_zoom = scale;
            emit m_owner->zoomChanged(scale);
        }
    }

    Q_INVOKABLE void onRenameRequested(const QString& newTitle)
    {
        if (m_owner) {
            emit m_owner->renameRequested(newTitle);
        }
    }

    Q_INVOKABLE void onJournalDateClicked(const QString& isoDate)
    {
        if (m_owner) {
            emit m_owner->journalDateClicked(isoDate);
        }
    }

    Q_INVOKABLE void onActiveLineChanged(int lineNumber)
    {
        if (m_owner) {
            emit m_owner->activeLineChanged(lineNumber);
        }
    }

    Q_INVOKABLE void onPropertyTypeChanged(const QString& key, const QString& type)
    {
        if (m_owner) {
            emit m_owner->propertyTypeChanged(key, type);
        }
    }

    Q_INVOKABLE void onContextMenuRequested(const QString& selectedText,
                                            int selStart,
                                            int selLength,
                                            bool canRefactor,
                                            int globalX,
                                            int globalY)
    {
        if (m_owner) {
            emit m_owner->contextMenuRequested(selectedText, selStart, selLength, canRefactor,
                                               QPoint(globalX, globalY));
        }
    }

private:
    WebNoteEditor* m_owner = nullptr;
};

void WebNoteEditor::registerUrlSchemes()
{
    static bool registered = false;
    if (registered) {
        return;
    }
    QWebEngineUrlScheme scheme("vault");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    scheme.setFlags(QWebEngineUrlScheme::LocalAccessAllowed
                    | QWebEngineUrlScheme::SecureScheme
                    | QWebEngineUrlScheme::FetchApiAllowed
                    | QWebEngineUrlScheme::CorsEnabled);
    QWebEngineUrlScheme::registerScheme(scheme);
    registered = true;
}

bool WebNoteEditor::isRuntimeEnabled()
{
    if (qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_WEBENGINE")) {
        return true;
    }
    if (qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_WEBENGINE")
        || QStandardPaths::isTestModeEnabled()
        || QCoreApplication::applicationName().startsWith(QLatin1String("test_"))) {
        return false;
    }
    return true;
}

void WebNoteEditor::invalidateVaultAssetCache(const QString& vaultRoot)
{
    QMutexLocker lock(&assetCacheMutex());
    if (vaultRoot.trimmed().isEmpty()) {
        attachmentSettingCache().clear();
        vaultAssetIndexCache().clear();
        return;
    }
    const QString canonical = QFileInfo(vaultRoot).canonicalFilePath();
    const QString key = canonical.isEmpty() ? vaultRoot : canonical;
    attachmentSettingCache().remove(key);
    vaultAssetIndexCache().remove(key);
    if (key != vaultRoot) {
        attachmentSettingCache().remove(vaultRoot);
        vaultAssetIndexCache().remove(vaultRoot);
    }
}

WebNoteEditor::WebNoteEditor(QWidget* parent)
    : QWidget(parent)
{
    ensureEditorResourceInitialized();
    ensureSchemeHandlerInstalled();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_view = new QWebEngineView(this);
    if (QWebEngineSettings* settings = m_view->settings()) {
        settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);
        settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
        settings->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, true);
    }

    m_channel = new QWebChannel(this);
    m_bridge = new WebEditorBridge(this);
    m_channel->registerObject(QStringLiteral("miniObsidianHost"), m_bridge);
    m_view->page()->setWebChannel(m_channel);
    m_view->load(QUrl(QStringLiteral("qrc:/editor/index.html")));

    layout->addWidget(m_view);
}

void WebNoteEditor::setVaultRoot(const QString& vaultRoot)
{
    m_vaultRoot = vaultRoot;
    if (!vaultRoot.trimmed().isEmpty()) {
        sharedVaultRoot() = vaultRoot;
    }
}

void WebNoteEditor::setDocument(const QString& relPath,
                                const QString& title,
                                const QString& content,
                                const QString& mode)
{
    m_relPath = relPath;
    m_title = title;
    m_content = content;
    m_mode = mode;
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.setDocument(%1,%2,%3,%4);")
                  .arg(jsQuote(m_relPath), jsQuote(m_title), jsQuote(m_content), jsQuote(m_mode)));
    }
}

void WebNoteEditor::setMode(const QString& mode)
{
    m_mode = mode;
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.setMode(%1);").arg(jsQuote(m_mode)));
    }
}

void WebNoteEditor::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    if (!m_ready) {
        return;
    }
    QJsonObject obj;
    obj.insert(QStringLiteral("dark"), colors.dark);
    obj.insert(QStringLiteral("editorBg"), colors.editorBg.name());
    obj.insert(QStringLiteral("panelBg"), colors.panelBg.name());
    obj.insert(QStringLiteral("surface"), colors.surface.name());
    obj.insert(QStringLiteral("border"), colors.border.name());
    obj.insert(QStringLiteral("text"), colors.text.name());
    obj.insert(QStringLiteral("muted"), colors.muted.name());
    obj.insert(QStringLiteral("title"), colors.titleColor().name());
    obj.insert(QStringLiteral("accent"), colors.accent.name());
    obj.insert(QStringLiteral("link"), colors.link.name());
    obj.insert(QStringLiteral("danglingLink"), colors.danglingLink.name());
    obj.insert(QStringLiteral("codeBg"), (colors.codeBg.isValid() ? colors.codeBg : colors.surface).name());
    obj.insert(QStringLiteral("codeText"), (colors.codeText.isValid() ? colors.codeText : colors.link).name());
    obj.insert(QStringLiteral("highlightBg"), (colors.highlightBg.isValid() ? colors.highlightBg : colors.selection).name());
    obj.insert(QStringLiteral("selection"), colors.selection.name());
    if (!colors.proseFont.trimmed().isEmpty()) {
        obj.insert(QStringLiteral("proseFont"), colors.proseFont);
    }
    if (!colors.monoFont.trimmed().isEmpty()) {
        obj.insert(QStringLiteral("monoFont"), colors.monoFont);
    }
    const QString json = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    runJs(QStringLiteral("window.miniObsidianBridge?.setTheme(%1);").arg(json));
}

void WebNoteEditor::setCustomCss(const QString& css)
{
    m_customCss = css;
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.setCustomCss(%1);").arg(jsQuote(m_customCss)));
    }
}

void WebNoteEditor::setZoom(double scale)
{
    m_zoom = scale;
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.setZoom(%1);").arg(m_zoom));
    }
}

void WebNoteEditor::setReadableLineLength(bool enabled)
{
    m_readableLineLength = enabled;
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.setReadableLineLength(%1);")
                  .arg(enabled ? QStringLiteral("true") : QStringLiteral("false")));
    }
}

void WebNoteEditor::goToLine(int lineNumber, const QString& highlightTerm)
{
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.goToLine(%1,%2);")
                  .arg(lineNumber)
                  .arg(jsQuote(highlightTerm)));
    }
}

void WebNoteEditor::setKnownTitles(const QSet<QString>& titles)
{
    m_knownTitles = titles;
    if (!m_ready) {
        return;
    }
    QJsonArray arr;
    for (const QString& t : titles) {
        arr.append(t);
    }
    const QString json = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    runJs(QStringLiteral("window.miniObsidianBridge?.setKnownTitles(%1);").arg(json));
}

void WebNoteEditor::setCompletionItems(const QJsonArray& items)
{
    m_completionItems = items;
    if (m_ready) {
        const QString json = QString::fromUtf8(QJsonDocument(m_completionItems).toJson(QJsonDocument::Compact));
        runJs(QStringLiteral("window.miniObsidianBridge?.setCompletionItems(%1);").arg(json));
    }
}

void WebNoteEditor::setHeadings(const QString& targetTitle, const QStringList& headings)
{
    if (!m_ready) {
        return;
    }
    QJsonArray arr;
    for (const QString& h : headings) {
        arr.append(h);
    }
    const QString json = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    runJs(QStringLiteral("window.miniObsidianBridge?.setHeadings(%1,%2);")
              .arg(jsQuote(targetTitle), json));
}

void WebNoteEditor::setEmbedContent(const QString& key, const QString& markdown)
{
    if (m_ready && !key.isEmpty()) {
        runJs(QStringLiteral("window.miniObsidianBridge?.setEmbedContent(%1,%2);")
                  .arg(jsQuote(key), jsQuote(markdown)));
    }
}

void WebNoteEditor::invalidateEmbeds(const QString& suffixFilter)
{
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.invalidateEmbeds(%1);")
                  .arg(jsQuote(suffixFilter)));
    }
}

void WebNoteEditor::setPropertyTypes(const QJsonObject& types)
{
    m_propertyTypes = types;
    if (m_ready) {
        const QString json = QString::fromUtf8(QJsonDocument(m_propertyTypes).toJson(QJsonDocument::Compact));
        runJs(QStringLiteral("window.miniObsidianBridge?.setPropertyTypes(%1);").arg(json));
    }
}

void WebNoteEditor::setHotkeys(const QJsonObject& keymap)
{
    m_hotkeysJson = keymap;
    if (m_ready) {
        const QString json = QString::fromUtf8(QJsonDocument(m_hotkeysJson).toJson(QJsonDocument::Compact));
        runJs(QStringLiteral("window.miniObsidianBridge?.setHotkeys(%1);").arg(json));
    }
}

void WebNoteEditor::insertText(const QString& text)
{
    if (m_ready && !text.isEmpty()) {
        runJs(QStringLiteral("window.miniObsidianBridge?.insertText(%1);").arg(jsQuote(text)));
    }
}

void WebNoteEditor::openFind()
{
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.openFind();"));
    }
}

void WebNoteEditor::openReplace()
{
    if (m_ready) {
        runJs(QStringLiteral("window.miniObsidianBridge?.openReplace();"));
    }
}

void WebNoteEditor::onBridgeReady()
{
    m_ready = true;
    syncAllToPage();
}

void WebNoteEditor::syncAllToPage()
{
    setTheme(m_colors);
    setCustomCss(m_customCss);
    setZoom(m_zoom);
    setReadableLineLength(m_readableLineLength);
    setKnownTitles(m_knownTitles);
    setCompletionItems(m_completionItems);
    if (!m_propertyTypes.isEmpty()) {
        setPropertyTypes(m_propertyTypes);
    }
    if (!m_hotkeysJson.isEmpty()) {
        setHotkeys(m_hotkeysJson);
    }
    if (!m_relPath.isEmpty() || !m_content.isEmpty()) {
        setDocument(m_relPath, m_title, m_content, m_mode);
    }
}

void WebNoteEditor::runJs(const QString& script)
{
    if (m_view && m_view->page()) {
        m_view->page()->runJavaScript(script);
    }
}

} // namespace miniobsidian

#include "WebNoteEditor.moc"
