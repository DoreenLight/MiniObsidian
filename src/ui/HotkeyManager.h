#pragma once

#include <QHash>
#include <QJsonObject>
#include <QKeySequence>
#include <QString>
#include <QStringList>
#include <QVector>

class QKeyEvent;

namespace miniobsidian {

struct HotkeyEntry {
    QKeySequence sequence;
    QString cmKey;
    bool fromExplicitCtrl = false;
};

// Loads Obsidian-compatible .obsidian/hotkeys.json overrides on top of
// MiniObsidian's built-in shortcut defaults, supports [] unbinding, resolves
// Windows Ctrl vs Mod conflicts with editor commands, and exports editor keymaps
// to both NoteEditor (Qt) and WebNoteEditor (CodeMirror 6).
class HotkeyManager {
public:
    HotkeyManager();

    void resetToDefaults();
    bool loadFromVault(const QString& vaultRoot);
    bool loadFromJson(const QByteArray& jsonBytes);

    QVector<QKeySequence> sequencesFor(const QString& commandId) const;
    QString displayShortcut(const QString& commandId) const;
    QString matchEditorCommand(const QKeyEvent* event) const;
    QJsonObject toWebEditorKeymap() const;

    static bool parseObsidianCombo(const QJsonObject& obj, HotkeyEntry* out);

private:
    bool applyJsonOverride(const QByteArray& jsonBytes);
    void resolveCrossPlatformConflicts();

    QHash<QString, QVector<HotkeyEntry>> m_bindings;
    QStringList m_editorCommandOrder;
};

} // namespace miniobsidian
