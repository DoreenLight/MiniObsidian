#pragma once

#include <QColor>
#include <QString>

namespace miniobsidian {

// Two restrained palettes: Obsidian Dark (default) and Typewriter Light.
struct ThemeColors {
    bool dark = true;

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

    QColor titleColor() const
    {
        return dark ? QColor(0xec, 0xec, 0xf0) : QColor(0x1f, 0x1f, 0x22);
    }

    static ThemeColors darkTheme()
    {
        ThemeColors colors;
        colors.dark = true;
        colors.ribbonBg = QColor(0x16, 0x16, 0x16);
        colors.panelBg = QColor(0x1a, 0x1a, 0x1a);
        colors.editorBg = QColor(0x1e, 0x1e, 0x1e);
        colors.surface = QColor(0x24, 0x24, 0x26);
        colors.border = QColor(0x2a, 0x2a, 0x2a);
        colors.text = QColor(0xdc, 0xdd, 0xde);
        colors.muted = QColor(0x8e, 0x8e, 0x93);
        colors.accent = QColor(0x7c, 0x3a, 0xed);
        colors.accentSoft = QColor(0xa7, 0x8b, 0xfa);
        colors.link = QColor(0xa7, 0x8b, 0xfa);
        colors.danglingLink = QColor(0x7c, 0x6f, 0x9f);
        colors.danglingNode = QColor(0x6b, 0x72, 0x80);
        colors.canvasBg = QColor(0x1e, 0x1e, 0x1e);
        colors.edge = QColor(0x3c, 0x3c, 0x46);
        colors.selection = QColor(0x38, 0x32, 0x4d);
        colors.scrollHandle = QColor(0x33, 0x33, 0x3a);
        return colors;
    }

    static ThemeColors lightTheme()
    {
        ThemeColors colors;
        colors.dark = false;
        colors.ribbonBg = QColor(0xf0, 0xee, 0xe9);
        colors.panelBg = QColor(0xf0, 0xee, 0xe9);
        colors.editorBg = QColor(0xf8, 0xf7, 0xf4);
        colors.surface = QColor(0xff, 0xff, 0xff);
        colors.border = QColor(0xe2, 0xdf, 0xd8);
        colors.text = QColor(0x2c, 0x2c, 0x2c);
        colors.muted = QColor(0x6b, 0x72, 0x80);
        colors.accent = QColor(0x6d, 0x28, 0xd9);
        colors.accentSoft = QColor(0x7c, 0x3a, 0xed);
        colors.link = QColor(0x7c, 0x3a, 0xed);
        colors.danglingLink = QColor(0x8d, 0x83, 0xa8);
        colors.danglingNode = QColor(0x9c, 0xa3, 0xaf);
        colors.canvasBg = QColor(0xf8, 0xf7, 0xf4);
        colors.edge = QColor(0xd8, 0xd4, 0xcb);
        colors.selection = QColor(0xe6, 0xe0, 0xf7);
        colors.scrollHandle = QColor(0xd6, 0xd2, 0xc9);
        return colors;
    }
};

} // namespace miniobsidian
