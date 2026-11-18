// Spell-suggestion helpers shared by the compiler, VM, and LSP diagnostic
// paths. Used to turn bare "unknown name" errors into guiding errors
// ("did you mean 'x'?") whenever a close candidate exists in the same
// symbol space.
#ifndef AL_COMMON_SPELL_H_
#define AL_COMMON_SPELL_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace al {

// Optimal-string-alignment Damerau-Levenshtein distance (adjacent
// transpositions counted, no self-referential repeats).
inline int EditDistance(const std::string &a, const std::string &b) {
  const size_t n = a.size();
  const size_t m = b.size();
  if (n == 0) {
    return static_cast<int>(m);
  }
  if (m == 0) {
    return static_cast<int>(n);
  }
  // Flat (n+1) x (m+1) matrix; row-by-row is enough for OSA.
  static constexpr int kMaxLen = 64;
  if (n > static_cast<size_t>(kMaxLen) || m > static_cast<size_t>(kMaxLen)) {
    // Long names: fall back to a cheap prefix check below via large distance.
    return a.compare(0, 8, b, 0, 8) == 0 ? kMaxLen : kMaxLen * 2;
  }
  int dist[kMaxLen + 1][kMaxLen + 1];
  for (size_t i = 0; i <= n; ++i) {
    dist[i][0] = static_cast<int>(i);
  }
  for (size_t j = 0; j <= m; ++j) {
    dist[0][j] = static_cast<int>(j);
  }
  for (size_t i = 1; i <= n; ++i) {
    for (size_t j = 1; j <= m; ++j) {
      const int substitution = dist[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      int best = std::min(std::min(dist[i - 1][j] + 1, dist[i][j - 1] + 1), substitution);
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
        best = std::min(best, dist[i - 2][j - 2] + 1);
      }
      dist[i][j] = best;
    }
  }
  return dist[n][m];
}

// Case-insensitive prefix relationship used to catch case-variant and
// truncated spellings ("Str" vs "str", "getTerm" vs "getTermSize").
inline bool IsPrefixFold(const std::string &shorter, const std::string &longer) {
  if (shorter.size() < 3 || longer.size() < shorter.size()) {
    return false;
  }
  for (size_t i = 0; i < shorter.size(); ++i) {
    if (tolower(static_cast<unsigned char>(shorter[i])) != tolower(static_cast<unsigned char>(longer[i]))) {
      return false;
    }
  }
  return true;
}

// Returns the closest candidate worth suggesting, or "" when nothing is
// close enough. Case-insensitive equality always wins (name variants like
// 'Int' vs 'int'); otherwise the distance threshold scales with length so
// short names stay quiet (no noisy one-edit suggestions for 'x' vs 'y').
inline std::string SuggestName(const std::string &input, const std::vector<std::string> &candidates) {
  if (input.empty()) {
    return "";
  }
  std::string lowerInput;
  lowerInput.reserve(input.size());
  for (char c : input) {
    lowerInput += static_cast<char>(tolower(static_cast<unsigned char>(c)));
  }
  std::string best;
  int bestDist = INT32_MAX;
  for (const auto &candidate : candidates) {
    if (candidate.empty() || candidate == input) {
      continue;
    }
    std::string lowerCandidate;
    lowerCandidate.reserve(candidate.size());
    for (char c : candidate) {
      lowerCandidate += static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }
    if (lowerCandidate == lowerInput) {
      return candidate;  // Case variant: always the strongest signal.
    }
    int d = EditDistance(input, candidate);
    if ((IsPrefixFold(input, candidate) || IsPrefixFold(candidate, input)) && d > 2) {
      d = 2;  // A solid prefix match is worth suggesting at the 2-edit tier.
    }
    const int threshold = input.size() >= 5 ? 2 : (input.size() >= 3 ? 1 : 0);
    if (d <= threshold && d < bestDist) {
      best = candidate;
      bestDist = d;
    }
  }
  return best;
}

// Build a candidate vector from a C array of C strings (the method-name
// tables). Explicit helper so call sites don't fall into the
// initializer-list trap of '{std::begin(x), std::end(x)}' constructing a
// two-element vector of pointers.
template <size_t N>
inline std::vector<std::string> CandidatesFrom(const char *const (&arr)[N]) {
  return std::vector<std::string>(std::begin(arr), std::end(arr));
}

// Appends the guiding suffix when a suggestion exists; returns the base
// message unchanged otherwise (call sites keep a single message assembly).
inline std::string AppendSuggestion(const std::string &base, const std::string &suggestion) {
  if (suggestion.empty()) {
    return base;
  }
  return base + " -- did you mean '" + suggestion + "'?";
}

}  // namespace al

#endif  // AL_COMMON_SPELL_H_
