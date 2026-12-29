#pragma once

#include <QChar>
#include <QString>

namespace miniobsidian {

// Case-insensitive subsequence score used by Ctrl+O and the [[ popup.
// Returns 0 when the needle is not a subsequence of the haystack, otherwise a
// positive score that rewards word starts, consecutive runs and prefix hits.
inline int fuzzyScore(const QString& needle, const QString& haystack)
{
    if (needle.isEmpty()) {
        return 1;
    }
    if (haystack.isEmpty()) {
        return 0;
    }

    const QString loweredNeedle = needle.toCaseFolded();
    const QString lowered = haystack.toCaseFolded();

    int score = 0;
    int hayIndex = 0;
    int streak = 0;
    int lastMatch = -2;

    for (const QChar character : loweredNeedle) {
        if (character.isSpace()) {
            continue;
        }
        bool matched = false;
        while (hayIndex < lowered.size()) {
            const QChar candidate = lowered.at(hayIndex);
            ++hayIndex;
            if (candidate != character) {
                continue;
            }
            matched = true;
            score += 10;
            if (hayIndex == 1) {
                score += 18;
            } else {
                const QChar previous = lowered.at(hayIndex - 2);
                if (previous == QLatin1Char('/') || previous == QLatin1Char('-')
                    || previous == QLatin1Char('_') || previous == QLatin1Char(' ')
                    || previous == QLatin1Char('.')) {
                    score += 12;
                }
            }
            if (hayIndex - 1 == lastMatch + 1) {
                ++streak;
                score += 6 + streak * 2;
            } else {
                streak = 0;
                score -= qMin(8, hayIndex - 1 - (lastMatch + 1));
            }
            lastMatch = hayIndex - 1;
            break;
        }
        if (!matched) {
            return 0;
        }
    }

    if (lowered.startsWith(loweredNeedle)) {
        score += 40;
    }
    score -= lowered.size() / 8;
    return qMax(1, score);
}

} // namespace miniobsidian
