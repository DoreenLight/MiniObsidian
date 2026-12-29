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
    QString imageProperty;
    QString imageFit = QStringLiteral("cover");
    double imageAspectRatio = 0.75;
    int cardSize = 200;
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
    bool inMultilineBlock = false;
    int multilineBaseIndent = -1;
    bool multilineTargetGlobal = false;
    QStringList multilineBuf;
    BaseViewDef* currentView = nullptr;

    auto flushMultiline = [&]() {
        if (!inMultilineBlock) {
            return;
        }
        const QString joined = multilineBuf.join(u' ').simplified();
        if (!joined.isEmpty()) {
            if (multilineTargetGlobal) {
                def.globalFilters.expressions << joined;
            } else if (currentView) {
                currentView->filters.expressions << joined;
            }
        }
        inMultilineBlock = false;
        multilineBaseIndent = -1;
        multilineBuf.clear();
    };

    for (const QString& rawLine : rawLines) {
        if (rawLine.trimmed().isEmpty() || rawLine.trimmed().startsWith(u'#')) {
            continue;
        }
        const int indent = leadingIndent(rawLine);
        const QString line = stripInlineComment(rawLine);
        if (line.isEmpty()) {
            continue;
        }

        if (inMultilineBlock) {
            if (indent > multilineBaseIndent) {
                multilineBuf << line;
                continue;
            }
            flushMultiline();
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
                const QString rest = line.mid(2).trimmed();
                if (rest == QStringLiteral("|") || rest == QStringLiteral("|-")
                    || rest == QStringLiteral(">") || rest == QStringLiteral(">-")) {
                    inMultilineBlock = true;
                    multilineBaseIndent = indent;
                    multilineTargetGlobal = true;
                    multilineBuf.clear();
                } else {
                    def.globalFilters.expressions << unquote(rest);
                }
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
                        } else if (k == QStringLiteral("image")) {
                            currentView->imageProperty = v;
                        } else if (k == QStringLiteral("imageFit")) {
                            const QString lower = v.toLower();
                            if (lower == QLatin1String("contain") || lower == QLatin1String("cover")) {
                                currentView->imageFit = lower;
                            }
                        } else if (k == QStringLiteral("imageAspectRatio")) {
                            bool ok = false;
                            const double r = v.toDouble(&ok);
                            if (ok && r >= 0.1 && r <= 4.0) {
                                currentView->imageAspectRatio = r;
                            }
                        } else if (k == QStringLiteral("cardSize")) {
                            bool ok = false;
                            const int sz = v.toInt(&ok);
                            if (ok && sz >= 80 && sz <= 600) {
                                currentView->cardSize = sz;
                            }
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
                        const QString rest = line.mid(2).trimmed();
                        if (rest == QStringLiteral("|") || rest == QStringLiteral("|-")
                            || rest == QStringLiteral(">") || rest == QStringLiteral(">-")) {
                            inMultilineBlock = true;
                            multilineBaseIndent = indent;
                            multilineTargetGlobal = false;
                            multilineBuf.clear();
                        } else {
                            currentView->filters.expressions << unquote(rest);
                        }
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
    flushMultiline();
    return def;
}

QString stripNotePrefix(const QString& key)
{
    if (key.startsWith(QStringLiteral("note."))) {
        return key.mid(5);
    }
    return key;
}

struct EvalNoteContext {
    NoteMeta meta;
    QMap<QString, QString> props;
    QString vaultRoot;
    QString contextTitle;
    QString contextRelPath;
    QString contextFolder;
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
        if (clean == QStringLiteral("file.ctime")) {
            return ctimeDateStr();
        }
        if (clean == QStringLiteral("file.mtime")) {
            return meta.mtimeMs > 0
                ? QDateTime::fromMSecsSinceEpoch(meta.mtimeMs).toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                : QString();
        }
        if (clean == QStringLiteral("this.file.name") || clean == QStringLiteral("this.file.basename")) {
            return contextTitle;
        }
        if (clean == QStringLiteral("this.file.folder")) {
            return contextFolder;
        }
        if (clean == QStringLiteral("this.file.path")) {
            return contextRelPath;
        }
        return props.value(clean);
    }
};

QString stripOuterParens(QString expr)
{
    expr = expr.trimmed();
    while (expr.startsWith(u'(') && expr.endsWith(u')')) {
        int depth = 0;
        bool inSingle = false;
        bool inDouble = false;
        bool wrapsAll = true;
        for (int i = 0; i < expr.size(); ++i) {
            const QChar ch = expr.at(i);
            if (ch == u'\'' && !inDouble) {
                inSingle = !inSingle;
            } else if (ch == u'"' && !inSingle) {
                inDouble = !inDouble;
            } else if (!inSingle && !inDouble) {
                if (ch == u'(') {
                    ++depth;
                } else if (ch == u')') {
                    --depth;
                    if (depth == 0 && i < expr.size() - 1) {
                        wrapsAll = false;
                        break;
                    }
                }
            }
        }
        if (!wrapsAll || depth != 0) {
            break;
        }
        expr = expr.mid(1, expr.size() - 2).trimmed();
    }
    return expr;
}

QString formatObsidianDate(const QDate& date, const QString& fmt)
{
    if (!date.isValid()) {
        return {};
    }
    int isoYear = date.year();
    const int isoWeek = date.weekNumber(&isoYear);
    const QString weekStr = QStringLiteral("%1").arg(isoWeek, 2, 10, QLatin1Char('0'));
    const int displayYear = fmt.contains(QStringLiteral("ww")) ? isoYear : date.year();

    QString out;
    out.reserve(fmt.size() + 4);
    for (int i = 0; i < fmt.size();) {
        if (fmt.at(i) == u'[') {
            const int end = fmt.indexOf(u']', i + 1);
            if (end > i) {
                out += fmt.mid(i + 1, end - i - 1);
                i = end + 1;
                continue;
            }
        }
        if (fmt.mid(i, 4) == QStringLiteral("YYYY")) {
            out += QStringLiteral("%1").arg(displayYear, 4, 10, QLatin1Char('0'));
            i += 4;
        } else if (fmt.mid(i, 2) == QStringLiteral("YY")) {
            out += QStringLiteral("%1").arg(displayYear % 100, 2, 10, QLatin1Char('0'));
            i += 2;
        } else if (fmt.mid(i, 2) == QStringLiteral("MM")) {
            out += QStringLiteral("%1").arg(date.month(), 2, 10, QLatin1Char('0'));
            i += 2;
        } else if (fmt.mid(i, 2) == QStringLiteral("DD")) {
            out += QStringLiteral("%1").arg(date.day(), 2, 10, QLatin1Char('0'));
            i += 2;
        } else if (fmt.mid(i, 2) == QStringLiteral("ww")) {
            out += weekStr;
            i += 2;
        } else {
            out += fmt.at(i);
            ++i;
        }
    }
    return out;
}

QDate parseFlexibleDate(const QString& raw)
{
    const QString clean = raw.trimmed();
    static const QRegularExpression dateExtractRe(
        QStringLiteral(R"((\d{4})-(\d{1,2})(?:-(\d{1,2}))?)"));
    const auto m = dateExtractRe.match(clean);
    if (!m.hasMatch()) {
        return {};
    }
    const int y = m.captured(1).toInt();
    const int mo = m.captured(2).toInt();
    const int d = m.captured(3).isEmpty() ? 1 : m.captured(3).toInt();
    return QDate(y, mo, d);
}

QString evalValueExpr(const QString& rawExpr, const EvalNoteContext& ctx)
{
    const QString expr = stripOuterParens(rawExpr);
    if (expr.isEmpty()) {
        return {};
    }

    // 1. Top-level string concatenation with '+'
    {
        QStringList parts;
        bool inSingle = false;
        bool inDouble = false;
        int parenDepth = 0;
        int start = 0;
        for (int i = 0; i < expr.size(); ++i) {
            const QChar ch = expr.at(i);
            if (ch == u'\'' && !inDouble) {
                inSingle = !inSingle;
            } else if (ch == u'"' && !inSingle) {
                inDouble = !inDouble;
            } else if (!inSingle && !inDouble) {
                if (ch == u'(') {
                    ++parenDepth;
                } else if (ch == u')') {
                    --parenDepth;
                } else if (ch == u'+' && parenDepth == 0) {
                    parts << expr.mid(start, i - start).trimmed();
                    start = i + 1;
                }
            }
        }
        if (!parts.isEmpty()) {
            parts << expr.mid(start).trimmed();
            QString joined;
            for (const QString& p : parts) {
                joined += evalValueExpr(p, ctx);
            }
            return joined;
        }
    }

    // 2. Quoted literal
    if (expr.size() >= 2
        && ((expr.front() == u'\'' && expr.back() == u'\'')
            || (expr.front() == u'"' && expr.back() == u'"'))) {
        return expr.mid(1, expr.size() - 2);
    }

    // 3. Chained method call at the tail: <recv>.slice(...) or <recv>.format(...)
    if (expr.endsWith(u')')) {
        // Find matching '(' for the trailing ')'
        int depth = 0;
        bool inSingle = false;
        bool inDouble = false;
        int openParen = -1;
        for (int i = expr.size() - 1; i >= 0; --i) {
            const QChar ch = expr.at(i);
            if (ch == u'\'' && !inDouble) {
                inSingle = !inSingle;
            } else if (ch == u'"' && !inSingle) {
                inDouble = !inDouble;
            } else if (!inSingle && !inDouble) {
                if (ch == u')') {
                    ++depth;
                } else if (ch == u'(') {
                    --depth;
                    if (depth == 0) {
                        openParen = i;
                        break;
                    }
                }
            }
        }
        if (openParen > 0) {
            const QString prefix = expr.left(openParen).trimmed();
            const QString argsRaw = expr.mid(openParen + 1, expr.size() - openParen - 2).trimmed();
            if (prefix == QStringLiteral("date")) {
                if (argsRaw == QStringLiteral("file.ctime")) {
                    return ctx.ctimeDateStr();
                }
                if (argsRaw == QStringLiteral("file.mtime")) {
                    return ctx.meta.mtimeMs > 0
                        ? QDateTime::fromMSecsSinceEpoch(ctx.meta.mtimeMs)
                              .date()
                              .toString(QStringLiteral("yyyy-MM-dd"))
                        : QString();
                }
                const QString inner = evalValueExpr(argsRaw, ctx);
                const QDate d = parseFlexibleDate(inner);
                return d.isValid() ? d.toString(QStringLiteral("yyyy-MM-dd")) : inner;
            }

            // Look for '.method' right before '('
            const int dot = prefix.lastIndexOf(u'.');
            if (dot > 0) {
                const QString recvExpr = prefix.left(dot).trimmed();
                const QString method = prefix.mid(dot + 1).trimmed();

                if (method == QStringLiteral("format")) {
                    const QString fmt = evalValueExpr(argsRaw, ctx);
                    QDate d;
                    if (recvExpr.startsWith(QStringLiteral("date(")) && recvExpr.endsWith(u')')) {
                        const QString dateInner = recvExpr.mid(5, recvExpr.size() - 6).trimmed();
                        if (dateInner == QStringLiteral("file.ctime")) {
                            d = QDate::fromString(ctx.ctimeDateStr(), QStringLiteral("yyyy-MM-dd"));
                        } else if (dateInner == QStringLiteral("file.mtime") && ctx.meta.mtimeMs > 0) {
                            d = QDateTime::fromMSecsSinceEpoch(ctx.meta.mtimeMs).date();
                        } else {
                            d = parseFlexibleDate(evalValueExpr(dateInner, ctx));
                        }
                    } else {
                        d = parseFlexibleDate(evalValueExpr(recvExpr, ctx));
                    }
                    return formatObsidianDate(d, fmt);
                }

                if (method == QStringLiteral("slice")) {
                    const QString base = evalValueExpr(recvExpr, ctx);
                    const QStringList sliceArgs = argsRaw.split(u',');
                    if (sliceArgs.isEmpty()) {
                        return base;
                    }
                    const int len = base.size();
                    int s = sliceArgs.at(0).trimmed().toInt();
                    if (s < 0) {
                        s = qMax(0, len + s);
                    }
                    s = qBound(0, s, len);
                    int e = len;
                    if (sliceArgs.size() >= 2) {
                        e = sliceArgs.at(1).trimmed().toInt();
                        if (e < 0) {
                            e = qMax(0, len + e);
                        }
                        e = qBound(0, e, len);
                    }
                    if (e <= s) {
                        return {};
                    }
                    return base.mid(s, e - s);
                }
            }
        }
    }

    return ctx.propValue(expr);
}

bool evalSingleExpr(const QString& rawExpr, const EvalNoteContext& ctx)
{
    QString expr = stripOuterParens(rawExpr);
    if (expr.isEmpty()) {
        return true;
    }

    // 0. Top-level logical OR ('||') and AND ('&&') outside quotes, parens, and /regex/
    auto splitTopLevelLogical = [&](const QString& op) -> QStringList {
        QStringList parts;
        bool inSingle = false;
        bool inDouble = false;
        bool inRegex = false;
        int parenDepth = 0;
        int start = 0;
        for (int i = 0; i < expr.size(); ++i) {
            const QChar ch = expr.at(i);
            if (inRegex) {
                if (ch == u'\\' && i + 1 < expr.size()) {
                    ++i;
                } else if (ch == u'/') {
                    inRegex = false;
                }
                continue;
            }
            if (ch == u'\'' && !inDouble) {
                inSingle = !inSingle;
            } else if (ch == u'"' && !inSingle) {
                inDouble = !inDouble;
            } else if (!inSingle && !inDouble) {
                if (ch == u'/'
                    && (i == 0 || expr.at(i - 1).isSpace() || expr.at(i - 1) == u'('
                        || expr.at(i - 1) == u'!' || expr.at(i - 1) == u'&'
                        || expr.at(i - 1) == u'|')) {
                    inRegex = true;
                } else if (ch == u'(') {
                    ++parenDepth;
                } else if (ch == u')') {
                    --parenDepth;
                } else if (parenDepth == 0 && expr.mid(i, op.size()) == op) {
                    parts << expr.mid(start, i - start).trimmed();
                    i += op.size() - 1;
                    start = i + 1;
                }
            }
        }
        if (!parts.isEmpty()) {
            parts << expr.mid(start).trimmed();
        }
        return parts;
    };

    const QStringList orParts = splitTopLevelLogical(QStringLiteral("||"));
    if (!orParts.isEmpty()) {
        for (const QString& p : orParts) {
            if (evalSingleExpr(p, ctx)) {
                return true;
            }
        }
        return false;
    }

    const QStringList andParts = splitTopLevelLogical(QStringLiteral("&&"));
    if (!andParts.isEmpty()) {
        for (const QString& p : andParts) {
            if (!evalSingleExpr(p, ctx)) {
                return false;
            }
        }
        return true;
    }

    bool negate = false;
    while (expr.startsWith(u'!')) {
        // Guard against '!=' (cannot happen at index 0, so leading '!' is always unary negation)
        negate = !negate;
        expr = stripOuterParens(expr.mid(1));
    }

    auto finish = [negate](bool value) { return negate ? !value : value; };

    // 1. Comparison operators outside quotes/parens/regex: !=, ==, <=, >=, <, >
    {
        bool inSingle = false;
        bool inDouble = false;
        bool inRegex = false;
        int parenDepth = 0;
        int opPos = -1;
        QString opTok;
        for (int i = 0; i < expr.size(); ++i) {
            const QChar ch = expr.at(i);
            if (inRegex) {
                if (ch == u'\\' && i + 1 < expr.size()) {
                    ++i;
                } else if (ch == u'/') {
                    inRegex = false;
                }
                continue;
            }
            if (ch == u'\'' && !inDouble) {
                inSingle = !inSingle;
            } else if (ch == u'"' && !inSingle) {
                inDouble = !inDouble;
            } else if (!inSingle && !inDouble) {
                if (ch == u'/'
                    && (i == 0 || expr.at(i - 1).isSpace() || expr.at(i - 1) == u'('
                        || expr.at(i - 1) == u'!')) {
                    inRegex = true;
                } else if (ch == u'(') {
                    ++parenDepth;
                } else if (ch == u')') {
                    --parenDepth;
                } else if (parenDepth == 0) {
                    const QString two = expr.mid(i, 2);
                    if (two == QStringLiteral("!=") || two == QStringLiteral("==")
                        || two == QStringLiteral("<=") || two == QStringLiteral(">=")) {
                        opPos = i;
                        opTok = two;
                        break;
                    }
                    if (ch == u'<' || ch == u'>') {
                        opPos = i;
                        opTok = QString(ch);
                        break;
                    }
                }
            }
        }
        if (opPos > 0) {
            const QString lhs = expr.left(opPos).trimmed();
            const QString rhs = expr.mid(opPos + opTok.size()).trimmed();
            const QString lhsVal = evalValueExpr(lhs, ctx).trimmed();
            const QString rhsVal = evalValueExpr(rhs, ctx).trimmed();

            if (opTok == QStringLiteral("==")) {
                return finish(lhsVal.compare(rhsVal, Qt::CaseInsensitive) == 0);
            }
            if (opTok == QStringLiteral("!=")) {
                return finish(lhsVal.compare(rhsVal, Qt::CaseInsensitive) != 0);
            }
            bool okA = false;
            bool okB = false;
            const double numA = lhsVal.toDouble(&okA);
            const double numB = rhsVal.toDouble(&okB);
            const int cmp = (okA && okB)
                ? (numA < numB ? -1 : (numA > numB ? 1 : 0))
                : QString::compare(lhsVal, rhsVal, Qt::CaseInsensitive);
            if (opTok == QStringLiteral("<")) {
                return finish(cmp < 0);
            }
            if (opTok == QStringLiteral("<=")) {
                return finish(cmp <= 0);
            }
            if (opTok == QStringLiteral(">")) {
                return finish(cmp > 0);
            }
            if (opTok == QStringLiteral(">=")) {
                return finish(cmp >= 0);
            }
        }
    }

    // 2. Regex literal match: /pattern/.matches(arg)
    if (expr.startsWith(u'/')) {
        int endSlash = -1;
        for (int i = 1; i < expr.size(); ++i) {
            if (expr.at(i) == u'\\' && i + 1 < expr.size()) {
                ++i;
                continue;
            }
            if (expr.at(i) == u'/') {
                endSlash = i;
                break;
            }
        }
        if (endSlash > 1) {
            const QString rest = expr.mid(endSlash + 1).trimmed();
            if (rest.startsWith(QStringLiteral(".matches(")) && rest.endsWith(u')')) {
                const QString pattern = expr.mid(1, endSlash - 1);
                const QString argExpr = rest.mid(9, rest.size() - 10).trimmed();
                const QString target = evalValueExpr(argExpr, ctx);
                const QRegularExpression re(pattern);
                return finish(re.isValid() && re.match(target).hasMatch());
            }
        }
    }

    // 3. Method calls: receiver.method(arg)
    if (expr.endsWith(u')')) {
        int depth = 0;
        bool inSingle = false;
        bool inDouble = false;
        int openParen = -1;
        for (int i = expr.size() - 1; i >= 0; --i) {
            const QChar ch = expr.at(i);
            if (ch == u'\'' && !inDouble) {
                inSingle = !inSingle;
            } else if (ch == u'"' && !inSingle) {
                inDouble = !inDouble;
            } else if (!inSingle && !inDouble) {
                if (ch == u')') {
                    ++depth;
                } else if (ch == u'(') {
                    --depth;
                    if (depth == 0) {
                        openParen = i;
                        break;
                    }
                }
            }
        }
        if (openParen > 0) {
            const QString prefix = expr.left(openParen).trimmed();
            const QString argRaw = expr.mid(openParen + 1, expr.size() - openParen - 2).trimmed();
            const int dot = prefix.lastIndexOf(u'.');
            if (dot > 0) {
                const QString recv = prefix.left(dot).trimmed();
                const QString method = prefix.mid(dot + 1).trimmed();
                const QString arg = evalValueExpr(argRaw, ctx);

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

                const QString val = evalValueExpr(recv, ctx);
                if (method == QStringLiteral("startsWith")) {
                    QString prefixStr = arg;
                    if (prefixStr.endsWith(u'/')) {
                        prefixStr.chop(1);
                    }
                    return finish(!prefixStr.isEmpty()
                                  && (val == prefixStr || val.startsWith(prefixStr + u'/')));
                }
                if (method == QStringLiteral("contains")) {
                    return finish(!arg.isEmpty() && val.contains(arg, Qt::CaseInsensitive));
                }
                if (method == QStringLiteral("isEmpty")) {
                    return finish(val.trimmed().isEmpty());
                }
            }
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
    result.viewType = (activeView.type.compare(QStringLiteral("cards"), Qt::CaseInsensitive) == 0)
        ? QStringLiteral("cards")
        : QStringLiteral("table");
    result.imageProperty = activeView.imageProperty;
    result.imageFit = activeView.imageFit;
    result.imageAspectRatio = activeView.imageAspectRatio;
    result.cardSize = activeView.cardSize;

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
    QString contextFolder = contextNoteRelPath.isEmpty()
        ? QString()
        : QFileInfo(contextNoteRelPath).path();
    if (contextFolder == QStringLiteral(".")) {
        contextFolder.clear();
    }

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
        ctx.contextRelPath = contextNoteRelPath;
        ctx.contextFolder = contextFolder;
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
    result.rowImages.reserve(matched.size());
    for (const EvalNoteContext& ctx : matched) {
        QStringList row;
        row.reserve(orderCols.size());
        for (const QString& col : orderCols) {
            row << ctx.propValue(col);
        }
        result.rows.append(std::move(row));
        result.rowPaths.append(ctx.meta.relPath);
        result.rowImages.append(activeView.imageProperty.isEmpty()
                                    ? QString()
                                    : ctx.propValue(activeView.imageProperty).trimmed());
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
