// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_rewrite_style.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>

#include "chrome/browser/molt_ai/voice/spoken_text.h"

namespace molt_ai {
namespace voice {

namespace {

std::vector<std::string> Words(std::string_view folded) {
  std::vector<std::string> words;
  std::string word;
  for (char c : folded) {
    if (c == ' ' || c == ',' || c == '.' || c == '!' || c == '?') {
      if (!word.empty()) {
        words.push_back(std::move(word));
        word.clear();
      }
    } else {
      word.push_back(c);
    }
  }
  if (!word.empty()) {
    words.push_back(std::move(word));
  }
  return words;
}

bool HasAny(const std::vector<std::string>& words,
            std::initializer_list<std::string_view> wanted) {
  return std::any_of(words.begin(), words.end(), [&](const std::string& w) {
    return std::find(wanted.begin(), wanted.end(), w) != wanted.end();
  });
}

}  // namespace

RewriteStyle RewriteStyleFor(std::string_view heard) {
  const std::vector<std::string> words = Words(FoldForComparison(heard));
  // Spelling and grammar first: "fix the spelling and make it shorter" is
  // still a rewrite of its words.
  if (HasAny(words,
             {"grammar", "spelling", "typos", "typo", "mistakes", "punctuation",
              "gramatica", "ortografia", "faltas", "errores", "puntuacion"})) {
    return RewriteStyle::kGrammar;
  }
  if (HasAny(words,
             {"shorter", "short", "concise", "briefer", "brief", "shorten",
              "corto", "corta", "breve", "conciso", "acorta", "acortalo"})) {
    return RewriteStyle::kShorter;
  }
  if (HasAny(words, {"longer", "detailed", "detail", "expand", "largo", "larga",
                     "detallado", "amplia", "amplialo"})) {
    return RewriteStyle::kLonger;
  }
  // "Informal" before "formal": whole words only.
  if (HasAny(words,
             {"friendly", "friendlier", "casual", "warmer", "warm", "informal",
              "relaxed", "amable", "cercano", "simpatico", "calido"})) {
    return RewriteStyle::kFriendly;
  }
  if (HasAny(words,
             {"formal", "formally", "professional", "professionally", "polite",
              "politely", "profesional", "educado", "cortes", "formalmente"})) {
    return RewriteStyle::kFormal;
  }
  return RewriteStyle::kClearer;
}

}  // namespace voice
}  // namespace molt_ai
