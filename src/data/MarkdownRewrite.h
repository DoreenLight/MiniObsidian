#pragma once

#include <QHash>
#include <QString>

namespace miniobsidian::rewrite {
QString proseMask(const QString& text);
QString links(QString text, const QHash<QString, QString>& targets);
QString tags(QString text, const QString& oldTag, const QString& newTag);
QString summary(const QString& text);
} // namespace miniobsidian::rewrite
