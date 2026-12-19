#pragma once

#include <QStringView>

namespace clipitto::nearmatch {

// Search that forgives a typing mistake: whether `text` holds a stretch that is `word` with at most `maxEdits` mistakes
// (a wrong, a missing or an extra character, or two neighbours swapped, each count as one). Case is ignored.
// `word` is at most kMaxWordChars long; a longer one never matches here.
constexpr int kMaxWordChars = 32;
bool containsNear(QStringView text, QStringView word, int maxEdits);

// How many mistakes a word of this length is forgiven: none under 5 characters (too many other words are one letter
// away), one up to 8, two from 9.
constexpr int editsAllowed(qsizetype wordLength)
{
    return wordLength < 5 || wordLength > kMaxWordChars ? 0 : wordLength < 9 ? 1 : 2;
}

} // namespace clipitto::nearmatch
