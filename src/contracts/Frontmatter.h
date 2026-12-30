#pragma once

#include <QMap>
#include <QPair>
#include <QString>
#include <QVector>

namespace miniobsidian {

struct FrontmatterDoc {
    bool found = false;
    int closeLineIndex = -1;
    QString headerText;
    QString body;
    QVector<QPair<QString, QString>> entries;
    QMap<QString, QString> fields;
};

QString unquoteYamlScalar(const QString& raw);
FrontmatterDoc parseFrontmatter(const QString& markdown);

} // namespace miniobsidian
