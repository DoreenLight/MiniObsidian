#pragma once

#include "ui/Theme.h"

#include <QString>
#include <QVector>

namespace miniobsidian {

// Central registry & plugin-ready loader for MiniObsidian themes.
// Ships built-in palettes extracted from the user's Obsidian themes
// (Typewriter, AnuPpuccin, Nord, Solarized, Minimal, Blue Topaz, Primary,
// Obsidianite), loads bundled TTF fonts, and exposes JSON + Obsidian theme.css
// import APIs so additional themes can be added without modifying app code.
class ThemeManager {
public:
    static ThemeManager& instance();

    void ensureBundledFontsLoaded();
    void registerTheme(const ThemeColors& theme);

    QVector<ThemeColors> themes() const;
    ThemeColors themeById(const QString& id) const;
    ThemeColors counterpartTheme(const ThemeColors& current) const;

    bool loadJsonThemeFile(const QString& filePath, QString* errorOut = nullptr);
    QVector<ThemeColors> importObsidianCssTheme(const QString& cssFilePath,
                                                const QString& themeName = {},
                                                QString* errorOut = nullptr);
    int scanThemesDirectory(const QString& dirPath);
    int scanObsidianVaultThemes(const QString& vaultRoot);

    QString savedThemeId() const;
    void saveSelectedThemeId(const QString& id) const;
    QString preferredVaultThemeId(const QString& vaultRoot) const;
    QString loadVaultCustomCss(const QString& vaultRoot) const;

    static void registerEmbeddedCssFonts(const QByteArray& rawCss);

private:
    ThemeManager();
    void registerBuiltinThemes();

    QVector<ThemeColors> m_themes;
    bool m_fontsLoaded = false;
};

} // namespace miniobsidian
