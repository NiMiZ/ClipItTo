#include "NearMatch.h"

#include <QChar>

#include <algorithm>
#include <array>

namespace clipitto::nearmatch {

bool containsNear(QStringView text, QStringView word, int maxEdits)
{
    const qsizetype m = word.size();
    if (m == 0 || m > kMaxWordChars || maxEdits < 0) {
        return false;
    }
    std::array<char16_t, kMaxWordChars> pattern{};
    for (qsizetype i = 0; i < m; ++i) {
        pattern[size_t(i)] = word[i].toLower().unicode();
    }
    // One column per character of the text: cell i is the fewest mistakes with which the first i characters of the word
    // end at this place in the text. Cell 0 stays 0: a match may start anywhere. Two columns back are kept for the swap.
    using Column = std::array<int, kMaxWordChars + 1>;
    Column twoBack{};
    Column oneBack{};
    Column now{};
    for (qsizetype i = 0; i <= m; ++i) {
        oneBack[size_t(i)] = int(i);
    }
    char16_t before = 0;
    for (qsizetype j = 0; j < text.size(); ++j) {
        const char16_t c = text[j].toLower().unicode();
        now[0] = 0;
        for (qsizetype i = 1; i <= m; ++i) {
            const size_t k = size_t(i);
            const char16_t p = pattern[k - 1];
            int best = std::min({oneBack[k] + 1, now[k - 1] + 1, oneBack[k - 1] + (p == c ? 0 : 1)});
            if (i > 1 && j > 0 && p == before && pattern[k - 2] == c) {
                best = std::min(best, twoBack[k - 2] + 1);
            }
            now[k] = best;
        }
        if (now[size_t(m)] <= maxEdits) {
            return true;
        }
        twoBack = oneBack;
        oneBack = now;
        before = c;
    }
    return false;
}

} // namespace clipitto::nearmatch
