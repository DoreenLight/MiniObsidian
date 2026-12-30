#pragma once

#include <QColor>
#include <QIcon>

namespace miniobsidian {

// Minimal line icons drawn with QPainter, so the UI needs no external assets.
enum class UiIcon {
    Files,
    Search,
    Tag,
    Graph,
    Sparkle,
    Book,
    Pencil,
    Split,
    Folder,
    Reload,
    Plus,
    Trash,
    Close,
    Daily,
    Bookmark,
    Sun,
    Moon,
    More,
    Collapse,
    Settings,
    Undo,
    Send,
    Stop,
    ArrowLeft,
    ArrowRight,
    Sort,
    Locate,
    Outline,
    Backlink,
    OutgoingLink,
    Calendar,
    ExpandAll,
    CollapseAll,
    SidebarLeft,
    SidebarRight,
    Pin,
    Help,
    Command,
    VaultSwitch,
    WinMin,
    WinMax,
    WinRestore
};

QIcon makeIcon(UiIcon icon, const QColor& color = QColor(0x9a, 0x9a, 0x9f));

} // namespace miniobsidian
