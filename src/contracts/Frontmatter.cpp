#include "contracts/Frontmatter.h"

#include <QStringList>

namespace miniobsidian {

QString unquoteYamlScalar(const QString& raw)
{
    const QString v = raw.trimmed();
    if (v.size() >= 2
        && ((v.front() == QLatin1Char('"') && v.back() == QLatin1Char('"'))
            || (v.front() == QLatin1Char('\'') && v.back() == QLatin1Char('\'')))) {
        return v.mid(1, v.size() - 2);
    }
    return v;
}

FrontmatterDoc parseFrontmatter(const QString& markdown)
{
    FrontmatterDoc doc;
    QString text = markdown;
    if (text.startsWith(QChar(0xFEFF))) {
        text.remove(0, 1);
    }
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QStringList lines = text.split(QLatin1Char('\n'));
    if (lines.isEmpty() || lines.first().trimmed() != QLatin1String("---")) {
        doc.body = text;
        return doc;
    }

    int closeIdx = -1;
    for (int i = 1; i < lines.size(); ++i) {
        const QString t = lines.at(i).trimmed();
        if (t == QLatin1String("---") || t == QLatin1String("...")) {
            closeIdx = i;
            break;
        }
    }
    if (closeIdx < 0) {
        doc.body = text;
        return doc;
    }

    doc.found = true;
    doc.closeLineIndex = closeIdx;
    doc.headerText = lines.mid(0, closeIdx + 1).join(QLatin1Char('\n')) + QLatin1Char('\n');
    doc.body = lines.mid(closeIdx + 1).join(QLatin1Char('\n'));

    QString activeKey;
    QStringList activeList;
    auto flushActive = [&]() {
        if (!activeKey.isEmpty()) {
            const QString joined = activeList.join(QStringLiteral(", "));
            doc.entries.append(qMakePair(activeKey, joined));
            doc.fields.insert(activeKey, joined);
            activeKey.clear();
            activeList.clear();
        }
    };

    for (int i = 1; i < closeIdx; ++i) {
        const QString& line = lines.at(i);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('-')) && !activeKey.isEmpty()) {
            const QString item = unquoteYamlScalar(trimmed.mid(1));
            if (!item.isEmpty()) {
                activeList << item;
            }
            continue;
        }
        flushActive();
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon <= 0) {
            continue;
        }
        const QString key = line.left(colon).trimmed();
        const QString rawVal = line.mid(colon + 1).trimmed();
        if (rawVal.isEmpty()) {
            activeKey = key;
            continue;
        }
        QString val;
        if (rawVal.startsWith(QLatin1Char('[')) && rawVal.endsWith(QLatin1Char(']'))) {
            QStringList items;
            for (const QString& part : rawVal.mid(1, rawVal.size() - 2).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString item = unquoteYamlScalar(part);
                if (!item.isEmpty()) {
                    items << item;
                }
            }
            val = items.join(QStringLiteral(", "));
        } else {
            val = unquoteYamlScalar(rawVal);
        }
        activeKey = key;
        if (!val.isEmpty()) {
            activeList << val;
        }
    }
    flushActive();
    return doc;
}

} // namespace miniobsidian
