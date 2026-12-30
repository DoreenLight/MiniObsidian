#include "data/SqliteNoteRepository.h"
#include "MarkdownRewrite.h"

#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <algorithm>

namespace miniobsidian {
namespace {
QString escaped(QString text)
{
    return text.replace("!", "!!").replace("%", "!%").replace("_", "!_");
}

// Core normally supplies structured terms. Support raw-only callers of the v2/v3 API too.
SearchQuerySpec normalized(SearchQuerySpec spec)
{
    if (spec.includeTerms.isEmpty() && spec.excludeTerms.isEmpty() && spec.pathPrefix.isEmpty()
        && spec.titleFilter.isEmpty() && spec.tagFilters.isEmpty() && spec.propertyFilters.isEmpty()
        && spec.excludedPropertyFilters.isEmpty()) {
        static const QRegularExpression token(R"rx((?:-?\[[^\]]*\]|[^"\[\s]+|"[^"]*")+)rx");
        auto tokens = token.globalMatch(spec.rawQuery);
        while (tokens.hasNext()) {
            const auto part = tokens.next().captured();
            const bool negBracket = part.startsWith(QStringLiteral("-[")) && part.endsWith(']');
            if ((part.startsWith('[') && part.endsWith(']') && part.size() >= 3) || negBracket) {
                const int offset = negBracket ? 2 : 1;
                const auto inner = part.mid(offset, part.size() - offset - 1).trimmed();
                const int asciiColon = inner.indexOf(':');
                const int fullColon = inner.indexOf(QChar(0xFF1A));
                const int colon = (asciiColon > 0 && (fullColon <= 0 || asciiColon < fullColon))
                    ? asciiColon
                    : fullColon;
                const auto key = (colon > 0 ? inner.left(colon) : inner).trimmed();
                auto val = (colon > 0 ? inner.mid(colon + 1) : QString()).trimmed();
                if (val.size() >= 2 && ((val.startsWith('"') && val.endsWith('"'))
                                        || (val.startsWith('\'') && val.endsWith('\'')))) {
                    val = val.mid(1, val.size() - 2);
                }
                if (!key.isEmpty()) {
                    if (negBracket) {
                        spec.excludedPropertyFilters.append(qMakePair(key, val));
                    } else {
                        spec.propertyFilters.append(qMakePair(key, val));
                    }
                }
                continue;
            }
            if (!part.startsWith('-') && part.startsWith('/') && part.endsWith('/') && part.size() >= 3) {
                spec.includeTerms << part.mid(1, part.size() - 2);
                spec.useRegex = true;
                continue;
            }
            const auto value = part.section(':', 1).remove('"');
            if (part.startsWith("tag:"))
                spec.tagFilters << value;
            else if (part.startsWith("path:"))
                spec.pathPrefix = value;
            else if (part.startsWith("title:"))
                spec.titleFilter = value;
            else if (part.startsWith('-'))
                spec.excludeTerms << part.mid(1).remove('"');
            else
                spec.includeTerms << QString(part).remove('"');
        }
    }
    for (auto& tag : spec.tagFilters)
        if (tag.startsWith('#'))
            tag.remove(0, 1);
    for (auto* list : {&spec.includeTerms, &spec.excludeTerms, &spec.tagFilters}) {
        list->removeAll("");
        list->removeDuplicates();
    }
    return spec;
}

void appendPropertyCondition(QStringList& where,
                             QVariantList& args,
                             const QPair<QString, QString>& prop,
                             bool caseSensitive,
                             bool negate)
{
    const QString keyClause = caseSensitive ? QStringLiteral("key=?")
                                            : QStringLiteral("key=? COLLATE NOCASE");
    const QString val = prop.second.trimmed();
    QString valClause;
    QVariantList valArgs;

    if (val.isEmpty()) {
        // Presence check only
    } else if (val.compare(QStringLiteral("empty"), Qt::CaseInsensitive) == 0) {
        // Absent key OR blank value counts as empty; -[key:empty] requires non-empty value.
        const QString nonEmptySql = keyClause + QStringLiteral(" AND trim(value)<>''");
        where << (negate
                      ? QStringLiteral("EXISTS (SELECT 1 FROM note_properties WHERE path=n.path AND %1)").arg(nonEmptySql)
                      : QStringLiteral("NOT EXISTS (SELECT 1 FROM note_properties WHERE path=n.path AND %1)").arg(nonEmptySql));
        args << prop.first;
        return;
    } else if (val.startsWith('=')) {
        const QString exact = val.mid(1).trimmed();
        valClause = caseSensitive ? QStringLiteral("value=?")
                                  : QStringLiteral("value=? COLLATE NOCASE");
        valArgs << exact;
    } else {
        QString op;
        QString rhs;
        for (const QString& candidateOp : {QStringLiteral(">="), QStringLiteral("<="),
                                          QStringLiteral(">"), QStringLiteral("<")}) {
            if (val.startsWith(candidateOp)) {
                op = candidateOp;
                rhs = val.mid(candidateOp.size()).trimmed();
                break;
            }
        }
        if (!op.isEmpty() && !rhs.isEmpty()) {
            bool isNum = false;
            const double numVal = rhs.toDouble(&isNum);
            if (isNum) {
                valClause = QStringLiteral(
                    "(trim(value)<>'' AND (value GLOB '[0-9]*' OR value GLOB '-[0-9]*' OR value GLOB '+[0-9]*' OR value GLOB '.[0-9]*') "
                    "AND CAST(value AS REAL) %1 ?)").arg(op);
                valArgs << numVal;
            } else {
                valClause = caseSensitive
                    ? QStringLiteral("(trim(value)<>'' AND value %1 ?)").arg(op)
                    : QStringLiteral("(trim(value)<>'' AND value %1 ? COLLATE NOCASE)").arg(op);
                valArgs << rhs;
            }
        } else if (caseSensitive) {
            valClause = QStringLiteral("instr(value,?)>0");
            valArgs << val;
        } else {
            valClause = QStringLiteral("value LIKE ? ESCAPE '!'");
            valArgs << (QStringLiteral("%") + escaped(val) + QStringLiteral("%"));
        }
    }

    const QString innerSql = valClause.isEmpty()
        ? keyClause
        : (keyClause + QStringLiteral(" AND ") + valClause);
    where << (negate
                  ? QStringLiteral("NOT EXISTS (SELECT 1 FROM note_properties WHERE path=n.path AND %1)").arg(innerSql)
                  : QStringLiteral("EXISTS (SELECT 1 FROM note_properties WHERE path=n.path AND %1)").arg(innerSql));
    args << prop.first;
    for (const QVariant& va : valArgs) {
        args << va;
    }
}

void collectMatches(SearchHit& hit, const QString& body, const QStringList& terms,
                    Qt::CaseSensitivity sensitivity)
{
    if (terms.isEmpty())
        return;
    hit.snippet = hit.title;
    int number = 0;
    for (auto line : QStringView(body).tokenize(u'\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        qsizetype first = -1, length = 0;
        for (const auto& term : terms) {
            qsizetype pos = 0;
            while ((pos = line.indexOf(term, pos, sensitivity)) >= 0) {
                ++hit.totalMatches;
                if (first < 0 || pos < first) {
                    first = pos;
                    length = term.size();
                }
                pos += term.size();
            }
        }
        if (first >= 0 && hit.matches.size() < 20) {
            if (hit.matches.isEmpty()) {
                const auto start = qMax<qsizetype>(0, first - 36);
                hit.snippet = line.mid(start, first - start + length + 54).toString().simplified();
            }
            hit.matches.append(SearchMatchLine{number, int(first), int(length), line.toString()});
        }
        ++number;
    }
}

void collectRegexMatches(SearchHit& hit, const QString& body, const QVector<QRegularExpression>& regexes)
{
    if (regexes.isEmpty())
        return;
    hit.snippet = hit.title;
    int number = 0;
    for (auto line : QStringView(body).tokenize(u'\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        const QString lineStr = line.toString();
        qsizetype first = -1, length = 0;
        for (const auto& re : regexes) {
            auto it = re.globalMatch(lineStr);
            while (it.hasNext()) {
                const auto m = it.next();
                if (m.capturedLength() <= 0)
                    continue;
                ++hit.totalMatches;
                if (first < 0 || m.capturedStart() < first) {
                    first = m.capturedStart();
                    length = m.capturedLength();
                }
            }
        }
        if (first >= 0 && hit.matches.size() < 20) {
            if (hit.matches.isEmpty()) {
                const auto start = qMax<qsizetype>(0, first - 36);
                hit.snippet = lineStr.mid(start, first - start + length + 54).simplified();
            }
            hit.matches.append(SearchMatchLine{number, int(first), int(length), lineStr});
        }
        ++number;
    }
}

bool execute(QSqlQuery& q, const QString& sql, const QVariantList& args)
{
    if (q.prepare(sql)) {
        for (const auto& arg : args)
            q.addBindValue(arg);
        if (q.exec())
            return true;
    }
    qWarning() << q.lastError().text();
    return false;
}
} // namespace

QVector<SearchHit> SqliteNoteRepository::searchNotes(const QString& input, const QString& tag) const
{
    SearchQuerySpec spec;
    spec.includeTerms << input.trimmed();
    spec.tagFilters << tag;
    return searchNotesAdvanced(spec);
}

QVector<SearchHit> SqliteNoteRepository::searchNotesAdvanced(const SearchQuerySpec& input) const
{
    if (!isOpen())
        return {};
    const auto spec = normalized(input);
    QVector<QRegularExpression> regexes;
    if (spec.useRegex) {
        const auto opts = spec.caseSensitive
            ? QRegularExpression::NoPatternOption
            : QRegularExpression::CaseInsensitiveOption;
        for (const auto& term : spec.includeTerms) {
            QRegularExpression re(term, opts);
            if (!re.isValid())
                return {};
            regexes.append(std::move(re));
        }
    }

    QStringList where, phrases;
    QVariantList args;
    auto contains = [&](const QString& term, bool exclude) {
        const auto pattern = spec.caseSensitive ? term : "%" + escaped(term) + "%";
        const QString test = spec.caseSensitive
            ? "(instr(n.title,?) OR instr(body,?))"
            : "(n.title LIKE ? ESCAPE '!' OR body LIKE ? ESCAPE '!')";
        where << (exclude ? "NOT " + test : test);
        args << pattern << pattern;
    };
    if (!spec.useRegex) {
        for (const auto& term : spec.includeTerms) {
            const bool useFts = term.toUcs4().size() >= 3;
            if (useFts)
                phrases << "\"" + QString(term).replace("\"", "\"\"") + "\"";
            if (!useFts || spec.caseSensitive)
                contains(term, false);
        }
        if (!phrases.isEmpty()) {
            where << "notes_fts MATCH ?";
            args << phrases.join(" AND ");
        }
    }
    for (const auto& term : spec.excludeTerms)
        contains(term, true);
    for (const auto& tag : spec.tagFilters) {
        where << "EXISTS (SELECT 1 FROM tags WHERE path=n.path AND tag=?)";
        args << tag;
    }
    for (const auto& prop : spec.propertyFilters) {
        appendPropertyCondition(where, args, prop, spec.caseSensitive, false);
    }
    for (const auto& prop : spec.excludedPropertyFilters) {
        appendPropertyCondition(where, args, prop, spec.caseSensitive, true);
    }
    if (!spec.pathPrefix.isEmpty()) {
        where << (spec.caseSensitive ? "instr(n.path,?)=1" : "n.path LIKE ? ESCAPE '!'");
        args << (spec.caseSensitive ? spec.pathPrefix : escaped(spec.pathPrefix) + "%");
    }
    if (!spec.titleFilter.isEmpty()) {
        where << (spec.caseSensitive ? "instr(n.title,?)" : "n.title LIKE ? ESCAPE '!'");
        args << (spec.caseSensitive ? spec.titleFilter : "%" + escaped(spec.titleFilter) + "%");
    }
    if (where.isEmpty() && regexes.isEmpty())
        return {};

    QString score = phrases.isEmpty() ? "0.0" : "-bm25(notes_fts,10.0,1.0)";
    const auto primary = spec.useRegex ? spec.titleFilter : spec.includeTerms.value(0, spec.titleFilter);
    if (!primary.isEmpty()) {
        score += spec.caseSensitive
            ? " + CASE WHEN n.title=? THEN 100 WHEN instr(n.title,?)=1 THEN 30 WHEN instr(n.title,?) THEN 20 ELSE 0 END"
            : " + CASE WHEN n.title=? COLLATE NOCASE THEN 100 WHEN n.title LIKE ? ESCAPE '!' THEN 30 "
              "WHEN n.title LIKE ? ESCAPE '!' THEN 20 ELSE 0 END";
        args.prepend(spec.caseSensitive ? primary : "%" + escaped(primary) + "%");
        args.prepend(spec.caseSensitive ? primary : escaped(primary) + "%");
        args.prepend(primary);
    }
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    const QString whereClause = where.isEmpty() ? QStringLiteral("1=1") : where.join(" AND ");
    const auto sql = "SELECT n.path,n.title,n.summary,body,"
                     "(SELECT group_concat(tag,char(31)) FROM tags WHERE path=n.path),"
        + score + " AS score FROM notes_fts JOIN notes n ON n.id=notes_fts.rowid WHERE "
        + whereClause + " ORDER BY score DESC,n.path";
    if (!execute(q, sql, args))
        return {};
    QVector<SearchHit> hits;
    while (q.next()) {
        const QString title = q.value(1).toString();
        const QString body = q.value(3).toString();
        if (spec.useRegex && !regexes.isEmpty()) {
            bool matchedAll = true;
            for (const auto& re : regexes) {
                if (!re.match(title).hasMatch() && !re.match(body).hasMatch()) {
                    matchedAll = false;
                    break;
                }
            }
            if (!matchedAll)
                continue;
        }
        SearchHit hit{q.value(0).toString(), title, q.value(2).toString(),
                      q.value(4).toString().split(QChar(31), Qt::SkipEmptyParts), q.value(5).toDouble()};
        if (spec.useRegex) {
            collectRegexMatches(hit, body, regexes);
        } else {
            collectMatches(hit, body, spec.includeTerms,
                           spec.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive);
        }
        hits.append(std::move(hit));
    }
    return hits;
}

QVector<UnlinkedMention> SqliteNoteRepository::findUnlinkedMentions(const QString& path, int limit) const
{
    if (!isOpen() || limit <= 0)
        return {};
    QSqlQuery names(m_db);
    if (!execute(names, "SELECT title FROM notes WHERE path=? UNION SELECT alias FROM note_aliases WHERE path=?",
                 {path, path}))
        return {};
    QStringList terms;
    while (names.next())
        terms << names.value(0).toString();
    if (terms.isEmpty())
        return {};
    std::sort(terms.begin(), terms.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
    QStringList conditions, alternatives;
    QVariantList args{path};
    for (const auto& term : terms) {
        conditions << "body LIKE ? ESCAPE '!'";
        args << "%" + escaped(term) + "%";
        // Chinese prose has no separating whitespace. Guard ASCII identifiers only.
        auto pattern = QRegularExpression::escape(term);
        static const QRegularExpression word("[a-zA-Z0-9_]");
        if (word.match(term.left(1)).hasMatch())
            pattern.prepend("(?<![a-zA-Z0-9_])");
        if (word.match(term.right(1)).hasMatch())
            pattern.append("(?![a-zA-Z0-9_])");
        alternatives << pattern;
    }
    QSqlQuery q(m_db);
    if (!execute(q, "SELECT n.path,n.title,body FROM notes_fts JOIN notes n ON n.id=notes_fts.rowid "
                    "WHERE n.path<>? AND (" + conditions.join(" OR ") + ") ORDER BY n.path", args))
        return {};
    const QRegularExpression pattern(alternatives.join('|'), QRegularExpression::CaseInsensitiveOption);
    QVector<UnlinkedMention> result;
    while (q.next()) {
        const auto body = q.value(2).toString();
        const auto mask = rewrite::proseMask(body);
        const auto lines = body.split('\n');
        int number = 0;
        for (const auto& line : mask.split('\n')) {
            auto matches = pattern.globalMatch(line);
            while (matches.hasNext()) {
                const auto m = matches.next();
                result.append(UnlinkedMention{q.value(0).toString(), q.value(1).toString(), number,
                                              int(m.capturedStart()), int(m.capturedLength()), m.captured(),
                                              lines.at(number).trimmed()});
                if (result.size() == limit)
                    return result;
            }
            ++number;
        }
    }
    return result;
}
} // namespace miniobsidian
