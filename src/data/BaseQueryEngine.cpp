#include "data/BaseQueryEngine.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace miniobsidian {
namespace {

struct BaseFilterNode {
    enum class Kind { Expr, And, Or, Not };
    Kind kind = Kind::And;
    QString expr;
    QVector<BaseFilterNode> children;

    bool isEmpty() const
    {
        return kind != Kind::Expr && children.isEmpty();
    }
};

struct BaseSortRule {
    QString property;
    bool descending = false;
};

struct BaseViewDef {
    QString type;
    QString name;
    BaseFilterNode filters{BaseFilterNode::Kind::And, {}, {}};
    QStringList order;
    QVector<BaseSortRule> sort;
    QMap<QString, int> columnSizes;
    QString rowHeight;
    QString imageProperty;
    QString imageFit = QStringLiteral("cover");
    double imageAspectRatio = 0.75;
    int cardSize = 200;
};

struct BaseFileDef {
    BaseFilterNode globalFilters{BaseFilterNode::Kind::And, {}, {}};
    QMap<QString, QString> formulas;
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

bool isBlockScalarMarker(const QString& s)
{
    return s == QStringLiteral("|") || s == QStringLiteral("|-")
        || s == QStringLiteral(">") || s == QStringLiteral(">-");
}

QString stripNotePrefix(const QString& key)
{
    if (key.startsWith(QStringLiteral("note."))) {
        return key.mid(5);
    }
    return key;
}

BaseFileDef parseBaseYaml(const QString& yamlText)
{
    BaseFileDef def;
    const QStringList rawLines = yamlText.split(u'\n');

    enum class TopSection { None, Filters, Formulas, Views };
    enum class ViewSub { None, Filters, Order, Sort, ColumnSize };

    TopSection top = TopSection::None;
    ViewSub sub = ViewSub::None;
    BaseViewDef* currentView = nullptr;

    struct FilterScope {
        int indent = 0;
        BaseFilterNode* node = nullptr;
    };
    QVector<FilterScope> filterStack;

    bool inMultilineBlock = false;
    int multilineBaseIndent = -1;
    BaseFilterNode* multilineFilterParent = nullptr;
    QString multilineFormulaKey;
    QStringList multilineBuf;

    auto flushMultiline = [&]() {
        if (!inMultilineBlock) {
            return;
        }
        const QString joined = multilineBuf.join(u' ').simplified();
        if (!joined.isEmpty()) {
            if (!multilineFormulaKey.isEmpty()) {
                def.formulas.insert(multilineFormulaKey, joined);
            } else if (multilineFilterParent) {
                BaseFilterNode leaf;
                leaf.kind = BaseFilterNode::Kind::Expr;
                leaf.expr = joined;
                multilineFilterParent->children.append(std::move(leaf));
            }
        }
        inMultilineBlock = false;
        multilineBaseIndent = -1;
        multilineFilterParent = nullptr;
        multilineFormulaKey.clear();
        multilineBuf.clear();
    };

    auto popFiltersToIndent = [&](int indent) {
        while (filterStack.size() > 1 && indent <= filterStack.last().indent) {
            filterStack.pop_back();
        }
    };

    auto handleFilterLine = [&](int indent, const QString& line) {
        popFiltersToIndent(indent);
        if (filterStack.isEmpty()) {
            return;
        }
        BaseFilterNode* parentNode = filterStack.last().node;

        if (line.startsWith(QStringLiteral("- "))) {
            const QString rest = line.mid(2).trimmed();
            if (rest == QStringLiteral("and:") || rest == QStringLiteral("or:")
                || rest == QStringLiteral("not:")) {
                BaseFilterNode child;
                child.kind = (rest == QStringLiteral("or:"))
                    ? BaseFilterNode::Kind::Or
                    : (rest == QStringLiteral("not:") ? BaseFilterNode::Kind::Not
                                                      : BaseFilterNode::Kind::And);
                parentNode->children.append(std::move(child));
                filterStack.append({indent, &parentNode->children.last()});
                return;
            }
            if (isBlockScalarMarker(rest)) {
                inMultilineBlock = true;
                multilineBaseIndent = indent;
                multilineFilterParent = parentNode;
                multilineBuf.clear();
                return;
            }
            BaseFilterNode leaf;
            leaf.kind = BaseFilterNode::Kind::Expr;
            leaf.expr = unquote(rest);
            parentNode->children.append(std::move(leaf));
            return;
        }

        if (line == QStringLiteral("and:") || line == QStringLiteral("or:")
            || line == QStringLiteral("not:")) {
            const BaseFilterNode::Kind kind = (line == QStringLiteral("or:"))
                ? BaseFilterNode::Kind::Or
                : (line == QStringLiteral("not:") ? BaseFilterNode::Kind::Not
                                                  : BaseFilterNode::Kind::And);
            if (parentNode->children.isEmpty() && filterStack.size() == 1) {
                parentNode->kind = kind;
                filterStack.last().indent = qMin(filterStack.last().indent, indent);
            } else {
                BaseFilterNode child;
                child.kind = kind;
                parentNode->children.append(std::move(child));
                filterStack.append({indent, &parentNode->children.last()});
            }
            return;
        }
    };

    int viewBaseIndent = -1;
    int viewSubIndent = -1;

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
            filterStack.clear();
            viewBaseIndent = -1;
            viewSubIndent = -1;
            if (line.startsWith(QStringLiteral("filters:"))) {
                top = TopSection::Filters;
                const QString rest = line.mid(8).trimmed();
                if (!rest.isEmpty() && !isBlockScalarMarker(rest)) {
                    BaseFilterNode leaf;
                    leaf.kind = BaseFilterNode::Kind::Expr;
                    leaf.expr = unquote(rest);
                    def.globalFilters.children.append(std::move(leaf));
                } else {
                    filterStack.append({0, &def.globalFilters});
                }
            } else if (line.startsWith(QStringLiteral("formulas:"))) {
                top = TopSection::Formulas;
            } else if (line.startsWith(QStringLiteral("views:"))) {
                top = TopSection::Views;
            } else {
                top = TopSection::None;
            }
            continue;
        }

        if (top == TopSection::Filters) {
            handleFilterLine(indent, line);
            continue;
        }

        if (top == TopSection::Formulas) {
            const int colon = line.indexOf(u':');
            if (colon > 0) {
                const QString k = line.left(colon).trimmed();
                const QString v = line.mid(colon + 1).trimmed();
                if (isBlockScalarMarker(v)) {
                    inMultilineBlock = true;
                    multilineBaseIndent = indent;
                    multilineFormulaKey = k;
                    multilineBuf.clear();
                } else if (!k.isEmpty()) {
                    def.formulas.insert(k, unquote(v));
                }
            }
            continue;
        }

        if (top == TopSection::Views) {
            if (line.startsWith(QStringLiteral("- "))
                && (viewBaseIndent < 0 || indent == viewBaseIndent)) {
                viewBaseIndent = indent;
                viewSubIndent = -1;
                def.views.append(BaseViewDef{});
                currentView = &def.views.last();
                sub = ViewSub::None;
                filterStack.clear();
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

            if (viewSubIndent < 0 || indent == viewSubIndent) {
                if (viewSubIndent < 0) {
                    viewSubIndent = indent;
                }
                sub = ViewSub::None;
                filterStack.clear();
                if (line.startsWith(QStringLiteral("filters:"))) {
                    sub = ViewSub::Filters;
                    const QString rest = line.mid(8).trimmed();
                    if (!rest.isEmpty() && !isBlockScalarMarker(rest)) {
                        BaseFilterNode leaf;
                        leaf.kind = BaseFilterNode::Kind::Expr;
                        leaf.expr = unquote(rest);
                        currentView->filters.children.append(std::move(leaf));
                    } else {
                        filterStack.append({indent, &currentView->filters});
                    }
                } else if (line.startsWith(QStringLiteral("order:"))) {
                    sub = ViewSub::Order;
                } else if (line.startsWith(QStringLiteral("sort:"))) {
                    sub = ViewSub::Sort;
                } else if (line.startsWith(QStringLiteral("columnSize:"))) {
                    sub = ViewSub::ColumnSize;
                } else {
                    const int colon = line.indexOf(u':');
                    if (colon > 0) {
                        const QString k = line.left(colon).trimmed();
                        const QString v = unquote(line.mid(colon + 1));
                        if (k == QStringLiteral("type")) {
                            currentView->type = v;
                        } else if (k == QStringLiteral("name")) {
                            currentView->name = v;
                        } else if (k == QStringLiteral("rowHeight")) {
                            currentView->rowHeight = v.toLower();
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

            if (indent > viewSubIndent) {
                if (sub == ViewSub::Filters) {
                    handleFilterLine(indent, line);
                } else if (sub == ViewSub::Order && line.startsWith(QStringLiteral("- "))) {
                    currentView->order << unquote(line.mid(2));
                } else if (sub == ViewSub::ColumnSize) {
                    const int colon = line.indexOf(u':');
                    if (colon > 0) {
                        const QString k = stripNotePrefix(unquote(line.left(colon)));
                        bool ok = false;
                        const int w = unquote(line.mid(colon + 1)).toInt(&ok);
                        if (!k.isEmpty() && ok && w >= 40 && w <= 1200) {
                            currentView->columnSizes.insert(k, w);
                        }
                    }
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

QDate parseFlexibleDate(const QString& raw)
{
    const QString clean = raw.trimmed();
    static const QRegularExpression dateExtractRe(
        QStringLiteral(R"((\d{4})[-/](\d{1,2})(?:[-/](\d{1,2}))?)"));
    const auto m = dateExtractRe.match(clean);
    if (!m.hasMatch()) {
        return {};
    }
    const int y = m.captured(1).toInt();
    const int mo = m.captured(2).toInt();
    const int d = m.captured(3).isEmpty() ? 1 : m.captured(3).toInt();
    return QDate(y, mo, d);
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
        } else if (fmt.at(i) == u'E') {
            out += QString::number(date.dayOfWeek());
            ++i;
        } else if (fmt.at(i) == u'M') {
            out += QString::number(date.month());
            ++i;
        } else if (fmt.at(i) == u'D') {
            out += QString::number(date.day());
            ++i;
        } else {
            out += fmt.at(i);
            ++i;
        }
    }
    return out;
}

double parseDurationDays(const QString& raw)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*([+-]?\d+(?:\.\d+)?)\s*(ms|s|m|h|d|w|M|y)?\s*$)"));
    const auto m = re.match(raw);
    if (!m.hasMatch()) {
        return 0.0;
    }
    const double amount = m.captured(1).toDouble();
    const QString unit = m.captured(2);
    if (unit == QStringLiteral("w")) {
        return amount * 7.0;
    }
    if (unit == QStringLiteral("M")) {
        return amount * 30.0;
    }
    if (unit == QStringLiteral("y")) {
        return amount * 365.0;
    }
    if (unit == QStringLiteral("h")) {
        return amount / 24.0;
    }
    if (unit == QStringLiteral("m")) {
        return amount / 1440.0;
    }
    if (unit == QStringLiteral("s")) {
        return amount / 86400.0;
    }
    return amount;
}

struct BaseValue {
    enum Type { Null, String, Number, Date, DurationDays, Bool };
    Type type = Null;
    QString strVal;
    double numVal = 0.0;
    QDate dateVal;
    bool boolVal = false;

    static BaseValue fromString(const QString& s)
    {
        BaseValue v;
        v.type = String;
        v.strVal = s;
        return v;
    }
    static BaseValue fromNumber(double d)
    {
        BaseValue v;
        v.type = Number;
        v.numVal = d;
        v.strVal = QString::number(d, 'g', 12);
        return v;
    }
    static BaseValue fromDate(const QDate& d)
    {
        BaseValue v;
        v.type = Date;
        v.dateVal = d;
        v.strVal = d.isValid() ? d.toString(QStringLiteral("yyyy-MM-dd")) : QString();
        return v;
    }
    static BaseValue fromDuration(double days)
    {
        BaseValue v;
        v.type = DurationDays;
        v.numVal = days;
        v.strVal = QString::number(days, 'g', 12) + QStringLiteral("d");
        return v;
    }
    static BaseValue fromBool(bool b)
    {
        BaseValue v;
        v.type = Bool;
        v.boolVal = b;
        v.strVal = b ? QStringLiteral("true") : QStringLiteral("false");
        return v;
    }

    QString asString() const
    {
        switch (type) {
        case Null:
            return {};
        case Date:
            return dateVal.isValid() ? dateVal.toString(QStringLiteral("yyyy-MM-dd")) : strVal;
        case Number:
            return QString::number(numVal, 'g', 12);
        case Bool:
            return boolVal ? QStringLiteral("true") : QStringLiteral("false");
        case DurationDays:
        case String:
            return strVal;
        }
        return strVal;
    }

    double asNumber(bool* ok = nullptr) const
    {
        if (type == Number || type == DurationDays) {
            if (ok) {
                *ok = true;
            }
            return numVal;
        }
        if (type == Bool) {
            if (ok) {
                *ok = true;
            }
            return boolVal ? 1.0 : 0.0;
        }
        bool parsed = false;
        const double v = asString().trimmed().toDouble(&parsed);
        if (ok) {
            *ok = parsed;
        }
        return parsed ? v : 0.0;
    }

    QDate asDate() const
    {
        if (type == Date) {
            return dateVal;
        }
        return parseFlexibleDate(asString());
    }

    bool asBool() const
    {
        if (type == Bool) {
            return boolVal;
        }
        if (type == Number || type == DurationDays) {
            return !qFuzzyIsNull(numVal);
        }
        if (type == Date) {
            return dateVal.isValid();
        }
        const QString s = asString().trimmed();
        return !s.isEmpty() && s.compare(QStringLiteral("false"), Qt::CaseInsensitive) != 0;
    }
};

struct EvalNoteContext {
    const INoteRepository* repo = nullptr;
    NoteMeta meta;
    QMap<QString, QString> props;
    QMap<QString, QString> formulas;
    QString vaultRoot;
    QString contextTitle;
    QString contextRelPath;
    QString contextFolder;
    mutable QString cachedCtimeDate;
    mutable bool ctimeChecked = false;
    mutable bool linksLoaded = false;
    mutable QSet<QString> outgoingTargetKeys;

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

    bool hasOutgoingLink(const QString& rawTarget) const
    {
        if (!linksLoaded && repo) {
            linksLoaded = true;
            for (const NoteLink& lnk : repo->getOutgoingLinks(meta.relPath)) {
                const QString t = lnk.targetTitle.trimmed().toLower();
                if (!t.isEmpty()) {
                    outgoingTargetKeys.insert(t);
                    const QString base = QFileInfo(t).completeBaseName();
                    if (!base.isEmpty()) {
                        outgoingTargetKeys.insert(base);
                    }
                }
                if (!lnk.targetPath.isEmpty()) {
                    QString p = lnk.targetPath.trimmed().toLower();
                    if (p.endsWith(QStringLiteral(".md"))) {
                        p.chop(3);
                    }
                    outgoingTargetKeys.insert(p);
                    outgoingTargetKeys.insert(QFileInfo(p).completeBaseName());
                }
            }
        }
        QString needle = rawTarget.trimmed();
        if (needle.startsWith(QStringLiteral("[[")) && needle.endsWith(QStringLiteral("]]"))) {
            needle = needle.mid(2, needle.size() - 4).trimmed();
        }
        needle = needle.section(u'|', 0, 0).section(u'#', 0, 0).trimmed().toLower();
        if (needle.endsWith(QStringLiteral(".md"))) {
            needle.chop(3);
        }
        return !needle.isEmpty() && outgoingTargetKeys.contains(needle);
    }

    QString propValueRaw(const QString& key) const
    {
        const QString clean = stripNotePrefix(key.trimmed());
        if (clean == QStringLiteral("file.name") || clean == QStringLiteral("file.basename")) {
            return meta.title;
        }
        if (clean == QStringLiteral("file.ext")) {
            return QStringLiteral("md");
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

QStringList splitTopLevelArgs(const QString& argsRaw)
{
    QStringList out;
    bool inSingle = false;
    bool inDouble = false;
    int depth = 0;
    int start = 0;
    for (int i = 0; i < argsRaw.size(); ++i) {
        const QChar ch = argsRaw.at(i);
        if (ch == u'\'' && !inDouble) {
            inSingle = !inSingle;
        } else if (ch == u'"' && !inSingle) {
            inDouble = !inDouble;
        } else if (!inSingle && !inDouble) {
            if (ch == u'(') {
                ++depth;
            } else if (ch == u')') {
                --depth;
            } else if (ch == u',' && depth == 0) {
                out << argsRaw.mid(start, i - start).trimmed();
                start = i + 1;
            }
        }
    }
    const QString tail = argsRaw.mid(start).trimmed();
    if (!tail.isEmpty() || !out.isEmpty()) {
        out << tail;
    }
    return out;
}

bool evalSingleExpr(const QString& rawExpr, const EvalNoteContext& ctx, int depth);

// Finds the rightmost top-level binary operator in `ops` (for left-associativity).
int findRightmostTopLevelOp(const QString& expr, const QString& ops, QChar* foundOp)
{
    bool inSingle = false;
    bool inDouble = false;
    bool inRegex = false;
    int depth = 0;
    int bestPos = -1;
    QChar bestOp;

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
                ++depth;
            } else if (ch == u')') {
                --depth;
            } else if (depth == 0 && ops.contains(ch)) {
                if (ch == u'-') {
                    // Distinguish binary subtraction from unary '-' and hyphenated identifiers (e.g. journal-date)
                    if (i == 0) {
                        continue;
                    }
                    int prevIdx = i - 1;
                    while (prevIdx >= 0 && expr.at(prevIdx).isSpace()) {
                        --prevIdx;
                    }
                    if (prevIdx < 0) {
                        continue;
                    }
                    const QChar prev = expr.at(prevIdx);
                    const bool prevEndsValue = (prev == u')' || prev == u'"' || prev == u'\''
                                                || prev.isDigit() || prev.isLetter() || prev == u'_');
                    const bool hasSpaceBefore = expr.at(i - 1).isSpace();
                    const bool hasSpaceAfter = (i + 1 < expr.size() && expr.at(i + 1).isSpace());
                    if (!prevEndsValue) {
                        continue;
                    }
                    // If inside an identifier with no whitespace on either side (like journal-date), do not split
                    if ((prev.isLetter() || prev == u'_') && !hasSpaceBefore && !hasSpaceAfter) {
                        continue;
                    }
                }
                bestPos = i;
                bestOp = ch;
            }
        }
    }
    if (bestPos > 0 && foundOp) {
        *foundOp = bestOp;
    }
    return bestPos;
}

BaseValue evalTypedExpr(const QString& rawExpr, const EvalNoteContext& ctx, int depth = 0)
{
    if (depth > 8) {
        return {};
    }
    const QString expr = stripOuterParens(rawExpr);
    if (expr.isEmpty()) {
        return {};
    }

    // 1. Binary '+' / '-' (lowest arithmetic/concat precedence)
    QChar addOp;
    const int addPos = findRightmostTopLevelOp(expr, QStringLiteral("+-"), &addOp);
    if (addPos > 0) {
        const BaseValue lhs = evalTypedExpr(expr.left(addPos), ctx, depth + 1);
        const BaseValue rhs = evalTypedExpr(expr.mid(addPos + 1), ctx, depth + 1);
        if (addOp == u'+') {
            if (lhs.type == BaseValue::Date && rhs.type == BaseValue::DurationDays) {
                return BaseValue::fromDate(lhs.dateVal.addDays(qRound(rhs.numVal)));
            }
            if (lhs.type == BaseValue::DurationDays && rhs.type == BaseValue::Date) {
                return BaseValue::fromDate(rhs.dateVal.addDays(qRound(lhs.numVal)));
            }
            if (lhs.type == BaseValue::Number && rhs.type == BaseValue::Number) {
                return BaseValue::fromNumber(lhs.numVal + rhs.numVal);
            }
            if (lhs.type == BaseValue::DurationDays && rhs.type == BaseValue::DurationDays) {
                return BaseValue::fromDuration(lhs.numVal + rhs.numVal);
            }
            return BaseValue::fromString(lhs.asString() + rhs.asString());
        }
        // '-'
        if (lhs.type == BaseValue::Date && rhs.type == BaseValue::DurationDays) {
            return BaseValue::fromDate(lhs.dateVal.addDays(-qRound(rhs.numVal)));
        }
        if (lhs.type == BaseValue::Date && rhs.type == BaseValue::Date) {
            return BaseValue::fromDuration(static_cast<double>(rhs.dateVal.daysTo(lhs.dateVal)));
        }
        if (lhs.type == BaseValue::DurationDays && rhs.type == BaseValue::DurationDays) {
            return BaseValue::fromDuration(lhs.numVal - rhs.numVal);
        }
        bool okA = false;
        bool okB = false;
        const double a = lhs.asNumber(&okA);
        const double b = rhs.asNumber(&okB);
        if (okA && okB) {
            return BaseValue::fromNumber(a - b);
        }
        return {};
    }

    // 2. Binary '*' / '/'
    QChar mulOp;
    const int mulPos = findRightmostTopLevelOp(expr, QStringLiteral("*/"), &mulOp);
    if (mulPos > 0) {
        const BaseValue lhs = evalTypedExpr(expr.left(mulPos), ctx, depth + 1);
        const BaseValue rhs = evalTypedExpr(expr.mid(mulPos + 1), ctx, depth + 1);
        if (mulOp == u'*') {
            if (lhs.type == BaseValue::DurationDays) {
                return BaseValue::fromDuration(lhs.numVal * rhs.asNumber());
            }
            if (rhs.type == BaseValue::DurationDays) {
                return BaseValue::fromDuration(lhs.asNumber() * rhs.numVal);
            }
            return BaseValue::fromNumber(lhs.asNumber() * rhs.asNumber());
        }
        const double denom = rhs.asNumber();
        if (qFuzzyIsNull(denom)) {
            return BaseValue::fromNumber(0.0);
        }
        if (lhs.type == BaseValue::DurationDays) {
            return BaseValue::fromDuration(lhs.numVal / denom);
        }
        return BaseValue::fromNumber(lhs.asNumber() / denom);
    }

    // 3. Quoted literal
    if (expr.size() >= 2
        && ((expr.front() == u'\'' && expr.back() == u'\'')
            || (expr.front() == u'"' && expr.back() == u'"'))) {
        return BaseValue::fromString(expr.mid(1, expr.size() - 2));
    }

    // 4. Numeric literal
    {
        bool okNum = false;
        const double d = expr.toDouble(&okNum);
        if (okNum) {
            return BaseValue::fromNumber(d);
        }
    }

    // 5. Boolean literals
    if (expr == QStringLiteral("true")) {
        return BaseValue::fromBool(true);
    }
    if (expr == QStringLiteral("false")) {
        return BaseValue::fromBool(false);
    }

    // 6. Function or trailing method call: fn(...) or <recv>.method(...)
    if (expr.endsWith(u')')) {
        int parenDepth = 0;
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
                    ++parenDepth;
                } else if (ch == u'(') {
                    --parenDepth;
                    if (parenDepth == 0) {
                        openParen = i;
                        break;
                    }
                }
            }
        }
        if (openParen > 0) {
            const QString prefix = expr.left(openParen).trimmed();
            const QString argsRaw = expr.mid(openParen + 1, expr.size() - openParen - 2).trimmed();

            if (prefix == QStringLiteral("now") || prefix == QStringLiteral("today")) {
                return BaseValue::fromDate(QDate::currentDate());
            }
            if (prefix == QStringLiteral("number")) {
                const BaseValue v = evalTypedExpr(argsRaw, ctx, depth + 1);
                return BaseValue::fromNumber(v.asNumber());
            }
            if (prefix == QStringLiteral("duration")) {
                const BaseValue v = evalTypedExpr(argsRaw, ctx, depth + 1);
                return BaseValue::fromDuration(parseDurationDays(v.asString()));
            }
            if (prefix == QStringLiteral("if")) {
                const QStringList args = splitTopLevelArgs(argsRaw);
                if (args.size() >= 2) {
                    const bool cond = evalSingleExpr(args.at(0), ctx, depth + 1);
                    if (cond) {
                        return evalTypedExpr(args.at(1), ctx, depth + 1);
                    }
                    return args.size() >= 3 ? evalTypedExpr(args.at(2), ctx, depth + 1) : BaseValue{};
                }
            }
            if (prefix == QStringLiteral("date")) {
                if (argsRaw == QStringLiteral("file.ctime")) {
                    return BaseValue::fromDate(
                        QDate::fromString(ctx.ctimeDateStr(), QStringLiteral("yyyy-MM-dd")));
                }
                if (argsRaw == QStringLiteral("file.mtime")) {
                    const QDate md = ctx.meta.mtimeMs > 0
                        ? QDateTime::fromMSecsSinceEpoch(ctx.meta.mtimeMs).date()
                        : QDate();
                    return BaseValue::fromDate(md);
                }
                const BaseValue inner = evalTypedExpr(argsRaw, ctx, depth + 1);
                const QDate d = inner.asDate();
                return d.isValid() ? BaseValue::fromDate(d) : inner;
            }

            const int dot = prefix.lastIndexOf(u'.');
            if (dot > 0) {
                const QString recvExpr = prefix.left(dot).trimmed();
                const QString method = prefix.mid(dot + 1).trimmed();

                if (method == QStringLiteral("format")) {
                    const QString fmt = evalTypedExpr(argsRaw, ctx, depth + 1).asString();
                    const QDate d = evalTypedExpr(recvExpr, ctx, depth + 1).asDate();
                    return BaseValue::fromString(formatObsidianDate(d, fmt));
                }
                if (method == QStringLiteral("slice")) {
                    const QString base = evalTypedExpr(recvExpr, ctx, depth + 1).asString();
                    const QStringList sliceArgs = splitTopLevelArgs(argsRaw);
                    if (sliceArgs.isEmpty()) {
                        return BaseValue::fromString(base);
                    }
                    const int len = base.size();
                    int s = static_cast<int>(evalTypedExpr(sliceArgs.at(0), ctx, depth + 1).asNumber());
                    if (s < 0) {
                        s = qMax(0, len + s);
                    }
                    s = qBound(0, s, len);
                    int e = len;
                    if (sliceArgs.size() >= 2) {
                        e = static_cast<int>(evalTypedExpr(sliceArgs.at(1), ctx, depth + 1).asNumber());
                        if (e < 0) {
                            e = qMax(0, len + e);
                        }
                        e = qBound(0, e, len);
                    }
                    return BaseValue::fromString(e <= s ? QString() : base.mid(s, e - s));
                }
                if (method == QStringLiteral("lower") || method == QStringLiteral("toLowerCase")) {
                    return BaseValue::fromString(
                        evalTypedExpr(recvExpr, ctx, depth + 1).asString().toLower());
                }
                if (method == QStringLiteral("upper") || method == QStringLiteral("toUpperCase")) {
                    return BaseValue::fromString(
                        evalTypedExpr(recvExpr, ctx, depth + 1).asString().toUpper());
                }
                if (method == QStringLiteral("trim")) {
                    return BaseValue::fromString(
                        evalTypedExpr(recvExpr, ctx, depth + 1).asString().trimmed());
                }
                if (method == QStringLiteral("replace")) {
                    const QStringList args = splitTopLevelArgs(argsRaw);
                    QString s = evalTypedExpr(recvExpr, ctx, depth + 1).asString();
                    if (args.size() >= 2) {
                        const QString from = evalTypedExpr(args.at(0), ctx, depth + 1).asString();
                        const QString to = evalTypedExpr(args.at(1), ctx, depth + 1).asString();
                        if (!from.isEmpty()) {
                            s.replace(from, to);
                        }
                    }
                    return BaseValue::fromString(s);
                }
                if (method == QStringLiteral("startsWith") || method == QStringLiteral("endsWith")
                    || method == QStringLiteral("contains") || method == QStringLiteral("isEmpty")
                    || method == QStringLiteral("containsAny") || method == QStringLiteral("containsAll")
                    || method == QStringLiteral("hasTag") || method == QStringLiteral("hasLink")
                    || method == QStringLiteral("matches")) {
                    return BaseValue::fromBool(evalSingleExpr(expr, ctx, depth + 1));
                }
            }
        }
    }

    // 7. Formula property: formula.<name>
    const QString clean = stripNotePrefix(expr);
    if (clean.startsWith(QStringLiteral("formula."))) {
        const QString fName = clean.mid(8).trimmed();
        if (ctx.formulas.contains(fName)) {
            return evalTypedExpr(ctx.formulas.value(fName), ctx, depth + 1);
        }
        return {};
    }

    // 8. Note / File property lookup
    return BaseValue::fromString(ctx.propValueRaw(expr));
}

bool evalSingleExpr(const QString& rawExpr, const EvalNoteContext& ctx, int depth)
{
    if (depth > 12) {
        return false;
    }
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
            if (evalSingleExpr(p, ctx, depth + 1)) {
                return true;
            }
        }
        return false;
    }

    const QStringList andParts = splitTopLevelLogical(QStringLiteral("&&"));
    if (!andParts.isEmpty()) {
        for (const QString& p : andParts) {
            if (!evalSingleExpr(p, ctx, depth + 1)) {
                return false;
            }
        }
        return true;
    }

    bool negate = false;
    while (expr.startsWith(u'!')) {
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
            const BaseValue lhsV = evalTypedExpr(expr.left(opPos), ctx, depth + 1);
            const BaseValue rhsV = evalTypedExpr(expr.mid(opPos + opTok.size()), ctx, depth + 1);
            const QString lhsVal = lhsV.asString().trimmed();
            const QString rhsVal = rhsV.asString().trimmed();

            if (opTok == QStringLiteral("==")) {
                return finish(lhsVal.compare(rhsVal, Qt::CaseInsensitive) == 0);
            }
            if (opTok == QStringLiteral("!=")) {
                return finish(lhsVal.compare(rhsVal, Qt::CaseInsensitive) != 0);
            }
            bool okA = false;
            bool okB = false;
            const double numA = lhsV.asNumber(&okA);
            const double numB = rhsV.asNumber(&okB);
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
                const QString target = evalTypedExpr(argExpr, ctx, depth + 1).asString();
                const QRegularExpression re(pattern);
                return finish(re.isValid() && re.match(target).hasMatch());
            }
        }
    }

    // 3. Method calls: receiver.method(arg1, ...)
    if (expr.endsWith(u')')) {
        int parenDepth = 0;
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
                    ++parenDepth;
                } else if (ch == u'(') {
                    --parenDepth;
                    if (parenDepth == 0) {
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
                const QStringList args = splitTopLevelArgs(argRaw);
                const QString arg0 = args.isEmpty()
                    ? QString()
                    : evalTypedExpr(args.first(), ctx, depth + 1).asString();

                if (recv == QStringLiteral("file") && method == QStringLiteral("hasTag")) {
                    for (const QString& rawA : args) {
                        QString cleanTag = evalTypedExpr(rawA, ctx, depth + 1).asString().trimmed();
                        if (cleanTag.startsWith(u'#')) {
                            cleanTag.remove(0, 1);
                        }
                        for (const QString& t : ctx.meta.tags) {
                            if (t.compare(cleanTag, Qt::CaseInsensitive) == 0) {
                                return finish(true);
                            }
                        }
                    }
                    return finish(false);
                }

                if (recv == QStringLiteral("file") && method == QStringLiteral("hasLink")) {
                    for (const QString& rawA : args) {
                        const QString target = evalTypedExpr(rawA, ctx, depth + 1).asString();
                        if (ctx.hasOutgoingLink(target)) {
                            return finish(true);
                        }
                    }
                    return finish(false);
                }

                const QString val = evalTypedExpr(recv, ctx, depth + 1).asString();
                if (method == QStringLiteral("startsWith")) {
                    QString prefixStr = arg0;
                    if (prefixStr.endsWith(u'/')) {
                        prefixStr.chop(1);
                    }
                    return finish(!prefixStr.isEmpty()
                                  && (val == prefixStr || val.startsWith(prefixStr + u'/')));
                }
                if (method == QStringLiteral("endsWith")) {
                    return finish(!arg0.isEmpty() && val.endsWith(arg0, Qt::CaseInsensitive));
                }
                if (method == QStringLiteral("contains")) {
                    return finish(!arg0.isEmpty() && val.contains(arg0, Qt::CaseInsensitive));
                }
                if (method == QStringLiteral("containsAny")) {
                    for (const QString& rawA : args) {
                        const QString needle = evalTypedExpr(rawA, ctx, depth + 1).asString();
                        if (!needle.isEmpty() && val.contains(needle, Qt::CaseInsensitive)) {
                            return finish(true);
                        }
                    }
                    return finish(false);
                }
                if (method == QStringLiteral("containsAll")) {
                    if (args.isEmpty()) {
                        return finish(false);
                    }
                    for (const QString& rawA : args) {
                        const QString needle = evalTypedExpr(rawA, ctx, depth + 1).asString();
                        if (needle.isEmpty() || !val.contains(needle, Qt::CaseInsensitive)) {
                            return finish(false);
                        }
                    }
                    return finish(true);
                }
                if (method == QStringLiteral("isEmpty")) {
                    return finish(val.trimmed().isEmpty());
                }
            }
        }
    }

    // 4. Bare truthy value / boolean property (e.g. `完成` or `formula.done`)
    const BaseValue val = evalTypedExpr(expr, ctx, depth + 1);
    return finish(val.asBool());
}

bool evalFilterNode(const BaseFilterNode& node, const EvalNoteContext& ctx)
{
    switch (node.kind) {
    case BaseFilterNode::Kind::Expr:
        return evalSingleExpr(node.expr, ctx, 0);
    case BaseFilterNode::Kind::And:
        for (const BaseFilterNode& child : node.children) {
            if (!evalFilterNode(child, ctx)) {
                return false;
            }
        }
        return true;
    case BaseFilterNode::Kind::Or:
        if (node.children.isEmpty()) {
            return true;
        }
        for (const BaseFilterNode& child : node.children) {
            if (evalFilterNode(child, ctx)) {
                return true;
            }
        }
        return false;
    case BaseFilterNode::Kind::Not:
        for (const BaseFilterNode& child : node.children) {
            if (evalFilterNode(child, ctx)) {
                return false;
            }
        }
        return true;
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
    if (clean == QStringLiteral("file.ctime")) {
        return QStringLiteral("创建时间");
    }
    if (clean.startsWith(QStringLiteral("formula."))) {
        return clean.mid(8);
    }
    return clean;
}

QString cellDisplayValue(const QString& col, const EvalNoteContext& ctx)
{
    const QString clean = stripNotePrefix(col.trimmed());
    if (clean.startsWith(QStringLiteral("formula."))) {
        return evalTypedExpr(clean, ctx, 0).asString();
    }
    return ctx.propValueRaw(clean);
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
    result.rowHeight = activeView.rowHeight;

    QStringList orderCols = activeView.order;
    if (orderCols.isEmpty()) {
        orderCols = {QStringLiteral("file.name"), QStringLiteral("file.folder")};
    }
    for (const QString& col : orderCols) {
        result.columns << columnHeaderLabel(col);
        const QString cleanCol = stripNotePrefix(col.trimmed());
        result.columnWidths << activeView.columnSizes.value(cleanCol, 0);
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
        ctx.repo = &repo;
        ctx.meta = meta;
        ctx.props = allProps.value(meta.relPath);
        ctx.formulas = def.formulas;
        ctx.vaultRoot = vaultRoot;
        ctx.contextTitle = contextTitle;
        ctx.contextRelPath = contextNoteRelPath;
        ctx.contextFolder = contextFolder;
        if (evalFilterNode(def.globalFilters, ctx) && evalFilterNode(activeView.filters, ctx)) {
            matched.append(std::move(ctx));
        }
    }

    if (!activeView.sort.isEmpty()) {
        std::sort(matched.begin(), matched.end(),
                  [&activeView](const EvalNoteContext& a, const EvalNoteContext& b) {
                      for (const BaseSortRule& rule : activeView.sort) {
                          const int cmp = compareValues(cellDisplayValue(rule.property, a),
                                                        cellDisplayValue(rule.property, b));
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
            row << cellDisplayValue(col, ctx);
        }
        result.rows.append(std::move(row));
        result.rowPaths.append(ctx.meta.relPath);
        result.rowImages.append(activeView.imageProperty.isEmpty()
                                    ? QString()
                                    : cellDisplayValue(activeView.imageProperty, ctx).trimmed());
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
