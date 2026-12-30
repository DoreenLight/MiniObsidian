#include "ui/MarkdownRenderer.h"

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
#include "ui/WebNoteEditor.h"
#endif

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPair>
#include <QRegularExpression>
#include <QSet>
#include <QSize>
#include <QStringList>
#include <QUrl>

namespace miniobsidian {

namespace {

const QString kProseFontStack = QStringLiteral(
    "'iA Writer Quattro S', 'HarmonyOS Sans SC', 'Noto Sans SC', "
    "'Microsoft YaHei UI', 'Segoe UI', sans-serif");
const QString kMonoFontStack = QStringLiteral(
    "'iA Writer Mono V', 'Cascadia Mono', 'JetBrains Mono', 'Consolas', monospace");

QString sanitizeHref(const QString& rawUrl)
{
    const QString trimmed = rawUrl.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QString lower = trimmed.toLower();
    if (lower.startsWith(QLatin1String("javascript:"))
        || lower.startsWith(QLatin1String("data:"))) {
        return {};
    }
    return trimmed.toHtmlEscaped();
}

QString unquoteYaml(const QString& value)
{
    if (value.size() >= 2
        && ((value.front() == QLatin1Char('"') && value.back() == QLatin1Char('"'))
            || (value.front() == QLatin1Char('\'') && value.back() == QLatin1Char('\'')))) {
        return value.mid(1, value.size() - 2);
    }
    return value;
}

struct ParsedFrontmatter {
    QVector<QPair<QString, QString>> fields;
    QStringList tags;
    QStringList aliases;
    int bodyStartLine = 0;
};

ParsedFrontmatter parseYamlFrontmatter(const QStringList& lines)
{
    ParsedFrontmatter res;
    if (lines.isEmpty() || lines.first().trimmed() != QLatin1String("---")) {
        return res;
    }
    int endLine = -1;
    for (int i = 1; i < lines.size() && i < 512; ++i) {
        const QString t = lines.at(i).trimmed();
        if (t == QLatin1String("---") || t == QLatin1String("...")) {
            endLine = i;
            break;
        }
    }
    if (endLine <= 0) {
        return res;
    }

    QString activeKey;
    for (int i = 1; i < endLine; ++i) {
        const QString trimmed = lines.at(i).trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('-')) && !activeKey.isEmpty()) {
            const QString item = unquoteYaml(trimmed.mid(1).trimmed());
            if (!item.isEmpty()) {
                if (activeKey == QLatin1String("tags") || activeKey == QLatin1String("tag")) {
                    res.tags.push_back(item);
                } else if (activeKey == QLatin1String("aliases") || activeKey == QLatin1String("alias")) {
                    res.aliases.push_back(item);
                } else if (!res.fields.isEmpty()) {
                    QString& prev = res.fields.last().second;
                    prev = prev.isEmpty() ? item : (prev + QStringLiteral(", ") + item);
                }
            }
            continue;
        }
        const int colon = trimmed.indexOf(QLatin1Char(':'));
        if (colon <= 0) {
            activeKey.clear();
            continue;
        }
        const QString rawKey = trimmed.left(colon).trimmed();
        activeKey = rawKey.toLower();
        QString val = trimmed.mid(colon + 1).trimmed();
        if (val.startsWith(QLatin1Char('[')) && val.endsWith(QLatin1Char(']'))) {
            const QStringList parts = val.mid(1, val.size() - 2).split(QLatin1Char(','), Qt::SkipEmptyParts);
            QStringList cleaned;
            for (const QString& p : parts) {
                const QString c = unquoteYaml(p.trimmed());
                if (!c.isEmpty()) {
                    cleaned.push_back(c);
                }
            }
            if (activeKey == QLatin1String("tags") || activeKey == QLatin1String("tag")) {
                res.tags.append(cleaned);
            } else if (activeKey == QLatin1String("aliases") || activeKey == QLatin1String("alias")) {
                res.aliases.append(cleaned);
            } else if (!cleaned.isEmpty()) {
                res.fields.push_back({rawKey, cleaned.join(QStringLiteral(", "))});
            }
        } else {
            val = unquoteYaml(val);
            if (!val.isEmpty()) {
                if (activeKey == QLatin1String("tags") || activeKey == QLatin1String("tag")) {
                    for (const QString& p : val.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                        if (!p.trimmed().isEmpty()) {
                            res.tags.push_back(p.trimmed());
                        }
                    }
                } else if (activeKey == QLatin1String("aliases") || activeKey == QLatin1String("alias")) {
                    for (const QString& p : val.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                        if (!p.trimmed().isEmpty()) {
                            res.aliases.push_back(p.trimmed());
                        }
                    }
                } else {
                    res.fields.push_back({rawKey, val});
                }
            }
        }
    }

    int start = endLine + 1;
    while (start < lines.size() && lines.at(start).trimmed().isEmpty()) {
        ++start;
    }
    res.bodyStartLine = start;
    return res;
}

struct InlineStyle {
    QString strongColor;
    QString textColor;
    QString mutedColor;
    QString linkColor;
    QString danglingColor;
    QString accentSoftColor;
    QString codeBg;
    QString codeText;
    QString highlightBg;
    QString tagBg;
    QString tagText;
};

InlineStyle makeInlineStyle(const ThemeColors& colors)
{
    InlineStyle s;
    s.strongColor = colors.titleColor().name();
    s.textColor = colors.text.name();
    s.mutedColor = colors.muted.name();
    s.linkColor = colors.link.name();
    s.danglingColor = colors.danglingLink.name();
    s.accentSoftColor = colors.accentSoft.name();
    s.codeBg = (colors.codeBg.isValid() ? colors.codeBg : colors.surface).name();
    s.codeText = (colors.codeText.isValid() ? colors.codeText : colors.link).name();
    s.highlightBg = (colors.highlightBg.isValid() ? colors.highlightBg : colors.selection).name();
    s.tagBg = colors.dark ? QStringLiteral("#352e47") : QStringLiteral("#e8e2f3");
    s.tagText = colors.dark ? QStringLiteral("#b8a3e0") : QStringLiteral("#6956ac");
    return s;
}

struct RenderContext {
    QString vaultRoot;
    QString noteRelPath;
    int maxImageWidth = 680;
    int embedDepth = 0;
};

struct VaultFileIndex {
    QHash<QString, QString> assets;
    QHash<QString, QString> notesByRelLower;
    QHash<QString, QString> notesByBaseLower;
};

QString resolveVaultAssetPath(const QString& rawTarget,
                              const QString& vaultRoot,
                              const QString& noteRelPath);

QString renderBlocksToHtml(const QStringList& lines,
                           int startLine,
                           const ThemeColors& colors,
                           const InlineStyle& st,
                           const RenderContext& ctx,
                           bool insideContainer);

bool isImageExtension(const QString& target)
{
    const QString clean = target.trimmed().section(QLatin1Char('#'), 0, 0).trimmed();
    const int dot = clean.lastIndexOf(QLatin1Char('.'));
    if (dot < 0) {
        return false;
    }
    const QString ext = clean.mid(dot).toLower();
    return ext == QLatin1String(".png") || ext == QLatin1String(".jpg")
        || ext == QLatin1String(".jpeg") || ext == QLatin1String(".gif")
        || ext == QLatin1String(".webp") || ext == QLatin1String(".svg")
        || ext == QLatin1String(".bmp") || ext == QLatin1String(".ico");
}

bool parseDimensionMeta(const QString& rawMeta, int* widthOut, int* heightOut)
{
    static const QRegularExpression dimRe(QStringLiteral("^(\\d{1,4})(?:x(\\d{1,4}))?$"));
    const QRegularExpressionMatch m = dimRe.match(rawMeta.trimmed());
    if (!m.hasMatch()) {
        return false;
    }
    if (widthOut) {
        *widthOut = m.captured(1).toInt();
    }
    if (heightOut) {
        *heightOut = m.captured(2).isEmpty() ? 0 : m.captured(2).toInt();
    }
    return true;
}

QHash<QString, QString>& attachmentFolderCache()
{
    static QHash<QString, QString> cache;
    return cache;
}

QHash<QString, VaultFileIndex>& vaultIndexCache()
{
    static QHash<QString, VaultFileIndex> indices;
    return indices;
}

QHash<QString, QPair<qint64, QSize>>& imageSizeCache()
{
    static QHash<QString, QPair<qint64, QSize>> cache;
    return cache;
}

QString readObsidianAttachmentFolder(const QString& vaultRoot)
{
    if (vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    auto& cache = attachmentFolderCache();
    const QString canonical = QFileInfo(vaultRoot).canonicalFilePath();
    const QString key = canonical.isEmpty() ? vaultRoot : canonical;
    if (cache.contains(key)) {
        return cache.value(key);
    }
    QString folder;
    QFile f(QDir(key).filePath(QStringLiteral(".obsidian/app.json")));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject()) {
            folder = doc.object().value(QStringLiteral("attachmentFolderPath")).toString().trimmed();
        }
    }
    cache.insert(key, folder);
    return folder;
}

const VaultFileIndex& vaultFileIndex(const QString& vaultRoot, bool forceRebuild)
{
    auto& indices = vaultIndexCache();
    const QString canonical = QFileInfo(vaultRoot).canonicalFilePath();
    const QString key = canonical.isEmpty() ? vaultRoot : canonical;
    if (!forceRebuild && indices.contains(key)) {
        return indices[key];
    }
    VaultFileIndex idx;
    if (!key.isEmpty() && QDir(key).exists()) {
        QStringList dirs{QString()};
        while (!dirs.isEmpty()) {
            const QString prefix = dirs.takeLast();
            QDir dir(QDir(key).filePath(prefix));
            const QFileInfoList entries = dir.entryInfoList(
                QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks);
            for (const QFileInfo& info : entries) {
                const QString name = info.fileName();
                const QString rel = prefix.isEmpty() ? name : (prefix + QLatin1Char('/') + name);
                if (info.isDir()) {
                    if (name.compare(QStringLiteral(".git"), Qt::CaseInsensitive) == 0
                        || name.compare(QStringLiteral(".miniobsidian"), Qt::CaseInsensitive) == 0
                        || name.compare(QStringLiteral(".obsidian"), Qt::CaseInsensitive) == 0
                        || name.compare(QStringLiteral(".trash"), Qt::CaseInsensitive) == 0
                        || name.compare(QStringLiteral("node_modules"), Qt::CaseInsensitive) == 0) {
                        continue;
                    }
                    dirs.push_back(rel);
                } else if (name.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
                    const QString absPath = info.absoluteFilePath();
                    const QString relLower = rel.toLower();
                    if (!idx.notesByRelLower.contains(relLower)) {
                        idx.notesByRelLower.insert(relLower, absPath);
                    }
                    const QString baseLower = info.completeBaseName().toLower();
                    if (!idx.notesByBaseLower.contains(baseLower)) {
                        idx.notesByBaseLower.insert(baseLower, absPath);
                    }
                } else {
                    const QString lowerName = name.toLower();
                    if (!idx.assets.contains(lowerName)) {
                        idx.assets.insert(lowerName, info.absoluteFilePath());
                    }
                }
            }
        }
    }
    indices.insert(key, std::move(idx));
    return indices[key];
}

const QHash<QString, QString>& vaultAssetIndex(const QString& vaultRoot, bool forceRebuild)
{
    return vaultFileIndex(vaultRoot, forceRebuild).assets;
}

QString resolveVaultNotePath(const QString& rawTarget,
                             const QString& vaultRoot,
                             const QString& noteRelPath,
                             QString* outRelPath = nullptr)
{
    QString trimmed = rawTarget.trimmed().section(QLatin1Char('#'), 0, 0).trimmed();
    if (trimmed.isEmpty() || vaultRoot.trimmed().isEmpty() || isImageExtension(trimmed)) {
        return {};
    }
    trimmed.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (trimmed.startsWith(QStringLiteral("./"))) {
        trimmed.remove(0, 2);
    }
    if (trimmed.isEmpty()) {
        return {};
    }

    const QDir rootDir(vaultRoot);
    const QString rootCanonical = QFileInfo(vaultRoot).canonicalFilePath();
    const QString noteAbs = noteRelPath.trimmed().isEmpty() ? QString() : rootDir.filePath(noteRelPath);
    const QDir noteDir = noteAbs.isEmpty() ? rootDir : QFileInfo(noteAbs).dir();

    QString withExt = trimmed;
    if (!withExt.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        withExt += QStringLiteral(".md");
    }

    auto finishHit = [&](const QString& canonicalPath) -> QString {
        if (outRelPath && !rootCanonical.isEmpty()) {
            *outRelPath = QDir(rootCanonical).relativeFilePath(canonicalPath).replace(QLatin1Char('\\'), QLatin1Char('/'));
        }
        return canonicalPath;
    };

    QStringList directCandidates;
    if (!noteAbs.isEmpty()) {
        directCandidates << noteDir.filePath(withExt);
    }
    directCandidates << rootDir.filePath(withExt);

    for (const QString& cand : directCandidates) {
        const QFileInfo fi(cand);
        if (fi.isFile()) {
            const QString canon = fi.canonicalFilePath();
            if (!canon.isEmpty()) {
                return finishHit(canon);
            }
        }
    }

    auto lookupInIdx = [&](bool forceRebuild) -> QString {
        const VaultFileIndex& idx = vaultFileIndex(vaultRoot, forceRebuild);
        QString hit = idx.notesByRelLower.value(withExt.toLower());
        if (hit.isEmpty()) {
            const QString base = QFileInfo(trimmed).completeBaseName().toLower();
            if (!base.isEmpty()) {
                hit = idx.notesByBaseLower.value(base);
            }
        }
        return hit;
    };

    QString hit = lookupInIdx(false);
    if (hit.isEmpty() || !QFileInfo::exists(hit)) {
        hit = lookupInIdx(true);
    }
    if (!hit.isEmpty() && QFileInfo::exists(hit)) {
        const QString canon = QFileInfo(hit).canonicalFilePath();
        return finishHit(canon.isEmpty() ? hit : canon);
    }
    return {};
}

QString extractHeadingSection(const QString& markdownRaw, const QString& headingAnchor)
{
    QString normalized = markdownRaw;
    if (normalized.startsWith(QChar(0xFEFF))) {
        normalized.remove(0, 1);
    }
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QStringList rawLines = normalized.split(QLatin1Char('\n'));
    const ParsedFrontmatter fm = parseYamlFrontmatter(rawLines);
    const QStringList bodyLines = rawLines.mid(fm.bodyStartLine);
    const QString anchor = headingAnchor.trimmed().simplified();
    if (anchor.isEmpty()) {
        return bodyLines.join(QLatin1Char('\n'));
    }

    static const QRegularExpression headingLineRe(QStringLiteral("^(#{1,6})\\s+(.*)$"));
    bool inCodeFence = false;
    QChar fenceChar;
    int fenceLen = 0;
    int matchedLevel = 0;
    QStringList section;

    for (const QString& line : bodyLines) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
            const QChar ch = trimmed.at(0);
            int len = 0;
            while (len < trimmed.size() && trimmed.at(len) == ch) {
                ++len;
            }
            if (len >= 3) {
                if (!inCodeFence) {
                    inCodeFence = true;
                    fenceChar = ch;
                    fenceLen = len;
                } else if (ch == fenceChar && len >= fenceLen && len == trimmed.size()) {
                    inCodeFence = false;
                }
            }
        }
        if (!inCodeFence) {
            const QRegularExpressionMatch hm = headingLineRe.match(trimmed);
            if (hm.hasMatch()) {
                const int level = hm.captured(1).size();
                const QString title = hm.captured(2).trimmed().simplified();
                if (matchedLevel == 0) {
                    if (title.compare(anchor, Qt::CaseInsensitive) == 0) {
                        matchedLevel = level;
                        section.push_back(line);
                        continue;
                    }
                } else if (level <= matchedLevel) {
                    break;
                }
            }
        }
        if (matchedLevel > 0) {
            section.push_back(line);
        }
    }
    return section.join(QLatin1Char('\n'));
}

QString renderNoteEmbedHtml(const QString& innerExpr,
                            const ThemeColors& colors,
                            const InlineStyle& st,
                            const RenderContext& ctx)
{
    if (ctx.embedDepth >= 1 || ctx.vaultRoot.trimmed().isEmpty()) {
        return {};
    }

    QString targetPart = innerExpr.trimmed();
    QString aliasPart;
    if (const int pipe = targetPart.indexOf(QLatin1Char('|')); pipe >= 0) {
        aliasPart = targetPart.mid(pipe + 1).trimmed();
        targetPart = targetPart.left(pipe).trimmed();
    }
    QString anchor;
    if (const int hash = targetPart.indexOf(QLatin1Char('#')); hash >= 0) {
        anchor = targetPart.mid(hash + 1).trimmed();
        targetPart = targetPart.left(hash).trimmed();
    }
    if (targetPart.isEmpty() || isImageExtension(targetPart)) {
        return {};
    }
    // If target resolves to a non-markdown attachment (PDF/zip/etc.), let inline handler draw attachment chip.
    if (!resolveVaultAssetPath(targetPart, ctx.vaultRoot, ctx.noteRelPath).isEmpty()) {
        return {};
    }

    QString targetRelPath;
    const QString absNote = resolveVaultNotePath(targetPart, ctx.vaultRoot, ctx.noteRelPath, &targetRelPath);
    if (absNote.isEmpty()) {
        return {};
    }

    // Prevent infinite or redundant whole-note self-embedding.
    if (!ctx.noteRelPath.isEmpty()) {
        const QString curCanon = QFileInfo(QDir(ctx.vaultRoot).filePath(ctx.noteRelPath)).canonicalFilePath();
        if (!curCanon.isEmpty() && curCanon == absNote && anchor.isEmpty()) {
            return {};
        }
    }

    QFile f(absNote);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QString rawNote = QString::fromUtf8(f.readAll());
    QString excerpt = extractHeadingSection(rawNote, anchor);
    if (excerpt.trimmed().isEmpty()) {
        excerpt = anchor.isEmpty()
            ? QStringLiteral("（嵌入笔记暂无正文）")
            : QStringLiteral("（未找到小节 #%1）").arg(anchor);
    } else if (excerpt.size() > 1800) {
        int cut = excerpt.lastIndexOf(QLatin1Char('\n'), 1800);
        if (cut < 800) {
            cut = 1800;
        }
        excerpt = excerpt.left(cut) + QStringLiteral("\n\n…");
    }

    RenderContext childCtx = ctx;
    childCtx.embedDepth = ctx.embedDepth + 1;
    childCtx.noteRelPath = targetRelPath.isEmpty() ? targetPart : targetRelPath;
    const QStringList embedLines = excerpt.split(QLatin1Char('\n'));
    const QString innerHtml = renderBlocksToHtml(embedLines, 0, colors, st, childCtx, true);

    QUrl linkUrl;
    linkUrl.setScheme(QStringLiteral("wikilink"));
    linkUrl.setPath(targetPart);
    if (!anchor.isEmpty()) {
        linkUrl.setFragment(anchor);
    }
    const QString safeHref = sanitizeHref(linkUrl.toString());
    const QString headerTitle = !aliasPart.isEmpty()
        ? aliasPart
        : (anchor.isEmpty() ? QFileInfo(absNote).completeBaseName()
                            : QStringLiteral("%1 › %2").arg(QFileInfo(absNote).completeBaseName(), anchor));

    const QString barHex = colors.accent.name();
    const QString bgHex = (colors.blockquoteBg.isValid() ? colors.blockquoteBg : colors.surface).name();
    return QStringLiteral(
        "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" "
        "style=\"margin-top:10px; margin-bottom:12px;\">"
        "<tr>"
        "<td width=\"3\" style=\"background-color:%1;\"></td>"
        "<td style=\"background-color:%2; padding:8px 12px; color:%3;\">"
        "<div style=\"font-size:12px; font-weight:700; margin-bottom:4px;\">"
        "<a href=\"%4\" style=\"color:%5; text-decoration:none;\">📄 %6</a></div>"
        "%7"
        "</td></tr></table>")
        .arg(barHex, bgHex, st.textColor, safeHref, st.linkColor, headerTitle.toHtmlEscaped(), innerHtml);
}

QString resolveVaultAssetPath(const QString& rawTarget,
                              const QString& vaultRoot,
                              const QString& noteRelPath)
{
    const QString trimmed = rawTarget.trimmed().section(QLatin1Char('#'), 0, 0).trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QString lower = trimmed.toLower();
    if (lower.startsWith(QLatin1String("http://"))
        || lower.startsWith(QLatin1String("https://"))
        || lower.startsWith(QLatin1String("file://"))) {
        return {};
    }
    if (vaultRoot.trimmed().isEmpty()) {
        return {};
    }

    QStringList variants{trimmed};
    const QString decoded = QUrl::fromPercentEncoding(trimmed.toUtf8());
    if (!decoded.isEmpty() && decoded != trimmed) {
        variants.push_back(decoded);
    }

    const QDir rootDir(vaultRoot);
    const QString noteAbs = noteRelPath.trimmed().isEmpty()
        ? QString()
        : rootDir.filePath(noteRelPath);
    const QDir noteDir = noteAbs.isEmpty() ? rootDir : QFileInfo(noteAbs).dir();
    const QString attachSetting = readObsidianAttachmentFolder(vaultRoot);

    auto probeCandidate = [](const QString& candidate) -> QString {
        const QFileInfo fi(candidate);
        return fi.isFile() ? fi.canonicalFilePath() : QString();
    };

    for (const QString& v : variants) {
        QString rel = v;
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
            const QString found = probeCandidate(c);
            if (!found.isEmpty()) {
                return found;
            }
        }
    }

    for (const QString& v : variants) {
        const QString fileName = QFileInfo(v).fileName().toLower();
        if (fileName.isEmpty()) {
            continue;
        }
        const auto& idx = vaultAssetIndex(vaultRoot, false);
        QString hit = idx.value(fileName);
        if (hit.isEmpty() || !QFileInfo::exists(hit)) {
            hit = vaultAssetIndex(vaultRoot, true).value(fileName);
        }
        if (!hit.isEmpty() && QFileInfo::exists(hit)) {
            return hit;
        }
    }
    return {};
}

bool isSafeDataImageUri(const QString& rawUrl)
{
    static const QRegularExpression dataImgRe(
        QStringLiteral("^data:image/(svg\\+xml|png|jpe?g|gif|webp|bmp)(?:;|,)"),
        QRegularExpression::CaseInsensitiveOption);
    return dataImgRe.match(rawUrl.trimmed()).hasMatch();
}

QString extractMarkdownImageSrc(const QString& rawInsideParens)
{
    const QString trimmed = rawInsideParens.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    if (trimmed.startsWith(QLatin1Char('<'))) {
        const int endAngle = trimmed.indexOf(QLatin1Char('>'));
        if (endAngle <= 1) {
            return {};
        }
        return trimmed.mid(1, endAngle - 1).trimmed();
    }
    if (trimmed.toLower().startsWith(QLatin1String("data:"))) {
        static const QRegularExpression titleRe(QStringLiteral("\\s+[\"'\\(]"));
        const QRegularExpressionMatch tm = titleRe.match(trimmed);
        return tm.hasMatch() ? trimmed.left(tm.capturedStart()).trimmed() : trimmed;
    }
    static const QRegularExpression wsRe(QStringLiteral("\\s"));
    const QRegularExpressionMatch wm = wsRe.match(trimmed);
    return wm.hasMatch() ? trimmed.left(wm.capturedStart()).trimmed() : trimmed;
}

QString sanitizeSvgForQt(const QString& rawSvg)
{
    QString s = rawSvg.trimmed();
    if (s.isEmpty()) {
        return {};
    }
    static const QRegularExpression xmlDeclRe(QStringLiteral("^(\\s*<\\?xml[^>]*\\?>)+"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression doctypeRe(QStringLiteral("^(\\s*<!DOCTYPE[^>]*>)+"),
                                              QRegularExpression::CaseInsensitiveOption);
    s.remove(xmlDeclRe);
    s.remove(doctypeRe);
    s = s.trimmed();

    static const QRegularExpression openSvgRe(QStringLiteral("^<svg(?=\\s|>|/)([^>]*)>"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeSvgRe(QStringLiteral("</svg>\\s*$"),
                                               QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch openMatch = openSvgRe.match(s);
    if (!openMatch.hasMatch() || !closeSvgRe.match(s).hasMatch()) {
        return {};
    }

    static const QRegularExpression dangerousBlockRe(
        QStringLiteral("<(script|iframe|object|embed|applet)\\b[^>]*>[\\s\\S]*?</\\1>"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression dangerousSelfClosingRe(
        QStringLiteral("<(script|iframe|object|embed|applet|meta|link|base)\\b[^>]*/?>"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression eventAttrRe(
        QStringLiteral("\\s+on[a-z]+\\s*=\\s*(?:\"[^\"]*\"|'[^']*'|[^\\s>]+)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression jsHrefRe(
        QStringLiteral("(href|xlink:href|src)\\s*=\\s*([\"'])\\s*(?:javascript|vbscript):[^\"']*\\2"),
        QRegularExpression::CaseInsensitiveOption);

    s.remove(dangerousBlockRe);
    s.remove(dangerousSelfClosingRe);
    s.remove(eventAttrRe);
    s.replace(jsHrefRe, QStringLiteral("\\1=\\2#\\2"));

    const QRegularExpressionMatch refreshedOpen = openSvgRe.match(s);
    if (refreshedOpen.hasMatch()) {
        QString attrs = refreshedOpen.captured(1);
        if (!attrs.contains(QStringLiteral("xmlns="), Qt::CaseInsensitive)) {
            attrs += QStringLiteral(" xmlns=\"http://www.w3.org/2000/svg\"");
        }
        if (s.contains(QStringLiteral("xlink:"), Qt::CaseInsensitive)
            && !attrs.contains(QStringLiteral("xmlns:xlink="), Qt::CaseInsensitive)) {
            attrs += QStringLiteral(" xmlns:xlink=\"http://www.w3.org/1999/xlink\"");
        }
        s.replace(0, refreshedOpen.capturedLength(0), QStringLiteral("<svg%1>").arg(attrs));
    }
    return s;
}

int countSvgTagDelta(const QString& text)
{
    static const QRegularExpression openRe(QStringLiteral("<svg(?=\\s|>|/)"),
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeRe(QStringLiteral("</svg>"),
                                            QRegularExpression::CaseInsensitiveOption);
    int delta = 0;
    auto itOpen = openRe.globalMatch(text);
    while (itOpen.hasNext()) {
        itOpen.next();
        ++delta;
    }
    auto itClose = closeRe.globalMatch(text);
    while (itClose.hasNext()) {
        itClose.next();
        --delta;
    }
    return delta;
}

QString buildInlineSvgImageHtml(const QString& rawSvg, int maxImageWidth)
{
    const QString sanitized = sanitizeSvgForQt(rawSvg);
    if (sanitized.isEmpty()) {
        return {};
    }
    QByteArray svgBytes = sanitized.toUtf8();
    QBuffer buf(&svgBytes);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf, "svg");
    QSize natural = reader.size();
    if (!natural.isValid()) {
        static const QRegularExpression vbRe(
            QStringLiteral("viewBox\\s*=\\s*[\"'][^\"'\\d-]*[-\\d.]+[\\s,]+[-\\d.]+[\\s,]+([\\d.]+)[\\s,]+([\\d.]+)"),
            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch vbm = vbRe.match(sanitized);
        if (vbm.hasMatch()) {
            const int w = qRound(vbm.captured(1).toDouble());
            const int h = qRound(vbm.captured(2).toDouble());
            if (w > 0 && h > 0) {
                natural = QSize(w, h);
            }
        }
    }

    const int maxW = qMax(180, maxImageWidth);
    QString attrs;
    if (natural.isValid() && natural.width() > maxW) {
        attrs = QStringLiteral(" width=\"%1\"").arg(maxW);
    }
    const QString dataUri = QStringLiteral("data:image/svg+xml;base64,")
        + QString::fromLatin1(svgBytes.toBase64());
    return QStringLiteral("<img src=\"%1\" alt=\"SVG\"%2 />").arg(dataUri, attrs);
}

QString buildImageHtml(const QString& rawSrc,
                       const QString& alt,
                       int explicitWidth,
                       int explicitHeight,
                       const InlineStyle& st,
                       const RenderContext& ctx)
{
    const QString trimmed = rawSrc.trimmed();
    const QString lower = trimmed.toLower();
    if (lower.startsWith(QLatin1String("http://"))
        || lower.startsWith(QLatin1String("https://"))
        || lower.startsWith(QLatin1String("file://"))
        || isSafeDataImageUri(trimmed)) {
        const QString safeSrc = isSafeDataImageUri(trimmed) ? trimmed.toHtmlEscaped() : sanitizeHref(trimmed);
        if (safeSrc.isEmpty()) {
            return {};
        }
        QString attrs;
        if (explicitWidth > 0) {
            attrs += QStringLiteral(" width=\"%1\"").arg(qMin(explicitWidth, ctx.maxImageWidth));
        }
        if (explicitHeight > 0 && explicitWidth <= ctx.maxImageWidth) {
            attrs += QStringLiteral(" height=\"%1\"").arg(explicitHeight);
        }
        return QStringLiteral("<img src=\"%1\" alt=\"%2\"%3 />")
            .arg(safeSrc, alt.toHtmlEscaped(), attrs);
    }

    const QString absPath = resolveVaultAssetPath(trimmed, ctx.vaultRoot, ctx.noteRelPath);
    if (absPath.isEmpty()) {
        if (ctx.vaultRoot.trimmed().isEmpty()) {
            const QString safeSrc = sanitizeHref(trimmed);
            return safeSrc.isEmpty()
                ? QString()
                : QStringLiteral("<img src=\"%1\" alt=\"%2\" />").arg(safeSrc, alt.toHtmlEscaped());
        }
        const QString label = alt.trimmed().isEmpty() ? QFileInfo(trimmed).fileName() : alt.trimmed();
        return QStringLiteral(
            "<span style=\"background-color:%1; color:%2; font-size:12px;\">"
            "&nbsp;[附件未找到: %3]&nbsp;</span>")
            .arg(st.codeBg, st.mutedColor, label.toHtmlEscaped());
    }

    const int maxW = qMax(180, ctx.maxImageWidth);
    QSize natural;
    const QFileInfo imgInfo(absPath);
    const qint64 imgMtime = imgInfo.lastModified().toMSecsSinceEpoch();
    auto& imgSizes = imageSizeCache();
    const auto cachedImg = imgSizes.constFind(absPath);
    if (cachedImg != imgSizes.constEnd() && cachedImg->first == imgMtime) {
        natural = cachedImg->second;
    } else {
        natural = QImageReader(absPath).size();
        if (imgSizes.size() > 2048) {
            imgSizes.clear();
        }
        imgSizes.insert(absPath, qMakePair(imgMtime, natural));
    }
    int targetW = 0;
    if (explicitWidth > 0) {
        targetW = qMin(explicitWidth, maxW);
    } else if (natural.isValid() && natural.width() > maxW) {
        targetW = maxW;
    }

    QString attrs;
    if (targetW > 0) {
        attrs += QStringLiteral(" width=\"%1\"").arg(targetW);
    }
    if (explicitHeight > 0 && (explicitWidth <= 0 || explicitWidth <= maxW)) {
        attrs += QStringLiteral(" height=\"%1\"").arg(explicitHeight);
    }

    const QString fileUrl = QUrl::fromLocalFile(absPath).toString().toHtmlEscaped();
    return QStringLiteral("<img src=\"%1\" alt=\"%2\"%3 />")
        .arg(fileUrl, alt.toHtmlEscaped(), attrs);
}

QString renderInlineMarkdown(const QString& raw, const InlineStyle& st, const RenderContext& ctx);

QString formatLinkHtml(const QString& labelHtml, const QString& rawUrl, const InlineStyle& st)
{
    const QString safeHref = sanitizeHref(rawUrl);
    if (safeHref.isEmpty()) {
        return labelHtml;
    }
    const QString lower = rawUrl.trimmed().toLower();
    if (lower.startsWith(QLatin1String("wikilink-dangling"))
        || (lower.startsWith(QLatin1String("wikilink")) && lower.contains(QLatin1String("dangling=1")))) {
        return QStringLiteral("<a href=\"%1\" style=\"color:%2; text-decoration:underline;\">%3</a>")
            .arg(safeHref, st.danglingColor, labelHtml);
    }
    if (lower.startsWith(QLatin1String("wikilink"))) {
        return QStringLiteral("<a href=\"%1\" style=\"color:%2; text-decoration:underline;\">%3</a>")
            .arg(safeHref, st.linkColor, labelHtml);
    }
    return QStringLiteral("<a href=\"%1\" style=\"color:%2; text-decoration:underline;\">%3</a>"
                          "<span style=\"color:%4; font-size:11px;\">&thinsp;↗</span>")
        .arg(safeHref, st.linkColor, labelHtml, st.accentSoftColor);
}

QString renderWikilinkFallback(const QString& inner, const InlineStyle& st)
{
    QString targetPart = inner;
    QString alias;
    const int pipe = inner.indexOf(QLatin1Char('|'));
    if (pipe >= 0) {
        targetPart = inner.left(pipe).trimmed();
        alias = inner.mid(pipe + 1).trimmed();
    }
    QString anchor;
    QString cleanTarget = targetPart.trimmed();
    const int hash = cleanTarget.indexOf(QLatin1Char('#'));
    if (hash >= 0) {
        anchor = cleanTarget.mid(hash + 1).trimmed();
        cleanTarget = cleanTarget.left(hash).trimmed();
    }
    const QString label = !alias.isEmpty() ? alias : (!anchor.isEmpty() && cleanTarget.isEmpty() ? anchor : targetPart);
    QUrl url;
    url.setScheme(QStringLiteral("wikilink"));
    if (!cleanTarget.isEmpty()) {
        url.setPath(cleanTarget);
    }
    if (!anchor.isEmpty()) {
        url.setFragment(anchor);
    }
    return formatLinkHtml(label.toHtmlEscaped(), url.toString(), st);
}

bool isWordOrBoundaryBeforeHash(const QString& text, int pos)
{
    if (pos == 0) {
        return true;
    }
    const QChar prev = text.at(pos - 1);
    return prev.isSpace() || prev == QLatin1Char('(') || prev == QChar(u'（')
        || prev == QLatin1Char('[') || prev == QLatin1Char(',');
}

int findClosingDelimiter(const QString& text, int from, const QString& delim)
{
    int idx = from;
    while (idx < text.size()) {
        const int found = text.indexOf(delim, idx);
        if (found < 0) {
            return -1;
        }
        if (found > 0 && text.at(found - 1) == QLatin1Char('\\')) {
            idx = found + delim.size();
            continue;
        }
        return found;
    }
    return -1;
}

QString renderInlineMarkdown(const QString& raw, const InlineStyle& st, const RenderContext& ctx)
{
    QString out;
    out.reserve(raw.size() * 2);

    const int n = raw.size();
    int i = 0;
    while (i < n) {
        const QChar ch = raw.at(i);

        // Escaped punctuation
        if (ch == QLatin1Char('\\') && i + 1 < n && raw.at(i + 1).isPunct()) {
            out.append(raw.mid(i + 1, 1).toHtmlEscaped());
            i += 2;
            continue;
        }

        // Inline code spans (`...` or ``...``)
        if (ch == QLatin1Char('`')) {
            int ticks = 0;
            while (i + ticks < n && raw.at(i + ticks) == QLatin1Char('`')) {
                ++ticks;
            }
            const QString fence(ticks, QLatin1Char('`'));
            const int close = raw.indexOf(fence, i + ticks);
            if (close > i + ticks) {
                QString code = raw.mid(i + ticks, close - (i + ticks));
                if (ticks > 1 && code.startsWith(QLatin1Char(' ')) && code.endsWith(QLatin1Char(' '))
                    && code.size() >= 2) {
                    code = code.mid(1, code.size() - 2);
                }
                out.append(QStringLiteral(
                    "<span style=\"background-color:%1; color:%2; font-family:%3; font-size:13.5px;\">"
                    "&nbsp;%4&nbsp;</span>")
                               .arg(st.codeBg, st.codeText, kMonoFontStack, code.toHtmlEscaped()));
                i = close + ticks;
                continue;
            }
        }

        // Obsidian embed ![[...]] (images, attachments, or embedded notes)
        if (ch == QLatin1Char('!') && i + 2 < n && raw.at(i + 1) == QLatin1Char('[')
            && raw.at(i + 2) == QLatin1Char('[')) {
            const int close = raw.indexOf(QStringLiteral("]]"), i + 3);
            if (close > i + 3) {
                const QString inner = raw.mid(i + 3, close - (i + 3)).trimmed();
                QString targetPart = inner;
                QString metaPart;
                if (const int pipe = inner.indexOf(QLatin1Char('|')); pipe >= 0) {
                    targetPart = inner.left(pipe).trimmed();
                    metaPart = inner.mid(pipe + 1).trimmed();
                }
                int expW = 0;
                int expH = 0;
                QString alt = targetPart;
                if (!metaPart.isEmpty() && !parseDimensionMeta(metaPart, &expW, &expH)) {
                    alt = metaPart;
                }
                if (isImageExtension(targetPart)) {
                    out.append(buildImageHtml(targetPart, alt, expW, expH, st, ctx));
                } else {
                    const QString absAsset = resolveVaultAssetPath(
                        targetPart, ctx.vaultRoot, ctx.noteRelPath);
                    if (!absAsset.isEmpty()) {
                        const QString href = QUrl::fromLocalFile(absAsset).toString().toHtmlEscaped();
                        const QString label = metaPart.isEmpty()
                            ? QFileInfo(targetPart).fileName()
                            : metaPart;
                        out.append(QStringLiteral(
                            "<a href=\"%1\" style=\"color:%2; text-decoration:underline;\">"
                            "📎 %3</a>")
                                       .arg(href, st.linkColor, label.toHtmlEscaped()));
                    } else {
                        out.append(QStringLiteral("<span style=\"color:%1;\">📄 </span>")
                                       .arg(st.mutedColor)
                                   + renderWikilinkFallback(inner, st));
                    }
                }
                i = close + 2;
                continue;
            }
        }

        // Inline <svg ...>...</svg> inside a paragraph (placed after backtick code spans)
        if (ch == QLatin1Char('<') && raw.mid(i, 4).compare(QLatin1String("<svg"), Qt::CaseInsensitive) == 0
            && (i + 4 == n || raw.at(i + 4).isSpace() || raw.at(i + 4) == QLatin1Char('>') || raw.at(i + 4) == QLatin1Char('/'))) {
            int scan = i + 4;
            int depth = 1;
            int closeEnd = -1;
            while (scan < n) {
                const int nextTag = raw.indexOf(QLatin1Char('<'), scan);
                if (nextTag < 0) {
                    break;
                }
                if (raw.mid(nextTag, 6).compare(QLatin1String("</svg>"), Qt::CaseInsensitive) == 0) {
                    --depth;
                    if (depth == 0) {
                        closeEnd = nextTag + 6;
                        break;
                    }
                    scan = nextTag + 6;
                } else if (raw.mid(nextTag, 4).compare(QLatin1String("<svg"), Qt::CaseInsensitive) == 0
                           && (nextTag + 4 == n || raw.at(nextTag + 4).isSpace()
                               || raw.at(nextTag + 4) == QLatin1Char('>')
                               || raw.at(nextTag + 4) == QLatin1Char('/'))) {
                    ++depth;
                    scan = nextTag + 4;
                } else {
                    scan = nextTag + 1;
                }
            }
            if (closeEnd > i) {
                const QString svgImg = buildInlineSvgImageHtml(raw.mid(i, closeEnd - i), ctx.maxImageWidth);
                if (!svgImg.isEmpty()) {
                    out.append(svgImg);
                    i = closeEnd;
                    continue;
                }
            }
        }

        // Image ![alt](url) (also supports ![alt|500](url), balanced parens, and <url> "title")
        if (ch == QLatin1Char('!') && i + 1 < n && raw.at(i + 1) == QLatin1Char('[')) {
            const int closeBracket = raw.indexOf(QLatin1Char(']'), i + 2);
            if (closeBracket > i + 1 && closeBracket + 1 < n && raw.at(closeBracket + 1) == QLatin1Char('(')) {
                int depth = 1;
                int closeParen = closeBracket + 2;
                while (closeParen < n && depth > 0) {
                    if (raw.at(closeParen) == QLatin1Char('\\') && closeParen + 1 < n) {
                        closeParen += 2;
                        continue;
                    }
                    if (raw.at(closeParen) == QLatin1Char('(')) {
                        ++depth;
                    } else if (raw.at(closeParen) == QLatin1Char(')')) {
                        --depth;
                        if (depth == 0) {
                            break;
                        }
                    }
                    ++closeParen;
                }
                if (depth == 0 && closeParen > closeBracket + 1) {
                    QString alt = raw.mid(i + 2, closeBracket - (i + 2));
                    const QString src = extractMarkdownImageSrc(
                        raw.mid(closeBracket + 2, closeParen - (closeBracket + 2)));
                    int expW = 0;
                    int expH = 0;
                    if (const int pipe = alt.lastIndexOf(QLatin1Char('|')); pipe >= 0) {
                        if (parseDimensionMeta(alt.mid(pipe + 1), &expW, &expH)) {
                            alt = alt.left(pipe).trimmed();
                        }
                    }
                    const QString imgHtml = buildImageHtml(src, alt, expW, expH, st, ctx);
                    if (!imgHtml.isEmpty()) {
                        out.append(imgHtml);
                        i = closeParen + 1;
                        continue;
                    }
                }
            }
        }

        // Raw Obsidian wikilink fallback [[...]]
        if (ch == QLatin1Char('[') && i + 1 < n && raw.at(i + 1) == QLatin1Char('[')) {
            const int close = raw.indexOf(QStringLiteral("]]"), i + 2);
            if (close > i + 2) {
                const QString inner = raw.mid(i + 2, close - (i + 2));
                out.append(renderWikilinkFallback(inner, st));
                i = close + 2;
                continue;
            }
        }

        // Markdown link [label](url)
        if (ch == QLatin1Char('[')) {
            const int closeBracket = raw.indexOf(QLatin1Char(']'), i + 1);
            if (closeBracket > i && closeBracket + 1 < n && raw.at(closeBracket + 1) == QLatin1Char('(')) {
                int depth = 1;
                int p = closeBracket + 2;
                while (p < n && depth > 0) {
                    if (raw.at(p) == QLatin1Char('(')) {
                        ++depth;
                    } else if (raw.at(p) == QLatin1Char(')')) {
                        --depth;
                        if (depth == 0) {
                            break;
                        }
                    }
                    ++p;
                }
                if (depth == 0 && p < n) {
                    const QString label = raw.mid(i + 1, closeBracket - (i + 1));
                    const QString url = raw.mid(closeBracket + 2, p - (closeBracket + 2));
                    out.append(formatLinkHtml(renderInlineMarkdown(label, st, ctx), url, st));
                    i = p + 1;
                    continue;
                }
            }
        }

        // Bold + italic ***...***
        if (raw.mid(i, 3) == QLatin1String("***")) {
            const int close = findClosingDelimiter(raw, i + 3, QStringLiteral("***"));
            if (close > i + 3) {
                out.append(QStringLiteral("<b style=\"font-weight:700; color:%1;\"><i>%2</i></b>")
                               .arg(st.strongColor,
                                    renderInlineMarkdown(raw.mid(i + 3, close - (i + 3)), st, ctx)));
                i = close + 3;
                continue;
            }
        }

        // Bold **...**
        if (raw.mid(i, 2) == QLatin1String("**")) {
            const int close = findClosingDelimiter(raw, i + 2, QStringLiteral("**"));
            if (close > i + 2) {
                out.append(QStringLiteral("<b style=\"font-weight:700; color:%1;\">%2</b>")
                               .arg(st.strongColor,
                                    renderInlineMarkdown(raw.mid(i + 2, close - (i + 2)), st, ctx)));
                i = close + 2;
                continue;
            }
        }

        // Highlight ==...==
        if (raw.mid(i, 2) == QLatin1String("==")) {
            const int close = findClosingDelimiter(raw, i + 2, QStringLiteral("=="));
            if (close > i + 2) {
                out.append(QStringLiteral(
                    "<span style=\"background-color:%1; color:%2;\">&thinsp;%3&thinsp;</span>")
                               .arg(st.highlightBg, st.strongColor,
                                    renderInlineMarkdown(raw.mid(i + 2, close - (i + 2)), st, ctx)));
                i = close + 2;
                continue;
            }
        }

        // Strikethrough ~~...~~
        if (raw.mid(i, 2) == QLatin1String("~~")) {
            const int close = findClosingDelimiter(raw, i + 2, QStringLiteral("~~"));
            if (close > i + 2) {
                out.append(QStringLiteral("<s style=\"color:%1;\">%2</s>")
                               .arg(st.mutedColor,
                                    renderInlineMarkdown(raw.mid(i + 2, close - (i + 2)), st, ctx)));
                i = close + 2;
                continue;
            }
        }

        // Italic *...*
        if (ch == QLatin1Char('*') && (i + 1 >= n || !raw.at(i + 1).isSpace())) {
            const int close = findClosingDelimiter(raw, i + 1, QStringLiteral("*"));
            if (close > i + 1 && !raw.at(close - 1).isSpace()) {
                out.append(QStringLiteral("<i>%1</i>")
                               .arg(renderInlineMarkdown(raw.mid(i + 1, close - (i + 1)), st, ctx)));
                i = close + 1;
                continue;
            }
        }

        // Inline #tag pills (only outside words/URLs, and not pure #digits)
        if (ch == QLatin1Char('#') && isWordOrBoundaryBeforeHash(raw, i) && i + 1 < n) {
            static const QRegularExpression tagRe(QStringLiteral("^#([\\p{L}\\p{N}_/-]+)"));
            const QRegularExpressionMatch tm = tagRe.match(raw.mid(i));
            if (tm.hasMatch()) {
                const QString tagBody = tm.captured(1);
                bool allDigits = true;
                for (const QChar c : tagBody) {
                    if (!c.isDigit()) {
                        allDigits = false;
                        break;
                    }
                }
                if (!allDigits) {
                    out.append(QStringLiteral(
                        "<span style=\"background-color:%1; color:%2; font-size:12.5px;\">"
                        "&thinsp;#%3&thinsp;</span>")
                                   .arg(st.tagBg, st.tagText, tagBody.toHtmlEscaped()));
                    i += tm.capturedLength(0);
                    continue;
                }
            }
        }

        // Plain character
        if (ch == QLatin1Char('<')) {
            out.append(QStringLiteral("&lt;"));
        } else if (ch == QLatin1Char('>')) {
            out.append(QStringLiteral("&gt;"));
        } else if (ch == QLatin1Char('&')) {
            out.append(QStringLiteral("&amp;"));
        } else {
            out.append(ch);
        }
        ++i;
    }
    return out;
}

int leadingSpaces(const QString& line)
{
    int spaces = 0;
    for (const QChar c : line) {
        if (c == QLatin1Char(' ')) {
            ++spaces;
        } else if (c == QLatin1Char('\t')) {
            spaces += 4;
        } else {
            break;
        }
    }
    return spaces;
}

struct ListMatch {
    bool matched = false;
    bool ordered = false;
    int startNumber = 1;
    int indent = 0;
    bool isTask = false;
    bool checked = false;
    QString body;
};

ListMatch matchListLine(const QString& line)
{
    ListMatch res;
    static const QRegularExpression ulRe(QStringLiteral("^([ \\t]*)[-*+]\\s+(.*)$"));
    static const QRegularExpression olRe(QStringLiteral("^([ \\t]*)(\\d+)\\.\\s+(.*)$"));
    static const QRegularExpression taskRe(QStringLiteral("^\\[([ xX])\\]\\s*(.*)$"));

    QRegularExpressionMatch m = ulRe.match(line);
    if (m.hasMatch()) {
        res.matched = true;
        res.ordered = false;
        res.indent = leadingSpaces(m.captured(1));
        res.body = m.captured(2);
    } else {
        m = olRe.match(line);
        if (m.hasMatch()) {
            res.matched = true;
            res.ordered = true;
            res.startNumber = m.captured(2).toInt();
            res.indent = leadingSpaces(m.captured(1));
            res.body = m.captured(3);
        }
    }
    if (res.matched) {
        const QRegularExpressionMatch tm = taskRe.match(res.body);
        if (tm.hasMatch()) {
            res.isTask = true;
            res.checked = (tm.captured(1).toLower() == QLatin1String("x"));
            res.body = tm.captured(2);
        }
    }
    return res;
}

bool isHorizontalRule(const QString& trimmed)
{
    if (trimmed.size() < 3) {
        return false;
    }
    QChar marker;
    int count = 0;
    for (const QChar c : trimmed) {
        if (c == QLatin1Char(' ')) {
            continue;
        }
        if (c != QLatin1Char('-') && c != QLatin1Char('*') && c != QLatin1Char('_')) {
            return false;
        }
        if (marker.isNull()) {
            marker = c;
        } else if (c != marker) {
            return false;
        }
        ++count;
    }
    return count >= 3;
}

QStringList splitTableCells(const QString& line)
{
    QString t = line.trimmed();
    if (t.startsWith(QLatin1Char('|'))) {
        t.remove(0, 1);
    }
    if (t.endsWith(QLatin1Char('|')) && !t.endsWith(QStringLiteral("\\|"))) {
        t.chop(1);
    }
    QStringList cells;
    QString cur;
    for (int i = 0; i < t.size(); ++i) {
        if (t.at(i) == QLatin1Char('\\') && i + 1 < t.size() && t.at(i + 1) == QLatin1Char('|')) {
            cur.append(QLatin1Char('|'));
            ++i;
        } else if (t.at(i) == QLatin1Char('|')) {
            cells.push_back(cur.trimmed());
            cur.clear();
        } else {
            cur.append(t.at(i));
        }
    }
    cells.push_back(cur.trimmed());
    return cells;
}

bool parseTableSeparator(const QString& line, QStringList* alignments)
{
    if (!line.contains(QLatin1Char('|')) && !line.contains(QLatin1Char('-'))) {
        return false;
    }
    const QStringList rawCells = splitTableCells(line);
    if (rawCells.isEmpty()) {
        return false;
    }
    QStringList aligns;
    static const QRegularExpression sepCellRe(QStringLiteral("^:?-{1,}:?$"));
    for (const QString& cell : rawCells) {
        const QString c = cell.trimmed();
        if (!sepCellRe.match(c).hasMatch()) {
            return false;
        }
        const bool left = c.startsWith(QLatin1Char(':'));
        const bool right = c.endsWith(QLatin1Char(':'));
        if (left && right) {
            aligns.push_back(QStringLiteral("center"));
        } else if (right) {
            aligns.push_back(QStringLiteral("right"));
        } else {
            aligns.push_back(QStringLiteral("left"));
        }
    }
    if (alignments) {
        *alignments = aligns;
    }
    return true;
}

struct CalloutStyle {
    QString title;
    QString barColor;
};

CalloutStyle resolveCalloutStyle(const QString& rawType, const ThemeColors& colors)
{
    const QString key = rawType.trimmed().toLower();
    if (key == QLatin1String("tip") || key == QLatin1String("hint")) {
        return {QStringLiteral("提示"), QStringLiteral("#519d5c")};
    }
    if (key == QLatin1String("warning") || key == QLatin1String("caution")) {
        return {QStringLiteral("注意"), QStringLiteral("#e87d3e")};
    }
    if (key == QLatin1String("danger") || key == QLatin1String("error")) {
        return {QStringLiteral("警告"), QStringLiteral("#d14d41")};
    }
    if (key == QLatin1String("important")) {
        return {QStringLiteral("重点"), colors.accent.name()};
    }
    if (key == QLatin1String("quote")) {
        return {QStringLiteral("引用"), colors.muted.name()};
    }
    if (key == QLatin1String("example")) {
        return {QStringLiteral("示例"), colors.link.name()};
    }
    if (key == QLatin1String("info")) {
        return {QStringLiteral("信息"), QStringLiteral("#6c99bb")};
    }
    if (key == QLatin1String("note")) {
        return {QStringLiteral("笔记"), QStringLiteral("#6c99bb")};
    }
    return {rawType.trimmed(), QStringLiteral("#6c99bb")};
}

QString renderBlocksToHtml(const QStringList& lines,
                           int startLine,
                           const ThemeColors& colors,
                           const InlineStyle& st,
                           const RenderContext& ctx,
                           bool insideContainer)
{
    QString html;
    html.reserve(lines.size() * 96);

    const QString borderHex = colors.border.name();
    const QString titleHex = colors.titleColor().name();
    const QString codeBgHex = (colors.codeBg.isValid() ? colors.codeBg : colors.surface).name();
    const QString quoteBgHex = (colors.blockquoteBg.isValid() ? colors.blockquoteBg : colors.surface).name();
    const QString quoteBarHex = (colors.blockquoteBorder.isValid() ? colors.blockquoteBorder : colors.border).name();
    const QString thBgHex = (colors.tableHeaderBg.isValid() ? colors.tableHeaderBg : colors.surface).name();

    static const QRegularExpression headingRe(QStringLiteral("^(#{1,6})\\s+(.*)$"));
    static const QRegularExpression calloutRe(QStringLiteral("^\\[!([A-Za-z0-9_-]+)\\](?:[+-])?\\s*(.*)$"));
    static const QRegularExpression noteEmbedRe(QStringLiteral("^!\\[\\[([^\\]]+)\\]\\]$"));

    const int total = lines.size();
    int i = startLine;
    while (i < total) {
        const QString& line = lines.at(i);
        const QString trimmed = line.trimmed();

        if (trimmed.isEmpty()) {
            ++i;
            continue;
        }

        // 1. Fenced code block (``` or ~~~)
        if (trimmed.startsWith(QStringLiteral("```")) || trimmed.startsWith(QStringLiteral("~~~"))) {
            const QChar fenceChar = trimmed.at(0);
            int fenceLen = 0;
            while (fenceLen < trimmed.size() && trimmed.at(fenceLen) == fenceChar) {
                ++fenceLen;
            }
            if (fenceLen >= 3) {
                const QString lang = trimmed.mid(fenceLen).trimmed();
                QStringList codeLines;
                ++i;
                while (i < total) {
                    const QString curTrimmed = lines.at(i).trimmed();
                    int closeCount = 0;
                    while (closeCount < curTrimmed.size() && curTrimmed.at(closeCount) == fenceChar) {
                        ++closeCount;
                    }
                    if (closeCount >= fenceLen && closeCount == curTrimmed.size()) {
                        ++i;
                        break;
                    }
                    codeLines.push_back(lines.at(i));
                    ++i;
                }
                const QString rawCode = codeLines.join(QLatin1Char('\n'));
                if (lang.compare(QLatin1String("calendar-nav"), Qt::CaseInsensitive) == 0) {
                    continue;
                }
                if (lang.compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0) {
                    const QString svgImg = buildInlineSvgImageHtml(rawCode, ctx.maxImageWidth);
                    if (!svgImg.isEmpty()) {
                        html.append(QStringLiteral(
                            "<div style=\"margin-top:10px; margin-bottom:14px;\">%1</div>")
                                        .arg(svgImg));
                        continue;
                    }
                }
                const QString escapedCode = rawCode.toHtmlEscaped();
                html.append(QStringLiteral(
                    "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"11\" "
                    "style=\"background-color:%1; border:1px solid %2; margin-top:10px; margin-bottom:14px;\">"
                    "<tr><td>")
                                .arg(codeBgHex, borderHex));
                if (!lang.isEmpty()) {
                    html.append(QStringLiteral(
                        "<div style=\"font-family:%1; font-size:11px; color:%2; margin-bottom:5px;\">%3</div>")
                                    .arg(kMonoFontStack, st.mutedColor, lang.toHtmlEscaped()));
                }
                html.append(QStringLiteral(
                    "<pre style=\"margin:0; font-family:%1; font-size:13px; line-height:158%; color:%2;\">%3</pre>"
                    "</td></tr></table>")
                                .arg(kMonoFontStack, st.textColor, escapedCode));
                continue;
            }
        }

        // 2. Headings (# .. ######)
        const QRegularExpressionMatch hm = headingRe.match(trimmed);
        if (hm.hasMatch()) {
            const int level = hm.captured(1).size();
            const QString headingHtml = renderInlineMarkdown(hm.captured(2).trimmed(), st, ctx);
            int fontSize = 15;
            int mt = 14;
            int mb = 6;
            QString hColor = titleHex;
            switch (level) {
            case 1: fontSize = 27; mt = 4; mb = 15; break;
            case 2: fontSize = 22; mt = 24; mb = 10; break;
            case 3: fontSize = 19; mt = 20; mb = 9; break;
            case 4: fontSize = 16; mt = 16; mb = 7; break;
            case 5: fontSize = 15; mt = 12; mb = 5; break;
            default: fontSize = 14; mt = 10; mb = 4; hColor = st.mutedColor; break;
            }
            if (insideContainer && mt > 10) {
                mt = 8;
            }
            if (!insideContainer) {
                html.append(QStringLiteral("<a name=\"heading-line-%1\"></a>").arg(i));
            }
            html.append(QStringLiteral(
                "<p style=\"font-size:%1px; font-weight:700; color:%2; line-height:136%; "
                "margin-top:%3px; margin-bottom:%4px;\">%5</p>")
                            .arg(fontSize)
                            .arg(hColor)
                            .arg(mt)
                            .arg(mb)
                            .arg(headingHtml));
            ++i;
            continue;
        }

        // 3. Horizontal rule (--- / *** / ___)
        if (isHorizontalRule(trimmed)) {
            html.append(QStringLiteral(
                "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" "
                "style=\"margin-top:20px; margin-bottom:20px;\">"
                "<tr><td height=\"1\" style=\"background-color:%1; font-size:1px; line-height:1px;\"></td></tr>"
                "</table>")
                            .arg(borderHex));
            ++i;
            continue;
        }

        // 4. Blockquotes & Obsidian Callouts (> ...)
        if (trimmed.startsWith(QLatin1Char('>'))) {
            QStringList quoteLines;
            while (i < total) {
                const QString qTrim = lines.at(i).trimmed();
                if (qTrim.isEmpty()) {
                    break;
                }
                if (!qTrim.startsWith(QLatin1Char('>'))) {
                    break;
                }
                QString stripped = qTrim.mid(1);
                if (stripped.startsWith(QLatin1Char(' '))) {
                    stripped.remove(0, 1);
                }
                quoteLines.push_back(stripped);
                ++i;
            }

            QString barHex = quoteBarHex;
            QString calloutHeaderHtml;
            if (!quoteLines.isEmpty()) {
                const QRegularExpressionMatch cm = calloutRe.match(quoteLines.first().trimmed());
                if (cm.hasMatch()) {
                    const CalloutStyle cs = resolveCalloutStyle(cm.captured(1), colors);
                    barHex = cs.barColor;
                    const QString extra = cm.captured(2).trimmed();
                    const QString headerTitle = extra.isEmpty()
                        ? cs.title.toHtmlEscaped()
                        : QStringLiteral("%1: %2").arg(cs.title.toHtmlEscaped(),
                                                       renderInlineMarkdown(extra, st, ctx));
                    calloutHeaderHtml = QStringLiteral(
                        "<p style=\"margin-top:0; margin-bottom:6px; font-weight:700; color:%1;\">%2</p>")
                                            .arg(barHex, headerTitle);
                    quoteLines.removeFirst();
                }
            }

            const QString innerHtml = renderBlocksToHtml(quoteLines, 0, colors, st, ctx, true);
            html.append(QStringLiteral(
                "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" "
                "style=\"margin-top:10px; margin-bottom:14px;\">"
                "<tr>"
                "<td width=\"4\" style=\"background-color:%1;\"></td>"
                "<td style=\"background-color:%2; padding:10px 14px; color:%3;\">%4%5</td>"
                "</tr></table>")
                            .arg(barHex, quoteBgHex, st.textColor, calloutHeaderHtml, innerHtml));
            continue;
        }

        // 5. GFM Pipe Table
        if (i + 1 < total && line.contains(QLatin1Char('|'))) {
            QStringList alignments;
            if (parseTableSeparator(lines.at(i + 1), &alignments)) {
                const QStringList headers = splitTableCells(line);
                QVector<QStringList> rows;
                i += 2;
                while (i < total) {
                    const QString rTrim = lines.at(i).trimmed();
                    if (rTrim.isEmpty() || !rTrim.contains(QLatin1Char('|'))) {
                        break;
                    }
                    rows.push_back(splitTableCells(lines.at(i)));
                    ++i;
                }

                html.append(QStringLiteral(
                    "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"7\" "
                    "style=\"border-collapse:collapse; border:1px solid %1; "
                    "margin-top:12px; margin-bottom:14px;\"><tr>")
                                .arg(borderHex));
                const int colCount = qMax(headers.size(), alignments.size());
                for (int c = 0; c < colCount; ++c) {
                    const QString align = c < alignments.size() ? alignments.at(c) : QStringLiteral("left");
                    const QString cellText = c < headers.size() ? headers.at(c) : QString();
                    html.append(QStringLiteral(
                        "<th align=\"%1\" style=\"background-color:%2; color:%3; font-weight:700; "
                        "border:1px solid %4; line-height:155%;\">%5</th>")
                                    .arg(align, thBgHex, titleHex, borderHex,
                                         renderInlineMarkdown(cellText, st, ctx)));
                }
                html.append(QStringLiteral("</tr>"));

                for (const QStringList& row : rows) {
                    html.append(QStringLiteral("<tr>"));
                    for (int c = 0; c < colCount; ++c) {
                        const QString align = c < alignments.size() ? alignments.at(c) : QStringLiteral("left");
                        const QString cellText = c < row.size() ? row.at(c) : QString();
                        html.append(QStringLiteral(
                            "<td align=\"%1\" style=\"border:1px solid %2; line-height:160%; color:%3;\">%4</td>")
                                        .arg(align, borderHex, st.textColor,
                                             renderInlineMarkdown(cellText, st, ctx)));
                    }
                    html.append(QStringLiteral("</tr>"));
                }
                html.append(QStringLiteral("</table>"));
                continue;
            }
        }

        // 6. Nested Ordered & Unordered Lists (+ Task Checkboxes)
        const ListMatch firstList = matchListLine(line);
        if (firstList.matched) {
            struct ListFrame {
                int indent = 0;
                bool ordered = false;
                bool liOpen = false;
            };
            QVector<ListFrame> stack;

            auto openListTag = [&](const ListMatch& lm) {
                if (lm.ordered) {
                    html.append(QStringLiteral(
                        "<ol start=\"%1\" style=\"margin-top:4px; margin-bottom:8px;\">")
                                    .arg(lm.startNumber));
                } else {
                    html.append(QStringLiteral(
                        "<ul style=\"margin-top:4px; margin-bottom:8px;\">"));
                }
                stack.push_back(ListFrame{lm.indent, lm.ordered, false});
            };

            auto closeTopList = [&]() {
                if (stack.isEmpty()) {
                    return;
                }
                if (stack.last().liOpen) {
                    html.append(QStringLiteral("</li>"));
                    stack.last().liOpen = false;
                }
                html.append(stack.last().ordered ? QStringLiteral("</ol>") : QStringLiteral("</ul>"));
                stack.removeLast();
            };

            openListTag(firstList);
            while (i < total) {
                const QString& cur = lines.at(i);
                const QString curTrim = cur.trimmed();
                if (curTrim.isEmpty()) {
                    // Continue list only if next non-empty line is another list item
                    int peek = i + 1;
                    while (peek < total && lines.at(peek).trimmed().isEmpty()) {
                        ++peek;
                    }
                    if (peek < total && matchListLine(lines.at(peek)).matched) {
                        i = peek;
                        continue;
                    }
                    break;
                }
                const ListMatch lm = matchListLine(cur);
                if (!lm.matched) {
                    // Soft-wrapped continuation line inside current list item
                    if (!curTrim.startsWith(QLatin1Char('#'))
                        && !curTrim.startsWith(QLatin1Char('>'))
                        && !isHorizontalRule(curTrim)
                        && !curTrim.startsWith(QStringLiteral("```"))
                        && !stack.isEmpty() && stack.last().liOpen) {
                        html.append(QLatin1Char(' ') + renderInlineMarkdown(curTrim, st, ctx));
                        ++i;
                        continue;
                    }
                    break;
                }

                while (stack.size() > 1 && lm.indent < stack.last().indent) {
                    closeTopList();
                }

                if (lm.indent > stack.last().indent) {
                    // Keep parent <li> open around nested sublist for proper Qt HTML indentation
                    if (!stack.last().liOpen) {
                        html.append(QStringLiteral("<li style=\"line-height:172%;\">"));
                        stack.last().liOpen = true;
                    }
                    openListTag(lm);
                } else {
                    if (stack.last().liOpen) {
                        html.append(QStringLiteral("</li>"));
                        stack.last().liOpen = false;
                    }
                    if (lm.ordered != stack.last().ordered) {
                        closeTopList();
                        openListTag(lm);
                    }
                }

                QString itemContent;
                if (lm.isTask) {
                    if (!insideContainer) {
                        if (lm.checked) {
                            itemContent = QStringLiteral(
                                "<a href=\"task://line/%1\" style=\"color:%2; text-decoration:none; font-weight:700;\">☑</a>&nbsp;"
                                "<span style=\"color:%3; text-decoration:line-through;\">%4</span>")
                                              .arg(i)
                                              .arg(colors.accent.name(), st.mutedColor,
                                                   renderInlineMarkdown(lm.body, st, ctx));
                        } else {
                            itemContent = QStringLiteral(
                                "<a href=\"task://line/%1\" style=\"color:%2; text-decoration:none;\">☐</a>&nbsp;%3")
                                              .arg(i)
                                              .arg(st.mutedColor, renderInlineMarkdown(lm.body, st, ctx));
                        }
                    } else if (lm.checked) {
                        itemContent = QStringLiteral(
                            "<span style=\"color:%1; font-weight:700;\">☑</span>&nbsp;"
                            "<span style=\"color:%2; text-decoration:line-through;\">%3</span>")
                                          .arg(colors.accent.name(), st.mutedColor,
                                               renderInlineMarkdown(lm.body, st, ctx));
                    } else {
                        itemContent = QStringLiteral(
                            "<span style=\"color:%1;\">☐</span>&nbsp;%2")
                                          .arg(st.mutedColor, renderInlineMarkdown(lm.body, st, ctx));
                    }
                } else {
                    itemContent = renderInlineMarkdown(lm.body, st, ctx);
                }

                const int topMb = stack.size() == 1 ? 6 : 3;
                html.append(QStringLiteral(
                    "<li style=\"line-height:172%; margin-top:3px; margin-bottom:%1px;\">%2")
                                .arg(topMb)
                                .arg(itemContent));
                stack.last().liOpen = true;
                ++i;
            }

            while (!stack.isEmpty()) {
                closeTopList();
            }
            continue;
        }

        // 7. Standalone note embed transclusion ![[Note]] or ![[Note#Heading]]
        if (ctx.embedDepth < 1) {
            const QRegularExpressionMatch nem = noteEmbedRe.match(trimmed);
            if (nem.hasMatch()) {
                const QString embedHtml = renderNoteEmbedHtml(nem.captured(1), colors, st, ctx);
                if (!embedHtml.isEmpty()) {
                    html.append(embedHtml);
                    ++i;
                    continue;
                }
            }
        }

        // 7b. Standalone inline <svg>...</svg> block (single-line or multi-line)
        static const QRegularExpression blockSvgStartRe(
            QStringLiteral("^(?:<\\?xml\\b[^\\n]*|<svg(?=\\s|>|/))"),
            QRegularExpression::CaseInsensitiveOption);
        if (blockSvgStartRe.match(trimmed).hasMatch()) {
            const bool isXmlFollowedBySvg = !trimmed.startsWith(QLatin1String("<svg"), Qt::CaseInsensitive)
                && (trimmed.contains(QLatin1String("<svg"), Qt::CaseInsensitive)
                    || (i + 1 < total && lines.at(i + 1).trimmed().startsWith(QLatin1String("<svg"), Qt::CaseInsensitive)));
            if (trimmed.startsWith(QLatin1String("<svg"), Qt::CaseInsensitive) || isXmlFollowedBySvg) {
                int j = i;
                QStringList svgLines;
                int depth = 0;
                bool sawOpen = false;
                while (j < total && svgLines.size() < 2000) {
                    const QString& cur = lines.at(j);
                    svgLines.push_back(cur);
                    if (cur.contains(QLatin1String("<svg"), Qt::CaseInsensitive)) {
                        sawOpen = true;
                    }
                    depth += countSvgTagDelta(cur);
                    ++j;
                    if (sawOpen && depth <= 0 && cur.contains(QLatin1String("</svg>"), Qt::CaseInsensitive)) {
                        break;
                    }
                }
                const QString svgImg = buildInlineSvgImageHtml(svgLines.join(QLatin1Char('\n')), ctx.maxImageWidth);
                if (!svgImg.isEmpty()) {
                    html.append(QStringLiteral(
                        "<div style=\"margin-top:10px; margin-bottom:14px;\">%1</div>")
                                    .arg(svgImg));
                    i = j;
                    continue;
                }
            }
        }

        // 8. Standard paragraph (merge consecutive plain lines until blank or block boundary)
        QStringList paraParts;
        while (i < total) {
            const QString& cur = lines.at(i);
            const QString curTrim = cur.trimmed();
            if (!paraParts.isEmpty()
                && (curTrim.isEmpty() || headingRe.match(curTrim).hasMatch()
                    || isHorizontalRule(curTrim) || curTrim.startsWith(QLatin1Char('>'))
                    || curTrim.startsWith(QStringLiteral("```")) || curTrim.startsWith(QStringLiteral("~~~"))
                    || curTrim.startsWith(QLatin1String("<svg"), Qt::CaseInsensitive)
                    || (ctx.embedDepth < 1 && noteEmbedRe.match(curTrim).hasMatch())
                    || matchListLine(cur).matched
                    || (i + 1 < total && cur.contains(QLatin1Char('|'))
                        && parseTableSeparator(lines.at(i + 1), nullptr)))) {
                break;
            }
            paraParts.push_back(curTrim);
            ++i;
        }
        const QString joined = paraParts.join(QLatin1Char(' '));
        const int mb = insideContainer ? 6 : 11;
        html.append(QStringLiteral(
            "<p style=\"line-height:172%; margin-top:5px; margin-bottom:%1px;\">%2</p>")
                        .arg(mb)
                        .arg(renderInlineMarkdown(joined, st, ctx)));
    }

    return html;
}

QSet<QString>& loadedThemeCssPaths()
{
    static QSet<QString> paths;
    return paths;
}

QString resolveThemeCssPath(const QString& vaultRoot)
{
    if (vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    const QDir obsDir(QDir(vaultRoot).filePath(QStringLiteral(".obsidian")));
    if (!obsDir.exists()) {
        return {};
    }

    QString themeName;
    const QString appearancePath = obsDir.filePath(QStringLiteral("appearance.json"));
    QFile appFile(appearancePath);
    if (appFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(appFile.readAll());
        if (doc.isObject()) {
            themeName = doc.object().value(QStringLiteral("cssTheme")).toString().trimmed();
        }
    }

    if (!themeName.isEmpty()) {
        const QString candidate = obsDir.filePath(
            QStringLiteral("themes/%1/theme.css").arg(themeName));
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }

    const QString typewriterFallback = obsDir.filePath(QStringLiteral("themes/Typewriter/theme.css"));
    if (QFileInfo::exists(typewriterFallback)) {
        return typewriterFallback;
    }
    return {};
}

} // namespace

QString renderMarkdownToHtml(const QString& markdown,
                             const QString& noteTitle,
                             const ThemeColors& colors,
                             const QString& vaultRoot,
                             const QString& noteRelPath,
                             int maxImageWidth)
{
    RenderContext ctx;
    ctx.vaultRoot = vaultRoot;
    ctx.noteRelPath = noteRelPath;
    ctx.maxImageWidth = qMax(180, maxImageWidth);
    QString normalized = markdown;
    if (normalized.startsWith(QChar(0xFEFF))) {
        normalized.remove(0, 1);
    }
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QStringList lines = normalized.split(QLatin1Char('\n'));
    const ParsedFrontmatter fm = parseYamlFrontmatter(lines);
    const InlineStyle st = makeInlineStyle(colors);

    bool bodyStartsWithH1 = false;
    if (fm.bodyStartLine < lines.size()) {
        for (int k = fm.bodyStartLine; k < lines.size(); ++k) {
            const QString t = lines.at(k).trimmed();
            if (t.isEmpty()) {
                continue;
            }
            bodyStartsWithH1 = t.startsWith(QStringLiteral("# "));
            break;
        }
    }

    QString bodyHtml;
    const QString cleanTitle = noteTitle.trimmed();
    if (!cleanTitle.isEmpty() && !bodyStartsWithH1) {
        bodyHtml.append(QStringLiteral(
            "<p style=\"font-size:27px; font-weight:700; color:%1; line-height:135%; "
            "margin-top:2px; margin-bottom:14px;\">%2</p>")
                            .arg(st.strongColor, cleanTitle.toHtmlEscaped()));
    }

    // Subtle Obsidian-style properties bar when frontmatter carries metadata
    if (!fm.tags.isEmpty() || !fm.aliases.isEmpty() || !fm.fields.isEmpty()) {
        QStringList chips;
        for (const QString& tag : fm.tags) {
            const QString cleanTag = tag.startsWith(QLatin1Char('#')) ? tag.mid(1) : tag;
            chips.push_back(QStringLiteral(
                "<span style=\"background-color:%1; color:%2; font-size:12px;\">&nbsp;#%3&nbsp;</span>")
                                .arg(st.tagBg, st.tagText, cleanTag.toHtmlEscaped()));
        }
        for (const QString& alias : fm.aliases) {
            chips.push_back(QStringLiteral(
                "<span style=\"background-color:%1; color:%2; font-size:12px;\">&nbsp;%3&nbsp;</span>")
                                .arg(st.codeBg, st.mutedColor, alias.toHtmlEscaped()));
        }
        for (const auto& pair : fm.fields) {
            chips.push_back(QStringLiteral(
                "<span style=\"color:%1; font-size:12px;\">%2: </span>"
                "<span style=\"background-color:%3; color:%4; font-size:12px;\">&nbsp;%5&nbsp;</span>")
                                .arg(st.mutedColor, pair.first.toHtmlEscaped(),
                                     st.codeBg, st.textColor, pair.second.toHtmlEscaped()));
        }
        if (!chips.isEmpty()) {
            bodyHtml.append(QStringLiteral(
                "<p style=\"margin-top:0; margin-bottom:14px; line-height:170%;\">%1</p>")
                                .arg(chips.join(QStringLiteral("&nbsp;&nbsp;"))));
        }
    }

    bodyHtml.append(renderBlocksToHtml(lines, fm.bodyStartLine, colors, st, ctx, false));

    const QString proseFont = colors.proseFont.trimmed().isEmpty()
        ? kProseFontStack
        : colors.proseFont.trimmed() + QStringLiteral(", ") + kProseFontStack;
    const QString monoFont = colors.monoFont.trimmed().isEmpty()
        ? kMonoFontStack
        : colors.monoFont.trimmed() + QStringLiteral(", ") + kMonoFontStack;
    Q_UNUSED(monoFont);

    return QStringLiteral(
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<style>"
        "body { font-family: %1; font-size: 15px; color: %2; line-height: 172%; }"
        "a { color: %3; text-decoration: underline; }"
        "ul, ol { margin-top: 4px; margin-bottom: 8px; }"
        "</style></head>"
        "<body>%4</body></html>")
        .arg(proseFont, st.textColor, st.linkColor, bodyHtml);
}

void loadObsidianThemeFonts(const QString& vaultRoot)
{
    const QString cssPath = resolveThemeCssPath(vaultRoot);
    if (cssPath.isEmpty()) {
        return;
    }
    const QString canonical = QFileInfo(cssPath).canonicalFilePath();
    if (canonical.isEmpty() || loadedThemeCssPaths().contains(canonical)) {
        return;
    }
    loadedThemeCssPaths().insert(canonical);

    QFile f(canonical);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QByteArray rawCss = f.readAll();
    const QByteArray marker("base64,");
    int pos = 0;
    int loaded = 0;
    while (loaded < 12) {
        const int idx = rawCss.indexOf(marker, pos);
        if (idx < 0) {
            break;
        }
        const int dataStart = idx + marker.size();
        const int quoteEnd = rawCss.indexOf('"', dataStart);
        const int parenEnd = rawCss.indexOf(')', dataStart);
        int dataEnd = -1;
        if (quoteEnd >= 0 && parenEnd >= 0) {
            dataEnd = qMin(quoteEnd, parenEnd);
        } else {
            dataEnd = qMax(quoteEnd, parenEnd);
        }
        if (dataEnd <= dataStart) {
            break;
        }

        // Only register TrueType / OpenType blobs supported by QFontDatabase
        const int prefixStart = qMax(0, idx - 64);
        const QByteArray header = rawCss.mid(prefixStart, idx - prefixStart).toLower();
        if (header.contains("ttf") || header.contains("truetype")
            || header.contains("otf") || header.contains("opentype")) {
            const QByteArray fontBytes = QByteArray::fromBase64(rawCss.mid(dataStart, dataEnd - dataStart));
            if (!fontBytes.isEmpty()) {
                QFontDatabase::addApplicationFontFromData(fontBytes);
                ++loaded;
            }
        }
        pos = dataEnd + 1;
    }
}

void invalidateVaultRenderCache(const QString& vaultRoot)
{
    if (vaultRoot.trimmed().isEmpty()) {
        vaultIndexCache().clear();
        attachmentFolderCache().clear();
        imageSizeCache().clear();
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
        WebNoteEditor::invalidateVaultAssetCache();
#endif
        return;
    }
    const QString canonical = QFileInfo(vaultRoot).canonicalFilePath();
    const QString key = canonical.isEmpty() ? vaultRoot : canonical;
    vaultIndexCache().remove(key);
    attachmentFolderCache().remove(key);
    if (key != vaultRoot) {
        vaultIndexCache().remove(vaultRoot);
        attachmentFolderCache().remove(vaultRoot);
    }
    auto& imgSizes = imageSizeCache();
    const QString prefix = key + QLatin1Char('/');
    for (auto it = imgSizes.begin(); it != imgSizes.end();) {
        if (it.key().startsWith(prefix)) {
            it = imgSizes.erase(it);
        } else {
            ++it;
        }
    }
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    WebNoteEditor::invalidateVaultAssetCache(vaultRoot);
#endif
}

QString resolveVaultAssetFile(const QString& rawTarget,
                              const QString& vaultRoot,
                              const QString& noteRelPath)
{
    return resolveVaultAssetPath(rawTarget, vaultRoot, noteRelPath);
}

} // namespace miniobsidian
