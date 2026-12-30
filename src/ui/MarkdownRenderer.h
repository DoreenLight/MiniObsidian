#pragma once

#include "ui/Theme.h"

#include <QString>

namespace miniobsidian {

// Compiles Obsidian-flavored Markdown into clean Qt 6 RichText HTML styled
// after the local Obsidian Typewriter theme (headings, inline code pills,
// nested lists, callouts, blockquotes, GFM tables, YAML properties, external ↗,
// and ![[image|width]] / ![[attachment]] vault asset resolution).
QString renderMarkdownToHtml(const QString& markdown,
                             const QString& noteTitle,
                             const ThemeColors& colors,
                             const QString& vaultRoot = {},
                             const QString& noteRelPath = {},
                             int maxImageWidth = 680);

// Extracts and registers embedded @font-face TrueType fonts (such as
// "iA Writer Quattro S") from the vault's active Obsidian theme CSS.
// Safe to call repeatedly; each theme file is loaded at most once.
void loadObsidianThemeFonts(const QString& vaultRoot);

// Clears cached vault file/asset indices, attachment folder settings, and
// image natural-size lookups when files are added, moved, or changed on disk.
void invalidateVaultRenderCache(const QString& vaultRoot = {});

// Resolves a relative/wikilink asset token within the vault using cached indices.
QString resolveVaultAssetFile(const QString& rawTarget,
                              const QString& vaultRoot,
                              const QString& noteRelPath = {});

} // namespace miniobsidian
