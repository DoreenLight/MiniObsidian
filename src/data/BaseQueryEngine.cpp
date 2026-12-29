#include "data/BaseQueryEngine.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>

namespace miniobsidian {
namespace {

struct BaseFilterGroup {
    bool isOr = false;
    QStringList expressions;
};

struct BaseSortRule {
    QString property;
    bool descending = false;
};

struct BaseViewDef {
    QString type;
    QString name;
    BaseFilterGroup filters;
    QStringList order;
    QVector<BaseSortRule> sort;
};

struct BaseFileDef {
    BaseFilterGroup globalFilters;
    QVector<BaseViewDef> views;
};

QString unquote(QString text)
{
    text = text.trimmed();
    if (text.size() >= 2) {
        const QChar first = text.front();
        const QChar last = text.back();
        if ((first == u'\'' && last == u'\'') || (first == u'"' && last == u'"')) {
            return text.mid(1, text.size() - 2);
        }
    }
    return text;
}

int leadingIndent(const QString& line)
{
    int i = 0;
    while (i < line.size() && line.at(i) == u' ') {
        ++i;
    }
    return i;
}

QString stripInlineComment(const QString& line)
{
    bool inSingle = false;
    bool inDouble = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (ch == u'\'' && !inDouble) {
            inSingle = !inSingle;
        } else if (ch == u'"' && !inSingle) {
            inDouble = !inDouble;
        } else if (ch == u'#' && !inSingle && !inDouble && (i == 0 || line.at(i - 1).isSpace())) {
            return line.left(i).trimmed();
        }
    }
    return line.trimmed();
}

BaseFileDef parseBaseYaml(const QString& yamlText)
{
    BaseFileDef def;
    const QStringList rawLines = yamlText.split(u'\n');

    enum class TopSection { None, Filters, Views };
    enum class ViewSub { None, Filters, Order, Sort };

    TopSection top = TopSection::None;
    ViewSub sub = ViewSub::None;
    bool globalOr = false;
    bool viewOr = false;
    int filterListIndent = -1;
    BaseViewDef* currentView = nullptr;

    for (const QString& rawLine : rawLines) {
        if (rawLine.trimmed().isEmpty() || rawLine.trimmed().startsWith(u'#')) {
            continue;
        }
        const int indent = leadingIndent(rawLine);
        const QString line = stripInlineComment(rawLine);
        if (line.isEmpty()) {
            continue;
        }

        if (indent == 0) {
            sub = ViewSub::None;
            currentView = nullptr;
            if (line.startsWith(QStringLiteral("filters:"))) {
                top = TopSection::Filters;
                filterListIndent = -1;
            } else if (line.startsWith(QStringLiteral("views:"))) {
                top = TopSection::Views;
            } else {
                top = TopSection::None;
            }
            continue;
        }

        if (top == TopSection::Filters) {
            if (line == QStringLiteral("and:")) {
                globalOr = false;
                def.globalFilters.isOr = false;
                filterListIndent = indent;
            } else if (line == QStringLiteral("or:")) {
                globalOr = true;
                def.globalFilters.isOr = true;
                filterListIndent = indent;
            } else if (line.startsWith(QStringLiteral("- ")) && indent >= filterListIndent) {
                Q_UNUSED(globalOr);
                def.globalFilters.expressions << unquote(line.mid(2));
            }
            continue;
        }

        if (top == TopSection::Views) {
            if (indent == 2 && line.startsWith(QStringLiteral("- "))) {
                def.views.append(BaseViewDef{});
                currentView = &def.views.last();
                sub = ViewSub::None;
                viewOr = false;
                const QString rest = line.mid(2).trimmed();
                const int colon = rest.indexOf(u':');
                if (colon > 0) {
                    const QString k = rest.left(colon).trimmed();
                    const QString v = unquote(rest.mid(colon + 1));
                    if (k == QStringLiteral("type")) {
                        currentView->type = v;
                    } else if (k == QStringLiteral("name")) {
                        currentView->name = v;
                    }
                }
                continue;
            }
            if (!currentView) {
                continue;
            }
            if (indent == 4) {
                sub = ViewSub::None;
                if (line.startsWith(QStringLiteral("filters:"))) {
                    sub = ViewSub::Filters;
                } else if (line.startsWith(QStringLiteral("order:"))) {
                    sub = ViewSub::Order;
                } else if (line.startsWith(QStringLiteral("sort:"))) {
                    sub = ViewSub::Sort;
                } else {
                    const int colon = line.indexOf(u':');
                    if (colon > 0) {
                        const QString k = line.left(colon).trimmed();
                        const QString v = unquote(line.mid(colon + 1));
                        if (k == QStringLiteral("type")) {
                            currentView->type = v;
                        } else if (k == QStringLiteral("name")) {
                            currentView->name = v;
                        }
                    }
                }
                continue;
            }
            if (indent >= 6) {
                if (sub == ViewSub::Filters) {
                    if (line == QStringLiteral("and:")) {
                        viewOr = false;
                        currentView->filters.isOr = false;
                    } else if (line == QStringLiteral("or:")) {
                        viewOr = true;
                        currentView->filters.isOr = true;
                    } else if (line.startsWith(QStringLiteral("- "))) {
                        Q_UNUSED(viewOr);
                        currentView->filters.expressions << unquote(line.mid(2));
                    }
                } else if (sub == ViewSub::Order && line.startsWith(QStringLiteral("- "))) {
                    currentView->order << unquote(line.mid(2));
                } else if (sub == ViewSub::Sort) {
                    if (line.startsWith(QStringLiteral("- "))) {
                        currentView->sort.append(BaseSortRule{});
                        const QString rest = line.mid(2).trimmed();
                        const int colon = rest.indexOf(u':');
                        if (colon > 0 && rest.left(colon).trimmed() == QStringLiteral("property")) {
                            currentView->sort.last().property = unquote(rest.mid(colon + 1));
                        }
                    } else if (!currentView->sort.isEmpty()) {
                        const int colon = line.indexOf(u':');
                        if (colon > 0) {
                            const QString k = line.left(colon).trimmed();
                            const QString v = unquote(line.mid(colon + 1));
                            if (k == QStringLiteral("property")) {
                                currentView->sort.last().property = v;
                            } else if (k == QStringLiteral("direction")) {
                                currentView->sort.last().descending =
                                    (v.compare(QStringLiteral("DESC"), Qt::CaseInsensitive) == 0);
                            }
                        }
                    }
                }
            }
        }
    }
    return def;
}

QString stripNotePrefix(const QString& key)
{
    if (key.startsWith(QStringLiteral("note."))) {
        return key.mid(5);
    }
    return key;
}

QString evalStringExpr(const QString& expr, const QString& contextTitle)
{
    const QString trimmed = expr.trimmed();
    if (!trimmed.contains(u'+')) {
        if (trimmed == QStringLiteral("this.file.name")
            || trimmed == QStringLiteral("this.file.basename")) {
            return contextTitle;
        }
        if (trimmed == QStringLiteral("date(this.file.name)")) {
            return contextTitle;
        }
        return unquote(trimmed);
    }

    QString out;
    bool inSingle = false;
    bool inDouble = false;
    int start = 0;
    QStringList parts;
    for (int i = 0; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        if (ch == u'\'' && !inDouble) {
            inSingle = !inSingle;
        } else if (ch == u'"' && !inSingle) {
            inDouble = !inDouble;
        } else if (ch == u'+' && !inSingle && !inDouble) {
            parts << trimmed.mid(start, i - start).trimmed();
            start = i + 1;
        }
    }
    parts << trimmed.mid(start).trimmed();
    for (const QString& part : parts) {
        if (part == QStringLiteral("this.file.name")
            || part == QStringLiteral("this.file.basename")
            || part == QStringLiteral("date(this.file.name)")) {
            out += contextTitle;
        } else {
            out += unquote(part);
        }
    }
    return out;
}

struct EvalNoteContext {
    NoteMeta meta;
    QMap<QString, QString> props;
    QString vaultRoot;
    QString contextTitle;
    mutable QString cachedCtimeDate;
    mutable bool ctimeChecked = false;

    QString ctimeDateStr() const
    {
        if (!ctimeChecked) {
            ctimeChecked = true;
            if (!vaultRoot.isEmpty()) {
                const QFileInfo fi(QDir(vaultRoot).filePath(meta.relPath));
                QDateTime dt = fi.birthTime();
                if (!dt.isValid()) {
                    dt = fi.lastModified();
                }
                if (dt.isValid()) {
                    cachedCtimeDate = dt.date().toString(QStringLiteral("yyyy-MM-dd"));
                }
            }
            if (cachedCtimeDate.isEmpty() && meta.mtimeMs > 0) {
                cachedCtimeDate =
                    QDateTime::fromMSecsSinceEpoch(meta.mtimeMs).date().toString(QStringLiteral("yyyy-MM-dd"));
            }
        }
        return cachedCtimeDate;
    }

    QString propValue(const QString& key) const
    {
        const QString clean = stripNotePrefix(key.trimmed());
        if (clean == QStringLiteral("file.name") || clean == QStringLiteral("file.basename")) {
            return meta.title;
        }
        if (clean == QStringLiteral("file.folder")) {
            return meta.folderPath;
        }
        if (clean == QStringLiteral("file.path")) {
            return meta.relPath;
        }
        if (clean == QStringLiteral("file.tags")) {
            return meta.tags.join(QStringLiteral(", "));
        }
        if (clean == QStringLiteral("file.mtime")) {
            return meta.mtimeMs > 0
                ? QDateTime::fromMSecsSinceEpoch(meta.mtimeMs).toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                : QString();
        }
        return props.value(clean);
    }
};

bool evalSingleExpr(const QString& rawExpr, const EvalNoteContext& ctx)
{
    QString expr = rawExpr.trimmed();
    if (expr.isEmpty()) {
        return true;
    }
    bool negate = false;
    while (expr.startsWith(u'!')) {
        negate = !negate;
        expr = expr.mid(1).trimmed();
    }

    auto finish = [negate](bool value) { return negate ? !value : value; };

    // 1. Equality: lhs == rhs
    const int eqIdx = expr.indexOf(QStringLiteral("=="));
    if (eqIdx > 0) {
        const QString lhs = expr.left(eqIdx).trimmed();
        const QString rhs = expr.mid(eqIdx + 2).trimmed();
        const QString rhsVal = evalStringExpr(rhs, ctx.contextTitle);

        static const QRegularExpression dateFmtRe(
            QStringLiteral(R"(^date\(file\.(ctime|mtime)\)\.format\(["']([^"']+)["']\)$)"));
        const auto dm = dateFmtRe.match(lhs);
        if (dm.hasMatch()) {
            const QString actual = (dm.captured(1) == QStringLiteral("ctime"))
                ? ctx.ctimeDateStr()
                : QDateTime::fromMSecsSinceEpoch(ctx.meta.mtimeMs)
                      .date()
                      .toString(QStringLiteral("yyyy-MM-dd"));
            return finish(!actual.isEmpty() && actual == rhsVal);
        }

        const QString lhsVal = ctx.propValue(lhs).trimmed();
        return finish(lhsVal.compare(rhsVal, Qt::CaseInsensitive) == 0);
    }

    // 2. Method calls: receiver.method(arg)
    static const QRegularExpression callRe(
        QStringLiteral(R"(^(.+?)\.([A-Za-z_][A-Za-z0-9_]*)\((.*)\)$)"));
    const auto cm = callRe.match(expr);
    if (cm.hasMatch()) {
        const QString recv = cm.captured(1).trimmed();
        const QString method = cm.captured(2).trimmed();
        const QString argRaw = cm.captured(3).trimmed();
        const QString arg = evalStringExpr(argRaw, ctx.contextTitle);

        if (recv == QStringLiteral("file") && method == QStringLiteral("hasTag")) {
            QString cleanTag = arg.trimmed();
            if (cleanTag.startsWith(u'#')) {
                cleanTag.remove(0, 1);
            }
            for (const QString& t : ctx.meta.tags) {
                if (t.compare(cleanTag, Qt::CaseInsensitive) == 0) {
                    return finish(true);
                }
            }
            return finish(false);
        }

        const QString val = ctx.propValue(recv);
        if (method == QStringLiteral("startsWith")) {
            QString prefix = arg;
            if (prefix.endsWith(u'/')) {
                prefix.chop(1);
            }
            return finish(!prefix.isEmpty()
                          && (val == prefix || val.startsWith(prefix + u'/')));
        }
        if (method == QStringLiteral("contains")) {
            return finish(!arg.isEmpty() && val.contains(arg, Qt::CaseInsensitive));
        }
        if (method == QStringLiteral("isEmpty")) {
            return finish(val.trimmed().isEmpty());
        }
    }

    return finish(false);
}

bool evalFilterGroup(const BaseFilterGroup& group, const EvalNoteContext& ctx)
{
    if (group.expressions.isEmpty()) {
        return true;
    }
    if (group.isOr) {
        for (const QString& e : group.expressions) {
            if (evalSingleExpr(e, ctx)) {
                return true;
            }
        }
        return false;
    }
    for (const QString& e : group.expressions) {
        if (!evalSingleExpr(e, ctx)) {
            return false;
        }
    }
    return true;
}

QString columnHeaderLabel(const QString& col)
{
    const QString clean = stripNotePrefix(col.trimmed());
    if (clean == QStringLiteral("file.name") || clean == QStringLiteral("file.basename")) {
        return QStringLiteral("笔记");
    }
    if (clean == QStringLiteral("file.folder")) {
        return QStringLiteral("目录");
    }
    if (clean == QStringLiteral("file.path")) {
        return QStringLiteral("路径");
    }
    if (clean == QStringLiteral("file.tags")) {
        return QStringLiteral("标签");
    }
    if (clean == QStringLiteral("file.mtime")) {
        return QStringLiteral("修改时间");
    }
    return clean;
}

int compareValues(const QString& a, const QString& b)
{
    bool okA = false;
    bool okB = false;
    const double numA = a.toDouble(&okA);
    const double numB = b.toDouble(&okB);
    if (okA && okB) {
        if (numA < numB) {
            return -1;
        }
        if (numA > numB) {
            return 1;
        }
        return 0;
    }
    return QString::compare(a, b, Qt::CaseInsensitive);
}

} // namespace

BaseTableResult BaseQueryEngine::evaluateFile(const INoteRepository& repo,
                                              const QString& baseRelPath,
                                              const QString& viewName,
                                              const QString& contextNoteRelPath)
{
    BaseTableResult empty;
    empty.basePath = baseRelPath;
    if (!repo.isOpen() || baseRelPath.trimmed().isEmpty()) {
        return empty;
    }
    const QString absPath = QDir(repo.vaultRootPath()).filePath(baseRelPath);
    QFile file(absPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return empty;
    }
    return evaluateYaml(repo,
                        QString::fromUtf8(file.readAll()),
                        baseRelPath,
                        viewName,
                        contextNoteRelPath);
}

BaseTableResult BaseQueryEngine::evaluateYaml(const INoteRepository& repo,
                                              const QString& yamlText,
                                              const QString& baseRelPath,
                                              const QString& viewName,
                                              const QString& contextNoteRelPath)
{
    BaseTableResult result;
    result.basePath = baseRelPath;
    if (!repo.isOpen()) {
        return result;
    }

    const BaseFileDef def = parseBaseYaml(yamlText);
    for (const BaseViewDef& v : def.views) {
        if (!v.name.isEmpty()) {
            result.availableViews << v.name;
        }
    }

    BaseViewDef activeView;
    if (!def.views.isEmpty()) {
        activeView = def.views.first();
        if (!viewName.trimmed().isEmpty()) {
            for (const BaseViewDef& v : def.views) {
                if (v.name.compare(viewName.trimmed(), Qt::CaseInsensitive) == 0) {
                    activeView = v;
                    break;
                }
            }
        }
    }
    result.viewName = activeView.name;

    QStringList orderCols = activeView.order;
    if (orderCols.isEmpty()) {
        orderCols = {QStringLiteral("file.name"), QStringLiteral("file.folder")};
    }
    for (const QString& col : orderCols) {
        result.columns << columnHeaderLabel(col);
    }

    const QString contextTitle = contextNoteRelPath.isEmpty()
        ? QString()
        : QFileInfo(contextNoteRelPath).completeBaseName();

    const QVector<NoteMeta> notes = repo.listAllNotes();
    const QHash<QString, QMap<QString, QString>> allProps = repo.listAllNoteProperties();
    const QString vaultRoot = repo.vaultRootPath();

    QVector<EvalNoteContext> matched;
    matched.reserve(notes.size() / 4 + 8);
    for (const NoteMeta& meta : notes) {
        EvalNoteContext ctx;
        ctx.meta = meta;
        ctx.props = allProps.value(meta.relPath);
        ctx.vaultRoot = vaultRoot;
        ctx.contextTitle = contextTitle;
        if (evalFilterGroup(def.globalFilters, ctx) && evalFilterGroup(activeView.filters, ctx)) {
            matched.append(std::move(ctx));
        }
    }

    if (!activeView.sort.isEmpty()) {
        std::sort(matched.begin(), matched.end(),
                  [&activeView](const EvalNoteContext& a, const EvalNoteContext& b) {
                      for (const BaseSortRule& rule : activeView.sort) {
                          const int cmp = compareValues(a.propValue(rule.property),
                                                        b.propValue(rule.property));
                          if (cmp != 0) {
                              return rule.descending ? (cmp > 0) : (cmp < 0);
                          }
                      }
                      return a.meta.relPath < b.meta.relPath;
                  });
    }

    result.rows.reserve(matched.size());
    result.rowPaths.reserve(matched.size());
    for (const EvalNoteContext& ctx : matched) {
        QStringList row;
        row.reserve(orderCols.size());
        for (const QString& col : orderCols) {
            row << ctx.propValue(col);
        }
        result.rows.append(std::move(row));
        result.rowPaths.append(ctx.meta.relPath);
    }
    return result;
}

QString BaseQueryEngine::toMarkdownTable(const BaseTableResult& result, int maxRows)
{
    if (result.columns.isEmpty()) {
        return QString();
    }
    auto escapeCell = [](QString cell) {
        cell.replace(QStringLiteral("|"), QStringLiteral("\\|"));
        cell.replace(QStringLiteral("\r"), QString());
        cell.replace(QStringLiteral("\n"), QStringLiteral(" "));
        return cell.trimmed();
    };

    QStringList lines;
    const QString title = result.viewName.isEmpty()
        ? QFileInfo(result.basePath).completeBaseName()
        : (QFileInfo(result.basePath).completeBaseName() + QStringLiteral(" · ") + result.viewName);
    lines << QStringLiteral("**%1 (%2 条)**").arg(title).arg(result.rows.size()) << QString();

    QStringList headerCells;
    QStringList sepCells;
    for (const QString& col : result.columns) {
        headerCells << escapeCell(col);
        sepCells << QStringLiteral("---");
    }
    lines << QStringLiteral("| ") + headerCells.join(QStringLiteral(" | ")) + QStringLiteral(" |");
    lines << QStringLiteral("| ") + sepCells.join(QStringLiteral(" | ")) + QStringLiteral(" |");

    const int limit = maxRows > 0 ? std::min<int>(maxRows, result.rows.size()) : result.rows.size();
    for (int r = 0; r < limit; ++r) {
        const QStringList& row = result.rows.at(r);
        QStringList cells;
        for (int c = 0; c < row.size(); ++c) {
            QString val = escapeCell(row.at(c));
            if (c == 0 && r < result.rowPaths.size() && !result.rowPaths.at(r).isEmpty()) {
                QString linkPath = result.rowPaths.at(r);
                if (linkPath.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
                    linkPath.chop(3);
                }
                val = QStringLiteral("[[%1|%2]]").arg(linkPath, val.isEmpty() ? linkPath : val);
            }
            cells << val;
        }
        lines << QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |");
    }
    if (result.rows.isEmpty()) {
        QStringList emptyRow;
        emptyRow << QStringLiteral("（暂无匹配记录）");
        for (int c = 1; c < result.columns.size(); ++c) {
            emptyRow << QString();
        }
        lines << QStringLiteral("| ") + emptyRow.join(QStringLiteral(" | ")) + QStringLiteral(" |");
    } else if (result.rows.size() > limit) {
        lines << QStringLiteral("*仅展示前 %1 条，点击文件树中对应 `.base` 可查看全部 %2 条记录*")
                     .arg(limit)
                     .arg(result.rows.size());
    }
    return lines.join(u'\n');
}

} // namespace miniobsidian
