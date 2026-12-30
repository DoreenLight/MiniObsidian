#include "ui/ThemeManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QtMath>
#include <cmath>

namespace miniobsidian {

namespace {

ThemeColors makePalette(const QString& id,
                        const QString& displayName,
                        const QString& familyId,
                        bool dark,
                        const QColor& ribbonBg,
                        const QColor& panelBg,
                        const QColor& editorBg,
                        const QColor& surface,
                        const QColor& border,
                        const QColor& text,
                        const QColor& muted,
                        const QColor& accent,
                        const QColor& link,
                        const QColor& codeBg,
                        const QColor& codeText,
                        const QColor& highlightBg,
                        const QColor& blockquoteBg = {},
                        const QColor& selection = {})
{
    ThemeColors c;
    c.id = id;
    c.displayName = displayName;
    c.familyId = familyId;
    c.sourceTag = QStringLiteral("内置");
    c.dark = dark;
    c.ribbonBg = ribbonBg;
    c.panelBg = panelBg;
    c.editorBg = editorBg;
    c.canvasBg = editorBg;
    c.surface = surface;
    c.border = border;
    c.text = text;
    c.muted = muted;
    c.accent = accent;
    c.accentSoft = link.lighter(dark ? 115 : 108);
    c.link = link;
    c.danglingLink = QColor(link.red(), link.green(), link.blue(), 170).darker(dark ? 115 : 100);
    if (!c.danglingLink.isValid() || c.danglingLink == link) {
        c.danglingLink = muted;
    }
    c.danglingNode = muted;
    c.edge = dark ? border.lighter(125) : border.darker(108);
    c.selection = selection.isValid()
        ? selection
        : (dark ? accent.darker(220) : link.lighter(165));
    c.scrollHandle = dark ? border.lighter(125) : border.darker(110);
    c.codeBg = codeBg;
    c.codeText = codeText;
    c.highlightBg = highlightBg;
    c.blockquoteBg = blockquoteBg.isValid() ? blockquoteBg : surface;
    c.blockquoteBorder = accent;
    c.tableHeaderBg = surface;
    return c;
}

QColor blendColors(const QColor& a, const QColor& b, qreal t)
{
    const qreal clamped = qBound<qreal>(0.0, t, 1.0);
    return QColor::fromRgbF(a.redF() * (1.0 - clamped) + b.redF() * clamped,
                            a.greenF() * (1.0 - clamped) + b.greenF() * clamped,
                            a.blueF() * (1.0 - clamped) + b.blueF() * clamped);
}

QString evaluateSimpleCalcTokens(QString val)
{
    static const QRegularExpression calcRe(
        QStringLiteral("calc\\(\\s*([0-9.+-]+)(%?)\\s*([+-])\\s*([0-9.+-]+)(%?)\\s*\\)"));
    int guard = 0;
    while (guard++ < 8) {
        const QRegularExpressionMatch m = calcRe.match(val);
        if (!m.hasMatch()) {
            break;
        }
        const double lhs = m.captured(1).toDouble();
        const QString lhsUnit = m.captured(2);
        const QString op = m.captured(3);
        const double rhs = m.captured(4).toDouble();
        const QString rhsUnit = m.captured(5);
        const double res = (op == QLatin1String("-")) ? (lhs - rhs) : (lhs + rhs);
        const QString unit = !lhsUnit.isEmpty() ? lhsUnit : rhsUnit;
        val.replace(m.capturedStart(0), m.capturedLength(0),
                    QString::number(res, 'f', 2) + unit);
    }
    return val;
}

QColor parseColorToken(const QString& raw,
                       const QHash<QString, QString>& vars,
                       int depth = 0)
{
    if (depth > 8) {
        return {};
    }
    QString val = raw.trimmed();
    if (val.isEmpty()) {
        return {};
    }

    // Resolve var(--name[, fallback]) recursively (including nested calc/hsl args)
    static const QRegularExpression varRe(
        QStringLiteral("var\\(\\s*(--[A-Za-z0-9_-]+)\\s*(?:,\\s*([^\\)]+))?\\)"));
    int guard = 0;
    while (val.contains(QStringLiteral("var(")) && guard++ < 16) {
        const QRegularExpressionMatch m = varRe.match(val);
        if (!m.hasMatch()) {
            break;
        }
        const QString varName = m.captured(1);
        QString replacement = vars.value(varName).trimmed();
        if (replacement.isEmpty()) {
            replacement = m.captured(2).trimmed();
        }
        if (replacement.isEmpty()) {
            break;
        }
        val.replace(m.capturedStart(0), m.capturedLength(0), replacement);
    }

    if (val.contains(QStringLiteral("calc("))) {
        val = evaluateSimpleCalcTokens(val);
    }

    if (val.startsWith(QLatin1Char('#'))) {
        const QColor c(val);
        if (c.isValid()) {
            return c;
        }
    }

    static const QRegularExpression rgbRe(
        QStringLiteral("^rgba?\\(\\s*([0-9.]+)\\s*[,\\s]\\s*([0-9.]+)\\s*[,\\s]\\s*([0-9.]+)"));
    const QRegularExpressionMatch rgbM = rgbRe.match(val);
    if (rgbM.hasMatch()) {
        return QColor(qBound(0, qRound(rgbM.captured(1).toDouble()), 255),
                      qBound(0, qRound(rgbM.captured(2).toDouble()), 255),
                      qBound(0, qRound(rgbM.captured(3).toDouble()), 255));
    }

    static const QRegularExpression hslRe(
        QStringLiteral("^hsla?\\(\\s*([0-9.+-]+)(?:deg)?\\s*(?:,|\\s)\\s*([0-9.+-]+)%\\s*(?:,|\\s)\\s*([0-9.+-]+)%"));
    const QRegularExpressionMatch hslM = hslRe.match(val);
    if (hslM.hasMatch()) {
        double h = std::fmod(hslM.captured(1).toDouble(), 360.0);
        if (h < 0.0) {
            h += 360.0;
        }
        const double s = qBound(0.0, hslM.captured(2).toDouble() / 100.0, 1.0);
        const double l = qBound(0.0, hslM.captured(3).toDouble() / 100.0, 1.0);
        return QColor::fromHslF(h / 360.0, s, l);
    }

    // Bare "r, g, b" variable values (common in Obsidian --accent-rgb)
    static const QRegularExpression bareRgbRe(
        QStringLiteral("^([0-9]{1,3})\\s*,\\s*([0-9]{1,3})\\s*,\\s*([0-9]{1,3})$"));
    const QRegularExpressionMatch bareM = bareRgbRe.match(val);
    if (bareM.hasMatch()) {
        return QColor(qBound(0, bareM.captured(1).toInt(), 255),
                      qBound(0, bareM.captured(2).toInt(), 255),
                      qBound(0, bareM.captured(3).toInt(), 255));
    }

    const QColor named(val);
    return named;
}

QHash<QString, QString> extractCssVariablesForSelector(const QString& css,
                                                       const QString& selectorRegex)
{
    QHash<QString, QString> vars;
    const QRegularExpression blockRe(
        QStringLiteral("(?:^|[\\r\\n\\s\\}])(?:%1)\\s*\\{([^\\}]*)\\}").arg(selectorRegex));
    const QRegularExpression declRe(QStringLiteral("(--[A-Za-z0-9_-]+)\\s*:\\s*([^;\\}]+);?"));

    auto it = blockRe.globalMatch(css);
    while (it.hasNext()) {
        const QRegularExpressionMatch bm = it.next();
        const QString body = bm.captured(1);
        auto dit = declRe.globalMatch(body);
        while (dit.hasNext()) {
            const QRegularExpressionMatch dm = dit.next();
            vars.insert(dm.captured(1).trimmed(), dm.captured(2).trimmed());
        }
    }
    return vars;
}

QColor resolveAnyColor(const QHash<QString, QString>& vars,
                       const QStringList& keys,
                       const QColor& fallback)
{
    for (const QString& k : keys) {
        if (vars.contains(k)) {
            const QColor c = parseColorToken(vars.value(k), vars);
            if (c.isValid()) {
                return c;
            }
        }
    }
    return fallback;
}

ThemeColors buildImportedVariant(const QHash<QString, QString>& vars,
                                 const QString& baseName,
                                 const QString& familyId,
                                 bool dark)
{
    const ThemeColors base = dark ? ThemeColors::darkTheme() : ThemeColors::lightTheme();
    const QColor bgPrimary = resolveAnyColor(
        vars,
        {QStringLiteral("--background-primary"), QStringLiteral("--color-base-00"),
         QStringLiteral("--bg1"), QStringLiteral("--background")},
        base.editorBg);
    const QColor bgSecondary = resolveAnyColor(
        vars,
        {QStringLiteral("--background-secondary"), QStringLiteral("--color-base-20"),
         QStringLiteral("--bg2")},
        blendColors(bgPrimary, dark ? Qt::black : QColor(0xdc, 0xd4, 0xc2), 0.14));
    const QColor bgSurface = resolveAnyColor(
        vars,
        {QStringLiteral("--background-primary-alt"), QStringLiteral("--color-base-10"),
         QStringLiteral("--background-secondary-alt")},
        blendColors(bgPrimary, bgSecondary, 0.45));
    const QColor textNormal = resolveAnyColor(
        vars,
        {QStringLiteral("--text-normal"), QStringLiteral("--color-base-100")},
        base.text);
    const QColor textMuted = resolveAnyColor(
        vars,
        {QStringLiteral("--text-muted"), QStringLiteral("--color-base-60")},
        blendColors(textNormal, bgPrimary, 0.45));
    const QColor border = resolveAnyColor(
        vars,
        {QStringLiteral("--background-modifier-border"), QStringLiteral("--color-base-30")},
        blendColors(bgSecondary, textNormal, 0.18));
    const QColor accent = resolveAnyColor(
        vars,
        {QStringLiteral("--interactive-accent"), QStringLiteral("--color-accent"),
         QStringLiteral("--text-accent")},
        base.accent);
    const QColor link = resolveAnyColor(
        vars,
        {QStringLiteral("--link-color"), QStringLiteral("--text-accent"),
         QStringLiteral("--color-accent")},
        accent);
    const QColor codeBg = resolveAnyColor(
        vars,
        {QStringLiteral("--code-background"), QStringLiteral("--background-primary-alt")},
        blendColors(bgPrimary, bgSecondary, 0.72));
    const QColor codeText = resolveAnyColor(
        vars,
        {QStringLiteral("--code-normal")},
        blendColors(accent, textNormal, 0.35));
    const QColor hlBg = resolveAnyColor(
        vars,
        {QStringLiteral("--text-highlight-bg")},
        base.highlightBg);

    ThemeColors c = makePalette(
        QStringLiteral("%1-%2").arg(familyId, dark ? QStringLiteral("dark") : QStringLiteral("light")),
        QStringLiteral("%1 %2").arg(baseName, dark ? QStringLiteral("深色") : QStringLiteral("浅色")),
        familyId,
        dark,
        blendColors(bgSecondary, border, 0.25),
        bgSecondary,
        bgPrimary,
        bgSurface,
        border,
        textNormal,
        textMuted,
        accent,
        link,
        codeBg,
        codeText,
        hlBg);
    c.sourceTag = QStringLiteral("Obsidian");
    return c;
}

} // namespace

ThemeManager& ThemeManager::instance()
{
    static ThemeManager manager;
    return manager;
}

ThemeManager::ThemeManager()
{
    ensureBundledFontsLoaded();
    registerBuiltinThemes();
}

void ThemeManager::ensureBundledFontsLoaded()
{
    if (m_fontsLoaded) {
        return;
    }
    m_fontsLoaded = true;
    const QStringList resPaths = {
        QStringLiteral(":/fonts/iAWriterQuattroS-Regular.ttf"),
        QStringLiteral(":/fonts/iAWriterQuattroS-Bold.ttf"),
        QStringLiteral(":/fonts/iAWriterQuattroS-Italic.ttf"),
        QStringLiteral(":/fonts/iAWriterQuattroS-BoldItalic.ttf"),
    };
    for (const QString& p : resPaths) {
        QFontDatabase::addApplicationFont(p);
    }
}

void ThemeManager::registerBuiltinThemes()
{
    registerTheme(ThemeColors::lightTheme());
    registerTheme(ThemeColors::darkTheme());

    struct BuiltinThemeSpec {
        const char* id;
        const char* name;
        const char* family;
        bool dark;
        QRgb ribbon, panel, editor, surface, border, text, muted, accent, link, codeBg, codeText, hl;
    };
    static constexpr BuiltinThemeSpec kSpecs[] = {
        {"anuppuccin-latte", "AnuPpuccin Latte 浅色", "anuppuccin", false, 0xdce0e8, 0xe6e9ef, 0xeff1f5, 0xf5f7fa, 0xccd0da, 0x4c4f69, 0x6c6f85, 0x8839ef, 0x1e66f5, 0xe6e9ef, 0xfe640b, 0xf9e2af},
        {"anuppuccin-mocha", "AnuPpuccin Mocha 深色", "anuppuccin", true,  0x11111b, 0x181825, 0x1e1e2e, 0x313244, 0x45475a, 0xcdd6f4, 0xa6adc8, 0xcba6f7, 0x89b4fa, 0x181825, 0x94e2d5, 0x4f4533},
        {"nord-light",       "Obsidian Nord 浅色",    "nord",       false, 0xd8dee9, 0xe5e9f0, 0xeceff4, 0xf5f7fa, 0xd0d7e3, 0x2e3440, 0x4c566a, 0x5e81ac, 0x5e81ac, 0xe5e9f0, 0x434c5e, 0xebcb8b},
        {"nord-dark",        "Obsidian Nord 深色",    "nord",       true,  0x242933, 0x272c36, 0x2e3440, 0x3b4252, 0x434c5e, 0xd8dee9, 0x8892a4, 0x88c0d0, 0x81a1c1, 0x242933, 0x8fbcbb, 0x574c31},
        {"solarized-light",  "Solarized 浅色",        "solarized",  false, 0xe6dfc8, 0xeee8d5, 0xfdf6e3, 0xf5efdc, 0xd8d0ba, 0x586e75, 0x839496, 0x268bd2, 0x2aa198, 0xeee8d5, 0xcb4b16, 0xeedd99},
        {"solarized-dark",   "Solarized 深色",        "solarized",  true,  0x00232c, 0x073642, 0x002b36, 0x093e4c, 0x144d5c, 0x93a1a1, 0x657b83, 0x2aa198, 0x268bd2, 0x073642, 0x2aa198, 0x4f4621},
        {"minimal-light",    "Minimal 浅色",          "minimal",    false, 0xefefef, 0xf5f5f5, 0xffffff, 0xf8f8f8, 0xe6e6e6, 0x222222, 0x707070, 0x527182, 0x527182, 0xf3f3f3, 0x3a627a, 0xf8e99b},
        {"minimal-dark",     "Minimal 深色",          "minimal",    true,  0x161616, 0x191919, 0x202020, 0x282828, 0x343434, 0xdadada, 0x888888, 0x7298ab, 0x7ea8be, 0x181818, 0x88b2c7, 0x544826},
        {"blue-topaz-light", "Blue Topaz 浅色",       "blue-topaz", false, 0xebf0f5, 0xf5f7fa, 0xffffff, 0xf6f9fc, 0xdce4ed, 0x0e0e0e, 0x6e7781, 0x3f85d4, 0x2b6fbe, 0xeef3f8, 0x2b6fbe, 0xfff0a6},
        {"blue-topaz-dark",  "Blue Topaz 深色",       "blue-topaz", true,  0x111318, 0x151820, 0x20222a, 0x292d38, 0x3c4252, 0xc5ccd9, 0x848d9c, 0x5fa2eb, 0x74b3f4, 0x171a22, 0x74b3f4, 0x4d421e},
        {"primary-light",    "Primary 暖纸浅色",      "primary",    false, 0xece2d2, 0xf1eadf, 0xfbf8f3, 0xf6f0e6, 0xdfd4c3, 0x362f2a, 0x7b6f64, 0xc97b36, 0xb86527, 0xf0e7d8, 0xa6542e, 0xf7de9c},
        {"obsidianite-dark", "Obsidianite 暗夜紫",    "obsidianite",true,  0x0b0a10, 0x171422, 0x100e17, 0x1d192b, 0x2d2742, 0xdad4ec, 0x8c84a8, 0x8b5cf6, 0x6ee7b7, 0x1a1628, 0x6ee7b7, 0x3d3061},
    };
    for (const auto& s : kSpecs) {
        registerTheme(makePalette(
            QString::fromUtf8(s.id), QString::fromUtf8(s.name), QString::fromUtf8(s.family), s.dark,
            QColor(s.ribbon), QColor(s.panel), QColor(s.editor), QColor(s.surface),
            QColor(s.border), QColor(s.text), QColor(s.muted), QColor(s.accent),
            QColor(s.link), QColor(s.codeBg), QColor(s.codeText), QColor(s.hl)));
    }
}

void ThemeManager::registerTheme(const ThemeColors& theme)
{
    if (theme.id.trimmed().isEmpty()) {
        return;
    }
    for (int i = 0; i < m_themes.size(); ++i) {
        if (m_themes.at(i).id == theme.id) {
            m_themes[i] = theme;
            return;
        }
    }
    m_themes.push_back(theme);
}

QVector<ThemeColors> ThemeManager::themes() const
{
    return m_themes;
}

ThemeColors ThemeManager::themeById(const QString& id) const
{
    for (const ThemeColors& t : m_themes) {
        if (t.id == id) {
            return t;
        }
    }
    return ThemeColors::lightTheme();
}

ThemeColors ThemeManager::counterpartTheme(const ThemeColors& current) const
{
    const bool wantDark = !current.dark;
    if (!current.familyId.isEmpty()) {
        for (const ThemeColors& t : m_themes) {
            if (t.familyId == current.familyId && t.dark == wantDark) {
                return t;
            }
        }
    }
    return wantDark ? ThemeColors::darkTheme() : ThemeColors::lightTheme();
}

bool ThemeManager::loadJsonThemeFile(const QString& filePath, QString* errorOut)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("无法读取主题文件: ") + filePath;
        }
        return false;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) {
            *errorOut = QStringLiteral("主题 JSON 格式无效: ") + err.errorString();
        }
        return false;
    }
    const QJsonObject obj = doc.object();
    const QString id = obj.value(QStringLiteral("id")).toString().trimmed();
    const QString name = obj.value(QStringLiteral("displayName")).toString().trimmed();
    if (id.isEmpty() || name.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("主题 JSON 缺少 id 或 displayName");
        }
        return false;
    }
    const bool dark = obj.value(QStringLiteral("dark")).toBool(false);
    const ThemeColors base = dark ? ThemeColors::darkTheme() : ThemeColors::lightTheme();
    auto col = [&obj](const char* key, const QColor& def) {
        const QString v = obj.value(QLatin1String(key)).toString().trimmed();
        if (v.isEmpty()) {
            return def;
        }
        const QColor c(v);
        return c.isValid() ? c : def;
    };

    ThemeColors c = makePalette(
        id,
        name,
        obj.value(QStringLiteral("familyId")).toString(id),
        dark,
        col("ribbonBg", base.ribbonBg),
        col("panelBg", base.panelBg),
        col("editorBg", base.editorBg),
        col("surface", base.surface),
        col("border", base.border),
        col("text", base.text),
        col("muted", base.muted),
        col("accent", base.accent),
        col("link", base.link),
        col("codeBg", base.codeBg),
        col("codeText", base.codeText),
        col("highlightBg", base.highlightBg),
        col("blockquoteBg", base.blockquoteBg),
        col("selection", base.selection));
    c.sourceTag = obj.value(QStringLiteral("sourceTag")).toString(QStringLiteral("自定义"));
    c.proseFont = obj.value(QStringLiteral("proseFont")).toString().trimmed();
    c.monoFont = obj.value(QStringLiteral("monoFont")).toString().trimmed();
    registerTheme(c);
    return true;
}

void ThemeManager::registerEmbeddedCssFonts(const QByteArray& rawCss)
{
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

QVector<ThemeColors> ThemeManager::importObsidianCssTheme(const QString& cssFilePath,
                                                          const QString& themeName,
                                                          QString* errorOut)
{
    QFile f(cssFilePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) {
            *errorOut = QStringLiteral("无法读取 Obsidian CSS 主题: ") + cssFilePath;
        }
        return {};
    }
    const QByteArray rawBytes = f.readAll();
    registerEmbeddedCssFonts(rawBytes);

    const QString css = QString::fromUtf8(rawBytes);
    const QFileInfo fi(cssFilePath);
    QString cleanName = themeName.trimmed();
    if (cleanName.isEmpty()) {
        cleanName = fi.dir().dirName();
        if (cleanName.isEmpty() || cleanName == QLatin1String(".") || cleanName == QLatin1String("themes")) {
            cleanName = fi.completeBaseName();
        }
    }
    if (cleanName.isEmpty()) {
        cleanName = QStringLiteral("Imported");
    }

    QString familyId = QStringLiteral("obs-") + cleanName.toLower();
    familyId.replace(QRegularExpression(QStringLiteral("[^a-z0-9_-]+")), QStringLiteral("-"));

    QHash<QString, QString> sharedVars = extractCssVariablesForSelector(
        css, QStringLiteral(":root|body"));
    const QHash<QString, QString> lightOnly = extractCssVariablesForSelector(
        css, QStringLiteral("\\.theme-light"));
    const QHash<QString, QString> darkOnly = extractCssVariablesForSelector(
        css, QStringLiteral("\\.theme-dark"));

    QVector<ThemeColors> imported;
    if (!lightOnly.isEmpty() || darkOnly.isEmpty()) {
        QHash<QString, QString> merged = sharedVars;
        for (auto it = lightOnly.cbegin(); it != lightOnly.cend(); ++it) {
            merged.insert(it.key(), it.value());
        }
        ThemeColors t = buildImportedVariant(merged, cleanName, familyId, false);
        registerTheme(t);
        imported.push_back(t);
    }
    if (!darkOnly.isEmpty() || lightOnly.isEmpty()) {
        QHash<QString, QString> merged = sharedVars;
        for (auto it = darkOnly.cbegin(); it != darkOnly.cend(); ++it) {
            merged.insert(it.key(), it.value());
        }
        ThemeColors t = buildImportedVariant(merged, cleanName, familyId, true);
        registerTheme(t);
        imported.push_back(t);
    }
    return imported;
}

int ThemeManager::scanThemesDirectory(const QString& dirPath)
{
    const QDir dir(dirPath);
    if (!dir.exists()) {
        return 0;
    }
    int count = 0;
    const QFileInfoList files = dir.entryInfoList(
        {QStringLiteral("*.json")}, QDir::Files | QDir::Readable, QDir::Name);
    for (const QFileInfo& fi : files) {
        if (loadJsonThemeFile(fi.absoluteFilePath())) {
            ++count;
        }
    }
    return count;
}

int ThemeManager::scanObsidianVaultThemes(const QString& vaultRoot)
{
    if (vaultRoot.trimmed().isEmpty()) {
        return 0;
    }
    const QDir themesDir(QDir(vaultRoot).filePath(QStringLiteral(".obsidian/themes")));
    if (!themesDir.exists()) {
        return 0;
    }
    int count = 0;
    const QFileInfoList subDirs = themesDir.entryInfoList(
        QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo& sub : subDirs) {
        const QString cssPath = QDir(sub.absoluteFilePath()).filePath(QStringLiteral("theme.css"));
        if (!QFileInfo::exists(cssPath)) {
            continue;
        }
        const QString name = sub.fileName();
        // Skip Typewriter if already covered by our fine-tuned built-in palette,
        // still registering any embedded fonts inside it.
        if (name.compare(QStringLiteral("Typewriter"), Qt::CaseInsensitive) == 0) {
            QFile f(cssPath);
            if (f.open(QIODevice::ReadOnly)) {
                registerEmbeddedCssFonts(f.readAll());
            }
            continue;
        }
        const QVector<ThemeColors> added = importObsidianCssTheme(cssPath, name);
        count += added.size();
    }
    return count;
}

QString ThemeManager::savedThemeId() const
{
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    return settings.value(QStringLiteral("Theme/selectedId"), QStringLiteral("typewriter-light")).toString();
}

void ThemeManager::saveSelectedThemeId(const QString& id) const
{
    if (id.trimmed().isEmpty()) {
        return;
    }
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    settings.setValue(QStringLiteral("Theme/selectedId"), id);
}

QString ThemeManager::preferredVaultThemeId(const QString& vaultRoot) const
{
    if (vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    QFile f(QDir(vaultRoot).filePath(QStringLiteral(".obsidian/appearance.json")));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return {};
    }
    const QJsonObject obj = doc.object();
    const QString cssTheme = obj.value(QStringLiteral("cssTheme")).toString().trimmed();
    const QString mode = obj.value(QStringLiteral("theme")).toString().trimmed().toLower();
    const bool hasMode = (mode == QLatin1String("obsidian") || mode == QLatin1String("moonstone"));
    const bool wantDark = (mode == QLatin1String("obsidian"));

    if (!cssTheme.isEmpty()) {
        QString slug = cssTheme.toLower();
        slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9_-]+")), QStringLiteral("-"));
        for (const ThemeColors& t : m_themes) {
            if (hasMode && t.dark != wantDark) {
                continue;
            }
            if (t.familyId.compare(slug, Qt::CaseInsensitive) == 0
                || t.familyId.compare(QStringLiteral("obs-") + slug, Qt::CaseInsensitive) == 0
                || t.displayName.contains(cssTheme, Qt::CaseInsensitive)) {
                return t.id;
            }
        }
        // Fallback when only one polarity (light or dark) of the theme exists
        for (const ThemeColors& t : m_themes) {
            if (t.familyId.compare(slug, Qt::CaseInsensitive) == 0
                || t.familyId.compare(QStringLiteral("obs-") + slug, Qt::CaseInsensitive) == 0
                || t.displayName.contains(cssTheme, Qt::CaseInsensitive)) {
                return t.id;
            }
        }
    }
    if (hasMode) {
        return wantDark ? QStringLiteral("typewriter-dark") : QStringLiteral("typewriter-light");
    }
    return {};
}

QString ThemeManager::loadVaultCustomCss(const QString& vaultRoot) const
{
    if (vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    const QDir obsDir(QDir(vaultRoot).filePath(QStringLiteral(".obsidian")));
    if (!obsDir.exists()) {
        return {};
    }
    QFile appFile(obsDir.filePath(QStringLiteral("appearance.json")));
    if (!appFile.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(appFile.readAll());
    if (!doc.isObject()) {
        return {};
    }
    const QJsonObject appObj = doc.object();
    QString combined;

    // 1) Safely extract CSS custom properties (--var: val;) from the active Obsidian theme.css
    const QString cssTheme = appObj.value(QStringLiteral("cssTheme")).toString().trimmed();
    if (!cssTheme.isEmpty()) {
        const QDir themesDir(obsDir.filePath(QStringLiteral("themes")));
        const QString themesCanon = QFileInfo(themesDir.absolutePath()).canonicalFilePath();
        const QFileInfo themeFile(QDir(themesDir.filePath(cssTheme)).filePath(QStringLiteral("theme.css")));
        if (!themesCanon.isEmpty() && themeFile.isFile()) {
            const QString canon = themeFile.canonicalFilePath();
            if (canon.startsWith(themesCanon + QLatin1Char('/'))
                || canon.startsWith(themesCanon + QLatin1Char('\\'))) {
                QFile tf(canon);
                if (tf.open(QIODevice::ReadOnly)) {
                    const QString rawCss = QString::fromUtf8(tf.readAll());
                    static const QRegularExpression blockRe(
                        QStringLiteral(R"((:root|body|\.theme-light|\.theme-dark)\s*\{([^}]*)\})"));
                    static const QRegularExpression varDeclRe(
                        QStringLiteral(R"(--[A-Za-z0-9_-]+\s*:[^;{}]+;)"));
                    QString themeVarsCss;
                    auto bm = blockRe.globalMatch(rawCss);
                    while (bm.hasNext()) {
                        const auto m = bm.next();
                        const QString selector = m.captured(1);
                        const QString body = m.captured(2);
                        QStringList vars;
                        auto vm = varDeclRe.globalMatch(body);
                        while (vm.hasNext()) {
                            vars << vm.next().captured(0).trimmed();
                        }
                        if (!vars.isEmpty()) {
                            themeVarsCss.append(
                                QStringLiteral("%1 { %2 }\n").arg(selector, vars.join(QLatin1Char(' '))));
                        }
                    }
                    if (!themeVarsCss.isEmpty()) {
                        combined.append(QStringLiteral("/* theme variables: %1 */\n").arg(cssTheme));
                        combined.append(themeVarsCss);
                    }
                }
            }
        }
    }

    // 2) Append enabled CSS snippets in configured order
    const QJsonArray snippets = appObj.value(QStringLiteral("enabledCssSnippets")).toArray();
    if (!snippets.isEmpty()) {
        const QDir snippetsDir(obsDir.filePath(QStringLiteral("snippets")));
        const QString snippetsCanon = QFileInfo(snippetsDir.absolutePath()).canonicalFilePath();
        if (!snippetsCanon.isEmpty()) {
            for (const QJsonValue& val : snippets) {
                QString name = val.toString().trimmed();
                if (name.isEmpty()) {
                    continue;
                }
                if (!name.endsWith(QStringLiteral(".css"), Qt::CaseInsensitive)) {
                    name += QStringLiteral(".css");
                }
                const QFileInfo fi(snippetsDir.filePath(name));
                if (!fi.isFile()) {
                    continue;
                }
                const QString canon = fi.canonicalFilePath();
                if (!canon.startsWith(snippetsCanon + QLatin1Char('/'))
                    && !canon.startsWith(snippetsCanon + QLatin1Char('\\'))) {
                    continue;
                }
                QFile cssFile(canon);
                if (cssFile.open(QIODevice::ReadOnly)) {
                    combined.append(QStringLiteral("\n/* snippet: %1 */\n").arg(name));
                    combined.append(QString::fromUtf8(cssFile.readAll()));
                }
            }
        }
    }
    return combined;
}

} // namespace miniobsidian
