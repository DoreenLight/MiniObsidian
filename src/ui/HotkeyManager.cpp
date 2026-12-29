#include "ui/HotkeyManager.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QKeyCombination>
#include <QKeyEvent>
#include <QSet>

namespace miniobsidian {

namespace {

HotkeyEntry makeDefaultEntry(Qt::KeyboardModifiers mods, Qt::Key key, const char* cmSpec)
{
    HotkeyEntry entry;
    entry.sequence = QKeySequence(QKeyCombination(mods, key));
    entry.cmKey = QString::fromLatin1(cmSpec);
    entry.fromExplicitCtrl = false;
    return entry;
}

bool mapObsidianKey(const QString& rawKey, Qt::Key* qtKeyOut, QString* cmKeyOut)
{
    const QString trimmed = rawKey.trimmed();
    if (trimmed.isEmpty() && rawKey != QLatin1String(" ")) {
        return false;
    }

    if (rawKey == QLatin1String(" ")) {
        *qtKeyOut = Qt::Key_Space;
        *cmKeyOut = QStringLiteral("Space");
        return true;
    }

    if (trimmed.size() == 1) {
        const QChar ch = trimmed.at(0);
        if (ch >= u'a' && ch <= u'z') {
            *qtKeyOut = static_cast<Qt::Key>(Qt::Key_A + (ch.unicode() - u'a'));
            *cmKeyOut = QString(ch);
            return true;
        }
        if (ch >= u'A' && ch <= u'Z') {
            *qtKeyOut = static_cast<Qt::Key>(Qt::Key_A + (ch.unicode() - u'A'));
            *cmKeyOut = QString(ch.toLower());
            return true;
        }
        if (ch >= u'0' && ch <= u'9') {
            *qtKeyOut = static_cast<Qt::Key>(Qt::Key_0 + (ch.unicode() - u'0'));
            *cmKeyOut = QString(ch);
            return true;
        }
        switch (ch.unicode()) {
        case u'[':
            *qtKeyOut = Qt::Key_BracketLeft;
            *cmKeyOut = QStringLiteral("[");
            return true;
        case u']':
            *qtKeyOut = Qt::Key_BracketRight;
            *cmKeyOut = QStringLiteral("]");
            return true;
        case u'\\':
            *qtKeyOut = Qt::Key_Backslash;
            *cmKeyOut = QStringLiteral("\\");
            return true;
        case u'/':
            *qtKeyOut = Qt::Key_Slash;
            *cmKeyOut = QStringLiteral("/");
            return true;
        case u',':
            *qtKeyOut = Qt::Key_Comma;
            *cmKeyOut = QStringLiteral(",");
            return true;
        case u'.':
            *qtKeyOut = Qt::Key_Period;
            *cmKeyOut = QStringLiteral(".");
            return true;
        case u';':
            *qtKeyOut = Qt::Key_Semicolon;
            *cmKeyOut = QStringLiteral(";");
            return true;
        case u'\'':
            *qtKeyOut = Qt::Key_Apostrophe;
            *cmKeyOut = QStringLiteral("'");
            return true;
        case u'-':
            *qtKeyOut = Qt::Key_Minus;
            *cmKeyOut = QStringLiteral("-");
            return true;
        case u'=':
            *qtKeyOut = Qt::Key_Equal;
            *cmKeyOut = QStringLiteral("=");
            return true;
        case u'`':
            *qtKeyOut = Qt::Key_QuoteLeft;
            *cmKeyOut = QStringLiteral("`");
            return true;
        default:
            return false;
        }
    }

    const QString lower = trimmed.toLower();
    struct NamedKey {
        const char* name;
        Qt::Key qtKey;
        const char* cmName;
    };
    static const NamedKey kNamedKeys[] = {
        {"arrowup", Qt::Key_Up, "ArrowUp"},
        {"up", Qt::Key_Up, "ArrowUp"},
        {"arrowdown", Qt::Key_Down, "ArrowDown"},
        {"down", Qt::Key_Down, "ArrowDown"},
        {"arrowleft", Qt::Key_Left, "ArrowLeft"},
        {"left", Qt::Key_Left, "ArrowLeft"},
        {"arrowright", Qt::Key_Right, "ArrowRight"},
        {"right", Qt::Key_Right, "ArrowRight"},
        {"enter", Qt::Key_Return, "Enter"},
        {"return", Qt::Key_Return, "Enter"},
        {"escape", Qt::Key_Escape, "Escape"},
        {"esc", Qt::Key_Escape, "Escape"},
        {"tab", Qt::Key_Tab, "Tab"},
        {"backspace", Qt::Key_Backspace, "Backspace"},
        {"delete", Qt::Key_Delete, "Delete"},
        {"space", Qt::Key_Space, "Space"},
        {"home", Qt::Key_Home, "Home"},
        {"end", Qt::Key_End, "End"},
        {"pageup", Qt::Key_PageUp, "PageUp"},
        {"pagedown", Qt::Key_PageDown, "PageDown"},
    };
    for (const NamedKey& entry : kNamedKeys) {
        if (lower == QLatin1String(entry.name)) {
            *qtKeyOut = entry.qtKey;
            *cmKeyOut = QString::fromLatin1(entry.cmName);
            return true;
        }
    }

    if (lower.startsWith(u'f')) {
        bool ok = false;
        const int fn = lower.mid(1).toInt(&ok);
        if (ok && fn >= 1 && fn <= 12) {
            *qtKeyOut = static_cast<Qt::Key>(Qt::Key_F1 + (fn - 1));
            *cmKeyOut = QStringLiteral("F%1").arg(fn);
            return true;
        }
    }
    return false;
}

} // namespace

HotkeyManager::HotkeyManager()
{
    resetToDefaults();
}

void HotkeyManager::resetToDefaults()
{
    m_bindings.clear();
    m_editorCommandOrder = {
        QStringLiteral("editor:set-heading-1"),
        QStringLiteral("editor:set-heading-2"),
        QStringLiteral("editor:set-heading-3"),
        QStringLiteral("editor:set-heading-4"),
        QStringLiteral("editor:set-heading-5"),
        QStringLiteral("editor:set-heading-6"),
        QStringLiteral("editor:swap-line-up"),
        QStringLiteral("editor:swap-line-down"),
        QStringLiteral("editor:delete-paragraph"),
        QStringLiteral("editor:toggle-bold"),
        QStringLiteral("editor:toggle-italics"),
        QStringLiteral("editor:toggle-highlight"),
        QStringLiteral("editor:insert-link"),
        QStringLiteral("editor:open-search"),
        QStringLiteral("editor:open-search-replace"),
    };

    // Built-in global defaults matching existing MiniObsidian shortcuts
    m_bindings.insert(QStringLiteral("file-explorer:new-file"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_N, "Ctrl-n")});
    m_bindings.insert(QStringLiteral("file-explorer:move-file"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_M, "Ctrl-m")});
    m_bindings.insert(QStringLiteral("app:delete-file"), {});
    m_bindings.insert(QStringLiteral("switcher:open"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_O, "Ctrl-o")});
    m_bindings.insert(QStringLiteral("command-palette:open"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_P, "Ctrl-p")});
    m_bindings.insert(QStringLiteral("global-search:open"),
                      {makeDefaultEntry(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_F, "Ctrl-Shift-f")});
    m_bindings.insert(QStringLiteral("workspace:close"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_W, "Ctrl-w")});
    m_bindings.insert(QStringLiteral("workspace:undo-close-pane"),
                      {makeDefaultEntry(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_T, "Ctrl-Shift-t")});
    m_bindings.insert(QStringLiteral("workspace:next-tab"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_Tab, "Ctrl-Tab")});
    m_bindings.insert(QStringLiteral("workspace:previous-tab"),
                      {makeDefaultEntry(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_Tab, "Ctrl-Shift-Tab")});
    for (int i = 1; i <= 8; ++i) {
        m_bindings.insert(QStringLiteral("workspace:goto-tab-%1").arg(i), {});
    }
    m_bindings.insert(QStringLiteral("workspace:goto-last-tab"), {});
    m_bindings.insert(QStringLiteral("workspace:split-vertical"), {});
    m_bindings.insert(QStringLiteral("workspace:split-horizontal"), {});
    m_bindings.insert(QStringLiteral("workspace:toggle-pin"), {});
    m_bindings.insert(QStringLiteral("app:go-back"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_BracketLeft, "Ctrl-[")});
    m_bindings.insert(QStringLiteral("app:go-forward"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_BracketRight, "Ctrl-]")});
    m_bindings.insert(QStringLiteral("theme:toggle-light-dark"),
                      {makeDefaultEntry(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_B, "Ctrl-Shift-b")});
    m_bindings.insert(QStringLiteral("editor:save-file"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_S, "Ctrl-s")});
    m_bindings.insert(QStringLiteral("markdown:toggle-preview"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_E, "Ctrl-e")});
    m_bindings.insert(QStringLiteral("graph:open"), {});
    m_bindings.insert(QStringLiteral("daily-notes"), {});
    m_bindings.insert(QStringLiteral("periodic-notes:open-daily-note"), {});
    m_bindings.insert(QStringLiteral("periodic-notes:open-weekly-note"), {});
    m_bindings.insert(QStringLiteral("periodic-notes:open-monthly-note"), {});
    m_bindings.insert(QStringLiteral("periodic-notes:open-yearly-note"), {});
    m_bindings.insert(QStringLiteral("random-note"), {});
    m_bindings.insert(QStringLiteral("bookmarks:toggle-bookmark"), {});

    // Built-in editor defaults
    m_bindings.insert(QStringLiteral("editor:set-heading-1"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_1, "Ctrl-1")});
    m_bindings.insert(QStringLiteral("editor:set-heading-2"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_2, "Ctrl-2")});
    m_bindings.insert(QStringLiteral("editor:set-heading-3"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_3, "Ctrl-3")});
    m_bindings.insert(QStringLiteral("editor:set-heading-4"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_4, "Ctrl-4")});
    m_bindings.insert(QStringLiteral("editor:set-heading-5"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_5, "Ctrl-5")});
    m_bindings.insert(QStringLiteral("editor:set-heading-6"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_6, "Ctrl-6")});
    m_bindings.insert(QStringLiteral("editor:swap-line-up"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_Up, "Ctrl-ArrowUp")});
    m_bindings.insert(QStringLiteral("editor:swap-line-down"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_Down, "Ctrl-ArrowDown")});
    m_bindings.insert(QStringLiteral("editor:delete-paragraph"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_D, "Ctrl-d")});
    m_bindings.insert(QStringLiteral("editor:toggle-bold"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_B, "Ctrl-b")});
    m_bindings.insert(QStringLiteral("editor:toggle-italics"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_I, "Ctrl-i")});
    m_bindings.insert(QStringLiteral("editor:toggle-highlight"),
                      {makeDefaultEntry(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_H, "Ctrl-Shift-h")});
    m_bindings.insert(QStringLiteral("editor:insert-link"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_K, "Ctrl-k")});
    m_bindings.insert(QStringLiteral("editor:open-search"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_F, "Ctrl-f")});
    m_bindings.insert(QStringLiteral("editor:open-search-replace"),
                      {makeDefaultEntry(Qt::ControlModifier, Qt::Key_H, "Ctrl-h")});
}

bool HotkeyManager::loadFromVault(const QString& vaultRoot)
{
    resetToDefaults();
    if (vaultRoot.trimmed().isEmpty()) {
        return false;
    }
    QFile file(QDir(vaultRoot).filePath(QStringLiteral(".obsidian/hotkeys.json")));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    return applyJsonOverride(file.readAll());
}

bool HotkeyManager::loadFromJson(const QByteArray& jsonBytes)
{
    resetToDefaults();
    return applyJsonOverride(jsonBytes);
}

bool HotkeyManager::parseObsidianCombo(const QJsonObject& obj, HotkeyEntry* out)
{
    if (!out) {
        return false;
    }
    const QString keyStr = obj.value(QStringLiteral("key")).toString();
    Qt::Key qtKey = Qt::Key_unknown;
    QString cmKey;
    if (!mapObsidianKey(keyStr, &qtKey, &cmKey)) {
        return false;
    }

    Qt::KeyboardModifiers mods = Qt::NoModifier;
    bool explicitCtrl = false;
    bool hasMod = false;
    bool hasCtrl = false;
    bool hasAlt = false;
    bool hasShift = false;
    bool hasMeta = false;

    const QJsonArray modArr = obj.value(QStringLiteral("modifiers")).toArray();
    for (const QJsonValue& mv : modArr) {
        const QString m = mv.toString().trimmed();
        if (m.compare(QStringLiteral("Mod"), Qt::CaseInsensitive) == 0) {
            mods |= Qt::ControlModifier;
            hasMod = true;
        } else if (m.compare(QStringLiteral("Ctrl"), Qt::CaseInsensitive) == 0) {
            mods |= Qt::ControlModifier;
            explicitCtrl = true;
            hasCtrl = true;
        } else if (m.compare(QStringLiteral("Shift"), Qt::CaseInsensitive) == 0) {
            mods |= Qt::ShiftModifier;
            hasShift = true;
        } else if (m.compare(QStringLiteral("Alt"), Qt::CaseInsensitive) == 0) {
            mods |= Qt::AltModifier;
            hasAlt = true;
        } else if (m.compare(QStringLiteral("Meta"), Qt::CaseInsensitive) == 0) {
            mods |= Qt::MetaModifier;
            hasMeta = true;
        }
    }

    QStringList cmParts;
    if (hasMod || hasCtrl) {
        cmParts << QStringLiteral("Ctrl");
    }
    if (hasAlt) {
        cmParts << QStringLiteral("Alt");
    }
    if (hasShift) {
        cmParts << QStringLiteral("Shift");
    }
    if (hasMeta) {
        cmParts << QStringLiteral("Meta");
    }
    cmParts << cmKey;

    out->sequence = QKeySequence(QKeyCombination(mods, qtKey));
    out->cmKey = cmParts.join(u'-');
    out->fromExplicitCtrl = explicitCtrl;
    return !out->sequence.isEmpty();
}

bool HotkeyManager::applyJsonOverride(const QByteArray& jsonBytes)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }

    const QJsonObject root = doc.object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        if (!it.value().isArray()) {
            continue;
        }
        const QString cmdId = it.key();
        const QJsonArray arr = it.value().toArray();
        QVector<HotkeyEntry> parsed;
        parsed.reserve(arr.size());
        for (const QJsonValue& item : arr) {
            if (!item.isObject()) {
                continue;
            }
            HotkeyEntry entry;
            if (parseObsidianCombo(item.toObject(), &entry)) {
                parsed.append(entry);
            }
        }
        // Empty array [] intentionally clears/unbinds the command's shortcuts.
        m_bindings.insert(cmdId, parsed);
    }

    resolveCrossPlatformConflicts();
    return true;
}

void HotkeyManager::resolveCrossPlatformConflicts()
{
    QSet<QKeySequence> editorSeqs;
    for (const QString& cmdId : m_editorCommandOrder) {
        for (const HotkeyEntry& entry : m_bindings.value(cmdId)) {
            if (!entry.sequence.isEmpty()) {
                editorSeqs.insert(entry.sequence);
            }
        }
    }

    for (auto it = m_bindings.begin(); it != m_bindings.end(); ++it) {
        if (m_editorCommandOrder.contains(it.key())) {
            continue;
        }
        QVector<HotkeyEntry>& list = it.value();
        for (HotkeyEntry& entry : list) {
            if (!entry.fromExplicitCtrl || !editorSeqs.contains(entry.sequence)
                || entry.sequence.count() <= 0) {
                continue;
            }
            const QKeyCombination comb = entry.sequence[0];
            Qt::KeyboardModifiers mods = comb.keyboardModifiers();
            if (mods.testFlag(Qt::ControlModifier)) {
                mods.setFlag(Qt::ControlModifier, false);
                mods.setFlag(Qt::AltModifier, true);
                entry.sequence = QKeySequence(QKeyCombination(mods, comb.key()));
                if (entry.cmKey.startsWith(QStringLiteral("Ctrl-"))) {
                    entry.cmKey.replace(0, 5, QStringLiteral("Alt-"));
                }
            }
        }
    }
}

QVector<QKeySequence> HotkeyManager::sequencesFor(const QString& commandId) const
{
    QVector<QKeySequence> out;
    const QVector<HotkeyEntry> entries = m_bindings.value(commandId);
    out.reserve(entries.size());
    for (const HotkeyEntry& e : entries) {
        if (!e.sequence.isEmpty()) {
            out.append(e.sequence);
        }
    }
    return out;
}

QString HotkeyManager::displayShortcut(const QString& commandId) const
{
    const QVector<HotkeyEntry> entries = m_bindings.value(commandId);
    for (const HotkeyEntry& e : entries) {
        if (!e.sequence.isEmpty()) {
            return e.sequence.toString(QKeySequence::NativeText);
        }
    }
    return {};
}

QString HotkeyManager::matchEditorCommand(const QKeyEvent* event) const
{
    if (!event) {
        return {};
    }
    int key = event->key();
    if (key == Qt::Key_unknown || key == Qt::Key_Control || key == Qt::Key_Shift
        || key == Qt::Key_Alt || key == Qt::Key_Meta) {
        return {};
    }

    const Qt::KeyboardModifiers mods = event->modifiers()
        & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    if (key == Qt::Key_Backtab) {
        key = Qt::Key_Tab;
    }
    const QKeySequence pressed(QKeyCombination(mods, static_cast<Qt::Key>(key)));
    if (pressed.isEmpty()) {
        return {};
    }

    for (const QString& cmdId : m_editorCommandOrder) {
        const QVector<HotkeyEntry> entries = m_bindings.value(cmdId);
        for (const HotkeyEntry& entry : entries) {
            if (entry.sequence == pressed) {
                return cmdId;
            }
        }
    }
    return {};
}

QJsonObject HotkeyManager::toWebEditorKeymap() const
{
    QJsonObject obj;
    for (const QString& cmdId : m_editorCommandOrder) {
        QJsonArray arr;
        for (const HotkeyEntry& entry : m_bindings.value(cmdId)) {
            if (!entry.cmKey.isEmpty()) {
                arr.append(entry.cmKey);
            }
        }
        obj.insert(cmdId, arr);
    }
    return obj;
}

} // namespace miniobsidian
