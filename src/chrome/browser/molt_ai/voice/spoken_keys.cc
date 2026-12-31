// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/spoken_keys.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/spoken_numbers.h"
#include "chrome/browser/molt_ai/voice/spoken_phrases.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"

namespace molt_ai {
namespace voice {

bool KeyChord::types_character() const {
  // Option with a letter or a digit types one too on macOS (option S: "ß",
  // option 2: "™"), so only command and control make it a shortcut.
  return (key == KeyName::kLetter || key == KeyName::kDigit ||
          key == KeyName::kSpace) &&
         !command && !control;
}

namespace {

// What is read at most. A key press is a few words ("the command option
// shift down arrow key 20 times" is ten); anything longer is no key press,
// and the work stays small whatever comes.
constexpr size_t kMaxKeyPressBytes = 200;
constexpr size_t kMaxKeyPressWords = 16;

enum class Modifier : uint8_t { kCommand, kControl, kOption, kShift };

struct ModifierWord {
  std::string_view word;
  Modifier modifier;
};

// A key named by a fixed phrase (single spaces, folded).
struct KeyPhrase {
  std::string_view phrase;
  KeyName key;
  // The phrase says it is a key ("up arrow", "space bar", "flecha
  // arriba"): no thing on screen is named so.
  bool said_as_key = false;
};

// A count said in words of its own: "twice", "una vez".
struct CountPhrase {
  std::string_view phrase;
  int count;
};

using Words = std::span<const std::string_view>;

// One language's words for keys. Every entry is folded as spoken_text.h
// folds words.
struct KeyVocabulary {
  std::span<const ModifierWord> modifiers;
  std::span<const KeyPhrase> keys;
  // Said first and ignored: "the" ("the a key"), "la" ("la tecla a").
  Words articles;
  // Before the chord: "tecla" ("la tecla a", "tecla intro").
  Words key_before;
  // After the key: "key", "keys" ("the a key", "escape key").
  Words key_after;
  // Before a letter: "letter a", "letra a".
  Words letter_words;
  // Before a number from 1 to 12: "function 5", "f 5".
  Words function_words;
  // After a modifier: "command plus s", "comando más s".
  Words joiners;
  // After a number: "3 times", "tres veces".
  Words times_words;
  std::span<const CountPhrase> counts;
  // The modifier words things on screen are named with too: "option" (a
  // quiz's "Option 2"), "opcion" ("Opción 2").
  Words modifier_names;
};

// --- English ----------------------------------------------------------------

constexpr ModifierWord kEnglishModifiers[] = {
    {"command", Modifier::kCommand}, {"cmd", Modifier::kCommand},
    {"control", Modifier::kControl}, {"ctrl", Modifier::kControl},
    {"option", Modifier::kOption},   {"opt", Modifier::kOption},
    {"alt", Modifier::kOption},      {"shift", Modifier::kShift},
};

constexpr KeyPhrase kEnglishKeys[] = {
    {"enter", KeyName::kReturn},
    {"return", KeyName::kReturn},
    {"tab", KeyName::kTab},
    {"space", KeyName::kSpace},
    {"spacebar", KeyName::kSpace, true},
    {"space bar", KeyName::kSpace, true},
    {"escape", KeyName::kEscape},
    {"esc", KeyName::kEscape},
    {"delete", KeyName::kDelete},
    // Only keys are named so (no button says "Backspace"): keys when said
    // alone, where "delete" is the Delete button.
    {"backspace", KeyName::kDelete, true},
    {"back space", KeyName::kDelete, true},
    {"forward delete", KeyName::kForwardDelete, true},
    // What a Mac keyboard without the key says for it.
    {"fn delete", KeyName::kForwardDelete, true},
    {"up", KeyName::kUp},
    {"up arrow", KeyName::kUp, true},
    {"arrow up", KeyName::kUp, true},
    {"down", KeyName::kDown},
    {"down arrow", KeyName::kDown, true},
    {"arrow down", KeyName::kDown, true},
    {"left", KeyName::kLeft},
    {"left arrow", KeyName::kLeft, true},
    {"arrow left", KeyName::kLeft, true},
    {"right", KeyName::kRight},
    {"right arrow", KeyName::kRight, true},
    {"arrow right", KeyName::kRight, true},
    {"home", KeyName::kHome},
    {"end", KeyName::kEnd},
    {"page up", KeyName::kPageUp},
    {"pageup", KeyName::kPageUp},
    {"page down", KeyName::kPageDown},
    {"pagedown", KeyName::kPageDown},
};

constexpr auto kEnglishArticles = std::to_array<std::string_view>({"the"});
constexpr auto kEnglishKeyAfter =
    std::to_array<std::string_view>({"key", "keys"});
constexpr auto kEnglishLetterWords =
    std::to_array<std::string_view>({"letter"});
constexpr auto kEnglishFunctionWords =
    std::to_array<std::string_view>({"f", "function"});
constexpr auto kEnglishJoiners = std::to_array<std::string_view>({"plus"});
constexpr auto kEnglishTimes =
    std::to_array<std::string_view>({"times", "time"});
constexpr CountPhrase kEnglishCounts[] = {
    {"once", 1},
    {"twice", 2},
    {"thrice", 3},
};
constexpr auto kEnglishModifierNames =
    std::to_array<std::string_view>({"option"});

constexpr KeyVocabulary kEnglish = {
    kEnglishModifiers,     kEnglishKeys,
    kEnglishArticles,      {},
    kEnglishKeyAfter,      kEnglishLetterWords,
    kEnglishFunctionWords, kEnglishJoiners,
    kEnglishTimes,         kEnglishCounts,
    kEnglishModifierNames,
};

// --- Spanish ----------------------------------------------------------------
// The keys' names on a Spanish Mac keyboard and as they are said, with the
// English names Spanish speakers use too ("shift", "enter", "tab").

constexpr ModifierWord kSpanishModifiers[] = {
    {"comando", Modifier::kCommand},  {"command", Modifier::kCommand},
    {"cmd", Modifier::kCommand},      {"control", Modifier::kControl},
    {"ctrl", Modifier::kControl},     {"opcion", Modifier::kOption},
    {"option", Modifier::kOption},    {"alt", Modifier::kOption},
    {"mayusculas", Modifier::kShift}, {"mayuscula", Modifier::kShift},
    {"mayus", Modifier::kShift},      {"shift", Modifier::kShift},
};

constexpr KeyPhrase kSpanishKeys[] = {
    {"intro", KeyName::kReturn},
    {"enter", KeyName::kReturn},
    {"retorno", KeyName::kReturn},
    {"tabulador", KeyName::kTab},
    {"tab", KeyName::kTab},
    {"espacio", KeyName::kSpace},
    {"barra espaciadora", KeyName::kSpace, true},
    {"escape", KeyName::kEscape},
    {"esc", KeyName::kEscape},
    {"borrar", KeyName::kDelete},
    // Only the key is named so: a key said alone, where "borrar" and
    // "suprimir" are buttons too.
    {"retroceso", KeyName::kDelete, true},
    {"suprimir", KeyName::kForwardDelete},
    {"supr", KeyName::kForwardDelete, true},
    {"arriba", KeyName::kUp},
    {"flecha arriba", KeyName::kUp, true},
    {"flecha hacia arriba", KeyName::kUp, true},
    {"abajo", KeyName::kDown},
    {"flecha abajo", KeyName::kDown, true},
    {"flecha hacia abajo", KeyName::kDown, true},
    {"izquierda", KeyName::kLeft},
    {"flecha izquierda", KeyName::kLeft, true},
    {"flecha a la izquierda", KeyName::kLeft, true},
    {"flecha hacia la izquierda", KeyName::kLeft, true},
    {"derecha", KeyName::kRight},
    {"flecha derecha", KeyName::kRight, true},
    {"flecha a la derecha", KeyName::kRight, true},
    {"flecha hacia la derecha", KeyName::kRight, true},
    {"inicio", KeyName::kHome},
    {"fin", KeyName::kEnd},
    {"pagina arriba", KeyName::kPageUp},
    {"pag arriba", KeyName::kPageUp},
    {"re pag", KeyName::kPageUp},
    {"repag", KeyName::kPageUp},
    {"pagina abajo", KeyName::kPageDown},
    {"pag abajo", KeyName::kPageDown},
    {"av pag", KeyName::kPageDown},
    {"avpag", KeyName::kPageDown},
};

constexpr auto kSpanishArticles = std::to_array<std::string_view>({"la", "el"});
constexpr auto kSpanishKeyWords =
    std::to_array<std::string_view>({"tecla", "teclas"});
constexpr auto kSpanishLetterWords = std::to_array<std::string_view>({"letra"});
// "efe" is how the letter F is said.
constexpr auto kSpanishFunctionWords =
    std::to_array<std::string_view>({"f", "efe", "funcion"});
constexpr auto kSpanishJoiners = std::to_array<std::string_view>({"mas"});
constexpr auto kSpanishTimes =
    std::to_array<std::string_view>({"veces", "vez"});
constexpr CountPhrase kSpanishCounts[] = {
    {"una vez", 1},
};
// An English page's "Option 2" too.
constexpr auto kSpanishModifierNames =
    std::to_array<std::string_view>({"opcion", "option"});

constexpr KeyVocabulary kSpanish = {
    kSpanishModifiers,     kSpanishKeys,          kSpanishArticles,
    kSpanishKeyWords,      kSpanishKeyWords,      kSpanishLetterWords,
    kSpanishFunctionWords, kSpanishJoiners,       kSpanishTimes,
    kSpanishCounts,        kSpanishModifierNames,
};

const KeyVocabulary& VocabularyFor(Language language) {
  switch (language) {
    case Language::kEnglish:
      return kEnglish;
    case Language::kSpanish:
      return kSpanish;
  }
  return kEnglish;
}

// --- Reading ----------------------------------------------------------------

bool IsAt(Words list, const WordList& words, size_t at) {
  return at < words.size() &&
         std::find(list.begin(), list.end(), words[at]) != list.end();
}

bool& ModifierFlag(KeyChord& chord, Modifier modifier) {
  switch (modifier) {
    case Modifier::kCommand:
      return chord.command;
    case Modifier::kControl:
      return chord.control;
    case Modifier::kOption:
      return chord.option;
    case Modifier::kShift:
      return chord.shift;
  }
  return chord.shift;
}

const ModifierWord* FindModifier(const KeyVocabulary& vocabulary,
                                 std::string_view word) {
  for (const ModifierWord& modifier : vocabulary.modifiers) {
    if (modifier.word == word) {
      return &modifier;
    }
  }
  return nullptr;
}

// A key and the words that named it.
struct KeyReading {
  KeyChord chord;
  size_t words = 0;
  // "letter a", "up arrow": said as a key.
  bool named_as_key = false;
};

// The function key a word such as "f5" or "f12" names: 1..12, or 0.
int FunctionInWord(std::string_view word) {
  if (word.size() < 2 || word.size() > 3 || word[0] != 'f' || word[1] < '1' ||
      word[1] > '9') {
    return 0;
  }
  int value = word[1] - '0';
  if (word.size() == 3) {
    if (word[2] < '0' || word[2] > '9') {
      return 0;
    }
    value = value * 10 + (word[2] - '0');
  }
  return value <= 12 ? value : 0;
}

// The letter word |i| of |text| (read from |source|) is, as written: one
// ASCII letter, 'a'..'z' once folded; 0 otherwise. A letter written with
// an accent ("é", "ñ", or "e" and a combining accent, which the word's
// source leaves out) is folded to its base letter, which is not the key
// meant, so it is none.
char LetterAt(std::string_view source, const NormalizedText& text, size_t i) {
  if (i >= text.words.size()) {
    return 0;
  }
  const SpokenWord& word = text.words[i];
  const std::string_view folded = text.Word(i);
  if (folded.size() != 1 || word.source_end - word.source_begin != 1 ||
      folded[0] < 'a' || folded[0] > 'z') {
    return 0;
  }
  if (word.source_end < source.size() &&
      static_cast<unsigned char>(source[word.source_end]) >= 0x80) {
    return 0;
  }
  return folded[0];
}

// Every key that could start at |at|, the longest first: "up arrow" and
// "up", "f 5" and "f". At most a handful, each read in a few steps.
std::vector<KeyReading> KeysAt(std::string_view source,
                               const NormalizedText& text,
                               const WordList& words,
                               size_t at,
                               const KeyVocabulary& vocabulary,
                               Language language) {
  std::vector<KeyReading> readings;
  if (at >= words.size()) {
    return readings;
  }
  const auto add = [&readings](KeyName key, size_t length) -> KeyReading& {
    KeyReading& reading = readings.emplace_back();
    reading.chord.key = key;
    reading.words = length;
    return reading;
  };

  for (const KeyPhrase& phrase : vocabulary.keys) {
    if (const size_t length = PhraseLengthAt(phrase.phrase, words, at)) {
      add(phrase.key, length).named_as_key = phrase.said_as_key;
    }
  }

  // A letter: "s", "letter s".
  if (const char letter = LetterAt(source, text, at)) {
    add(KeyName::kLetter, 1).chord.character = letter;
  }
  if (IsAt(vocabulary.letter_words, words, at)) {
    if (const char letter = LetterAt(source, text, at + 1)) {
      KeyReading& reading = add(KeyName::kLetter, 2);
      reading.chord.character = letter;
      reading.named_as_key = true;
    }
  }

  // A digit: "4", "four", "cuatro". Only that one word.
  {
    const WordList one = {words[at]};
    const std::optional<int64_t> digit = ParseSpokenNumber(one, language);
    if (digit && *digit >= 0 && *digit <= 9) {
      add(KeyName::kDigit, 1).chord.character = static_cast<char>('0' + *digit);
    }
  }

  // A function key: "f5", "f 5", "function five".
  if (const int function = FunctionInWord(words[at])) {
    add(KeyName::kFunction, 1).chord.function = function;
  }
  if (IsAt(vocabulary.function_words, words, at)) {
    NumberOptions options;
    options.ordinals = false;
    const std::optional<SpokenNumber> number =
        ReadNumberIn(words, at + 1, language, options);
    if (number && number->value >= 1 && number->value <= 12) {
      add(KeyName::kFunction, 1 + number->words).chord.function =
          static_cast<int>(number->value);
    }
  }

  std::stable_sort(readings.begin(), readings.end(),
                   [](const KeyReading& a, const KeyReading& b) {
                     return a.words > b.words;
                   });
  return readings;
}

struct Count {
  int64_t value = 0;
  size_t words = 0;
};

// How many times, at |at|: "3 times", "three times", "twice", "tres
// veces", "una vez". Words that only sound like a number ("to times") are
// read as one here, since "times" follows.
std::optional<Count> CountAt(const WordList& words,
                             size_t at,
                             const KeyVocabulary& vocabulary,
                             Language language) {
  for (const CountPhrase& phrase : vocabulary.counts) {
    if (const size_t length = PhraseLengthAt(phrase.phrase, words, at)) {
      return Count{phrase.count, length};
    }
  }
  NumberOptions options;
  options.homophones = true;
  options.ordinals = false;
  const std::optional<SpokenNumber> number =
      ReadNumberIn(words, at, language, options);
  if (!number || !IsAt(vocabulary.times_words, words, at + number->words)) {
    return std::nullopt;
  }
  return Count{number->value, number->words + 1};
}

struct Reading {
  KeyPress press;
  // Said as a key ("the a key", "letter a", "up arrow", "la tecla a").
  bool named_as_key = false;
  // Said how many times ("a 3 times").
  bool said_count = false;
  // Option said with a word things are named with too ("option 2", "la
  // opción 2"; not "alt 2", "opt 2", "option plus 2").
  bool option_said_as_name = false;
};

std::optional<Reading> ReadKeyPress(std::string_view source,
                                    Language language) {
  if (source.size() > kMaxKeyPressBytes) {
    return std::nullopt;
  }
  NormalizeOptions normalize;
  normalize.max_words = kMaxKeyPressWords;
  const NormalizedText text = NormalizeSpokenText(source, normalize);
  if (text.had_invalid_utf8 || text.truncated || text.words.empty()) {
    return std::nullopt;
  }
  WordList words;
  words.reserve(text.words.size());
  for (size_t i = 0; i < text.words.size(); ++i) {
    words.push_back(text.Word(i));
  }
  const KeyVocabulary& vocabulary = VocabularyFor(language);
  const size_t end = words.size();

  Reading reading;
  size_t at = 0;
  if (IsAt(vocabulary.articles, words, at)) {
    ++at;
  }
  if (IsAt(vocabulary.key_before, words, at)) {
    ++at;
    reading.named_as_key = true;
  }

  // The modifiers, each once, perhaps joined by "plus".
  KeyChord modifiers;
  while (at < end) {
    const ModifierWord* modifier = FindModifier(vocabulary, words[at]);
    if (!modifier) {
      break;
    }
    bool& flag = ModifierFlag(modifiers, modifier->modifier);
    if (flag) {
      return std::nullopt;
    }
    flag = true;
    const bool as_name = modifier->modifier == Modifier::kOption &&
                         IsAt(vocabulary.modifier_names, words, at);
    ++at;
    // "Option plus 2" is a chord.
    if (IsAt(vocabulary.joiners, words, at)) {
      ++at;
    } else if (as_name) {
      reading.option_said_as_name = true;
    }
  }

  // The key, then "key", then the count, and nothing after: the first
  // reading of the key that leaves exactly that.
  for (const KeyReading& key :
       KeysAt(source, text, words, at, vocabulary, language)) {
    size_t i = at + key.words;
    bool named_as_key = reading.named_as_key || key.named_as_key;
    // "key" after "tecla" before would name it twice.
    if (!reading.named_as_key && IsAt(vocabulary.key_after, words, i)) {
      ++i;
      named_as_key = true;
    }
    int64_t count = 1;
    bool said_count = false;
    if (i < end) {
      const std::optional<Count> read = CountAt(words, i, vocabulary, language);
      if (!read) {
        continue;
      }
      count = read->value;
      said_count = true;
      i += read->words;
    }
    if (i != end || count < 1 || count > kMaxKeyRepeat) {
      continue;
    }
    reading.press.chord = key.chord;
    reading.press.chord.command = modifiers.command;
    reading.press.chord.control = modifiers.control;
    reading.press.chord.option = modifiers.option;
    reading.press.chord.shift = modifiers.shift;
    reading.press.count = static_cast<int>(count);
    reading.named_as_key = named_as_key;
    reading.said_count = said_count;
    return reading;
  }
  return std::nullopt;
}

// --- Saying -----------------------------------------------------------------

std::string_view KeyNameText(KeyName key, Language language) {
  const bool es = language == Language::kSpanish;
  switch (key) {
    case KeyName::kNone:
    case KeyName::kLetter:
    case KeyName::kDigit:
    case KeyName::kFunction:
      return {};
    case KeyName::kReturn:
      return es ? "Intro" : "Return";
    case KeyName::kTab:
      return es ? "Tabulador" : "Tab";
    case KeyName::kSpace:
      return es ? "Espacio" : "Space";
    case KeyName::kEscape:
      return "Escape";
    case KeyName::kDelete:
      return es ? "Borrar" : "Delete";
    case KeyName::kForwardDelete:
      return es ? "Suprimir" : "Forward Delete";
    case KeyName::kUp:
      return es ? "Flecha arriba" : "Up Arrow";
    case KeyName::kDown:
      return es ? "Flecha abajo" : "Down Arrow";
    case KeyName::kLeft:
      return es ? "Flecha izquierda" : "Left Arrow";
    case KeyName::kRight:
      return es ? "Flecha derecha" : "Right Arrow";
    case KeyName::kHome:
      return es ? "Inicio" : "Home";
    case KeyName::kEnd:
      return es ? "Fin" : "End";
    case KeyName::kPageUp:
      return es ? "Página arriba" : "Page Up";
    case KeyName::kPageDown:
      return es ? "Página abajo" : "Page Down";
  }
  return {};
}

void Append(std::string& out, std::string_view part) {
  if (part.empty()) {
    return;
  }
  if (!out.empty()) {
    out += ' ';
  }
  out += part;
}

}  // namespace

std::optional<KeyPress> ParseKeyPress(std::string_view words,
                                      Language language) {
  const std::optional<Reading> reading = ReadKeyPress(words, language);
  if (!reading) {
    return std::nullopt;
  }
  return reading->press;
}

bool LooksLikeKeys(std::string_view words, Language language) {
  const std::optional<Reading> reading = ReadKeyPress(words, language);
  if (!reading) {
    return false;
  }
  if (reading->named_as_key || reading->said_count) {
    return true;
  }
  const KeyChord& chord = reading->press.chord;
  if (chord.has_modifier()) {
    // "Press option 2", "pulsa la opción 2": a quiz's or a survey's
    // "Option 2", as before keys were commands. Only when the choice
    // grammar reads the words as a thing: it drops an article or a
    // conjunction ("option a", "option one", "la opción o"), which would
    // leave "press option a" neither keys nor a thing. "Press alt 2",
    // "press the option 2 key", "press option 2 twice" are keys.
    const bool option_alone =
        chord.option && !chord.command && !chord.control && !chord.shift;
    const bool names_a_thing =
        option_alone && reading->option_said_as_name &&
        (chord.key == KeyName::kLetter || chord.key == KeyName::kDigit) &&
        ParseChoiceRef(words, language, /*bare_numbers=*/false).has_value();
    return !names_a_thing;
  }
  switch (chord.key) {
    // A lone letter or digit is a thing on screen ("press a", "press 5").
    case KeyName::kLetter:
    case KeyName::kDigit:
    // So are keys whose names are common buttons' and links' too: "press
    // delete" presses the Delete button (asking first, as a risky one),
    // "pulsa inicio" follows the Inicio link. Said as a key, with a
    // modifier or a count they are keys, as "backspace", "forward delete"
    // and "retroceso" always are (KeyPhrase::said_as_key).
    case KeyName::kDelete:
    case KeyName::kForwardDelete:
    case KeyName::kHome:
    case KeyName::kEnd:
      return false;
    default:
      return true;
  }
}

bool KeyNameAlone(std::string_view words, Language language) {
  const std::optional<Reading> reading = ReadKeyPress(words, language);
  return reading && !reading->named_as_key && !reading->said_count &&
         !reading->press.chord.has_modifier();
}

std::string DescribeKeyPress(const KeyPress& press, Language language) {
  const bool es = language == Language::kSpanish;
  const KeyChord& chord = press.chord;
  std::string out;
  // The order they are said in: "Control Command Q", "Command Option
  // Escape", "Command Shift 4".
  if (chord.control) {
    Append(out, "Control");
  }
  if (chord.command) {
    Append(out, es ? "Comando" : "Command");
  }
  if (chord.option) {
    Append(out, es ? "Opción" : "Option");
  }
  if (chord.shift) {
    Append(out, es ? "Mayúsculas" : "Shift");
  }
  switch (chord.key) {
    case KeyName::kLetter:
      if (chord.character >= 'a' && chord.character <= 'z') {
        const char upper = static_cast<char>(chord.character - 'a' + 'A');
        Append(out, std::string_view(&upper, 1));
      }
      break;
    case KeyName::kDigit:
      if (chord.character >= '0' && chord.character <= '9') {
        Append(out, std::string_view(&chord.character, 1));
      }
      break;
    case KeyName::kFunction:
      if (chord.function >= 1 && chord.function <= 12) {
        Append(out, "F" + std::to_string(chord.function));
      }
      break;
    default:
      Append(out, KeyNameText(chord.key, language));
      break;
  }
  if (press.count > 1) {
    Append(out, std::to_string(press.count) + (es ? " veces" : " times"));
  }
  return out;
}

}  // namespace voice
}  // namespace molt_ai
