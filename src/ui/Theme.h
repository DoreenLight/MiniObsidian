#pragma once

#include <QColor>
#include <QString>

namespace miniobsidian {

// Palette + metadata descriptor for MiniObsidian themes (builtin, JSON, or
// imported Obsidian CSS themes).
struct ThemeColors {
    QString id = QStringLiteral("typewriter-light");
    QString displayName = QStringLiteral("Typewriter 浅色");
    QString familyId = QStringLiteral("typewriter");
    QString sourceTag = QStringLiteral("内置");
    QString proseFont;
    QString monoFont;

    bool dark = false;

    QColor ribbonBg;
    QColor panelBg;
    QColor editorBg;
    QColor surface;
    QColor border;
    QColor text;
    QColor muted;
    QColor accent;
    QColor accentSoft;
    QColor link;
    QColor danglingLink;
    QColor danglingNode;
    QColor canvasBg;
    QColor edge;
    QColor selection;
    QColor scrollHandle;
    QColor codeBg;
    QColor codeText;
    QColor highlightBg;
    QColor blockquoteBg;
    QColor blockquoteBorder;
    QColor tableHeaderBg;

    QColor titleColor() const
    {
        if (id == QLatin1String("typewriter-dark")) {
            return QColor(0xe0, 0xd5, 0xc1);
        }
        if (id == QLatin1String("typewriter-light")) {
            return QColor(0x1d, 0x1d, 0x1d);
        }
        if (!text.isValid()) {
            return dark ? QColor(0xe6, 0xe6, 0xe6) : QColor(0x1d, 0x1d, 0x1d);
        }
        return dark ? text.lighter(114) : text.darker(118);
    }

    static ThemeColors darkTheme()
    {
        ThemeColors colors;
        colors.id = QStringLiteral("typewriter-dark");
        colors.displayName = QStringLiteral("Typewriter 深色");
        colors.familyId = QStringLiteral("typewriter");
        colors.sourceTag = QStringLiteral("内置");
        colors.dark = true;
        colors.ribbonBg = QColor(0x2f, 0x2a, 0x25);
        colors.panelBg = QColor(0x3a, 0x34, 0x2e);
        colors.editorBg = QColor(0x26, 0x26, 0x26);
        colors.surface = QColor(0x2f, 0x2c, 0x28);
        colors.border = QColor(0x44, 0x3e, 0x37);
        colors.text = QColor(0xc5, 0xb8, 0xa1);
        colors.muted = QColor(0x99, 0x99, 0x99);
        colors.accent = QColor(0x7b, 0x6c, 0xd9);
        colors.accentSoft = QColor(0x9e, 0x86, 0xc8);
        colors.link = QColor(0x9e, 0x86, 0xc8);
        colors.danglingLink = QColor(0x7c, 0x6f, 0x9f);
        colors.danglingNode = QColor(0x7a, 0x74, 0x6c);
        colors.canvasBg = QColor(0x26, 0x26, 0x26);
        colors.edge = QColor(0x6f, 0x75, 0x77);
        colors.selection = QColor(0x3b, 0x35, 0x4a);
        colors.scrollHandle = QColor(0x4f, 0x48, 0x40);
        colors.codeBg = QColor(0x1f, 0x1e, 0x1c);
        colors.codeText = QColor(0x6c, 0x99, 0xbb);
        colors.highlightBg = QColor(0x5c, 0x4a, 0x26);
        colors.blockquoteBg = QColor(0x2d, 0x2a, 0x26);
        colors.blockquoteBorder = QColor(0x5a, 0x52, 0x48);
        colors.tableHeaderBg = QColor(0x31, 0x2d, 0x28);
        return colors;
    }

    static ThemeColors lightTheme()
    {
        ThemeColors colors;
        colors.id = QStringLiteral("typewriter-light");
        colors.displayName = QStringLiteral("Typewriter 浅色");
        colors.familyId = QStringLiteral("typewriter");
        colors.sourceTag = QStringLiteral("内置");
        colors.dark = false;
        colors.ribbonBg = QColor(0xdd, 0xd4, 0xc2);
        colors.panelBg = QColor(0xe4, 0xdc, 0xcb);
        colors.editorBg = QColor(0xfc, 0xf5, 0xe4);
        colors.surface = QColor(0xf5, 0xee, 0xdc);
        colors.border = QColor(0xd8, 0xcf, 0xbc);
        colors.text = QColor(0x26, 0x26, 0x26);
        colors.muted = QColor(0x59, 0x59, 0x59);
        colors.accent = QColor(0x7b, 0x6c, 0xd9);
        colors.accentSoft = QColor(0x9e, 0x86, 0xc8);
        colors.link = QColor(0x81, 0x69, 0xbd);
        colors.danglingLink = QColor(0xa6, 0x95, 0xc9);
        colors.danglingNode = QColor(0x9c, 0x94, 0x87);
        colors.canvasBg = QColor(0xfc, 0xf5, 0xe4);
        colors.edge = QColor(0xc0, 0xc9, 0xce);
        colors.selection = QColor(0xdc, 0xe8, 0xf5);
        colors.scrollHandle = QColor(0xcb, 0xc2, 0xb0);
        colors.codeBg = QColor(0xee, 0xe8, 0xd5);
        colors.codeText = QColor(0x5c, 0x89, 0xab);
        colors.highlightBg = QColor(0xf6, 0xe4, 0x94);
        colors.blockquoteBg = QColor(0xf3, 0xeb, 0xd8);
        colors.blockquoteBorder = QColor(0xc5, 0xba, 0xa4);
        colors.tableHeaderBg = QColor(0xec, 0xe4, 0xd1);
        return colors;
    }
};

} // namespace miniobsidian
