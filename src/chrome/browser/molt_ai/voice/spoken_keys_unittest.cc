// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/spoken_keys.h"

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace voice {
namespace {

constexpr Language kEn = Language::kEnglish;
constexpr Language kEs = Language::kSpanish;

// The chords the tests expect, built up from a key.
KeyChord Key(KeyName key) {
  KeyChord chord;
  chord.key = key;
  return chord;
}

KeyChord Letter(char letter) {
  KeyChord chord = Key(KeyName::kLetter);
  chord.character = letter;
  return chord;
}

KeyChord Digit(char digit) {
  KeyChord chord = Key(KeyName::kDigit);
  chord.character = digit;
  return chord;
}

KeyChord Function(int number) {
  KeyChord chord = Key(KeyName::kFunction);
  chord.function = number;
  return chord;
}

KeyChord Command(KeyChord chord) {
  chord.command = true;
  return chord;
}

KeyChord Control(KeyChord chord) {
  chord.control = true;
  return chord;
}

KeyChord Option(KeyChord chord) {
  chord.option = true;
  return chord;
}

KeyChord Shift(KeyChord chord) {
  chord.shift = true;
  return chord;
}

KeyPress Press(KeyChord chord, int count = 1) {
  KeyPress press;
  press.chord = chord;
  press.count = count;
  return press;
}

struct Case {
  std::string_view words;
  KeyPress press;
};

void ExpectReads(Language language, std::initializer_list<Case> cases) {
  for (const Case& c : cases) {
    const std::optional<KeyPress> press = ParseKeyPress(c.words, language);
    ASSERT_TRUE(press.has_value()) << c.words;
    EXPECT_EQ(*press, c.press)
        << c.words << " -> " << DescribeKeyPress(*press, kEn);
  }
}

void ExpectNotKeys(Language language,
                   std::initializer_list<std::string_view> all) {
  for (std::string_view words : all) {
    const std::optional<KeyPress> press = ParseKeyPress(words, language);
    EXPECT_FALSE(press.has_value())
        << words << " -> " << DescribeKeyPress(*press, kEn);
    EXPECT_FALSE(LooksLikeKeys(words, language)) << words;
  }
}

TEST(SpokenKeysTest, EnglishChords) {
  ExpectReads(
      kEn,
      {
          {"command s", Press(Command(Letter('s')))},
          {"Command S", Press(Command(Letter('s')))},
          {"cmd s", Press(Command(Letter('s')))},
          {"command+s", Press(Command(Letter('s')))},
          {"Command-S", Press(Command(Letter('s')))},
          {"command plus s", Press(Command(Letter('s')))},
          {"command shift 4", Press(Command(Shift(Digit('4'))))},
          {"shift command 4", Press(Command(Shift(Digit('4'))))},
          {"command shift four", Press(Command(Shift(Digit('4'))))},
          {"control option delete",
           Press(Control(Option(Key(KeyName::kDelete))))},
          {"ctrl alt backspace", Press(Control(Option(Key(KeyName::kDelete))))},
          {"opt left", Press(Option(Key(KeyName::kLeft)))},
          {"control c", Press(Control(Letter('c')))},
          {"command option escape",
           Press(Command(Option(Key(KeyName::kEscape))))},
          {"command plus shift plus z", Press(Command(Shift(Letter('z'))))},
          {"command zero", Press(Command(Digit('0')))},
          {"command one", Press(Command(Digit('1')))},
          {"command 9", Press(Command(Digit('9')))},
          {"shift tab", Press(Shift(Key(KeyName::kTab)))},
          {"command return", Press(Command(Key(KeyName::kReturn)))},
          {"command space", Press(Command(Key(KeyName::kSpace)))},
      });
}

TEST(SpokenKeysTest, EnglishKeys) {
  ExpectReads(kEn, {
                       {"enter", Press(Key(KeyName::kReturn))},
                       {"return", Press(Key(KeyName::kReturn))},
                       {"tab", Press(Key(KeyName::kTab))},
                       {"space", Press(Key(KeyName::kSpace))},
                       {"spacebar", Press(Key(KeyName::kSpace))},
                       {"space bar", Press(Key(KeyName::kSpace))},
                       {"escape", Press(Key(KeyName::kEscape))},
                       {"esc", Press(Key(KeyName::kEscape))},
                       {"delete", Press(Key(KeyName::kDelete))},
                       {"backspace", Press(Key(KeyName::kDelete))},
                       {"back space", Press(Key(KeyName::kDelete))},
                       {"forward delete", Press(Key(KeyName::kForwardDelete))},
                       {"fn delete", Press(Key(KeyName::kForwardDelete))},
                       {"up", Press(Key(KeyName::kUp))},
                       {"up arrow", Press(Key(KeyName::kUp))},
                       {"arrow up", Press(Key(KeyName::kUp))},
                       {"down arrow", Press(Key(KeyName::kDown))},
                       {"left", Press(Key(KeyName::kLeft))},
                       {"arrow right", Press(Key(KeyName::kRight))},
                       {"home", Press(Key(KeyName::kHome))},
                       {"end", Press(Key(KeyName::kEnd))},
                       {"page up", Press(Key(KeyName::kPageUp))},
                       {"page down", Press(Key(KeyName::kPageDown))},
                       {"pagedown", Press(Key(KeyName::kPageDown))},
                       {"f5", Press(Function(5))},
                       {"F12", Press(Function(12))},
                       {"f1", Press(Function(1))},
                       {"f 5", Press(Function(5))},
                       {"F-5", Press(Function(5))},
                       {"f five", Press(Function(5))},
                       {"function 5", Press(Function(5))},
                       {"function eleven", Press(Function(11))},
                       {"function twelve", Press(Function(12))},
                       {"a", Press(Letter('a'))},
                       {"S", Press(Letter('s'))},
                       {"letter a", Press(Letter('a'))},
                       {"the letter z", Press(Letter('z'))},
                       {"the a key", Press(Letter('a'))},
                       {"the escape key", Press(Key(KeyName::kEscape))},
                       {"down arrow key", Press(Key(KeyName::kDown))},
                       {"the command s keys", Press(Command(Letter('s')))},
                       {"7", Press(Digit('7'))},
                       {"seven", Press(Digit('7'))},
                       {"zero", Press(Digit('0'))},
                   });
}

TEST(SpokenKeysTest, EnglishCounts) {
  ExpectReads(kEn,
              {
                  {"down arrow 3 times", Press(Key(KeyName::kDown), 3)},
                  {"down arrow three times", Press(Key(KeyName::kDown), 3)},
                  {"down 3 times", Press(Key(KeyName::kDown), 3)},
                  {"tab twice", Press(Key(KeyName::kTab), 2)},
                  {"tab once", Press(Key(KeyName::kTab), 1)},
                  {"tab thrice", Press(Key(KeyName::kTab), 3)},
                  {"tab one time", Press(Key(KeyName::kTab), 1)},
                  {"tab 1 time", Press(Key(KeyName::kTab), 1)},
                  {"escape key twice", Press(Key(KeyName::kEscape), 2)},
                  {"the down arrow key 4 times", Press(Key(KeyName::kDown), 4)},
                  // A number heard as a word that sounds like it.
                  {"tab to times", Press(Key(KeyName::kTab), 2)},
                  {"right for times", Press(Key(KeyName::kRight), 4)},
                  {"backspace twenty times", Press(Key(KeyName::kDelete), 20)},
                  {"command z 5 times", Press(Command(Letter('z')), 5)},
                  // "f 5" is F5, but "f 5 times" can only be the letter.
                  {"f 5 times", Press(Letter('f'), 5)},
                  {"f5 5 times", Press(Function(5), 5)},
                  {"f 5 2 times", Press(Function(5), 2)},
                  {"function 2 twice", Press(Function(2), 2)},
                  {"a 3 times", Press(Letter('a'), 3)},
                  {"3 3 times", Press(Digit('3'), 3)},
              });
}

TEST(SpokenKeysTest, EnglishRefusals) {
  ExpectNotKeys(kEn, {
                         "",
                         "   ",
                         "ok",
                         "send",
                         "the",
                         "key",
                         "command",
                         "command shift",
                         "shift",
                         "command plus",
                         "plus s",
                         "s command",
                         "escape command",
                         "s s",
                         "escape escape",
                         "command command s",
                         "command cmd s",
                         "shift shift tab",
                         "f13",
                         "f 13",
                         "f0",
                         "f05",
                         "function",
                         "function 13",
                         "down arrow 21 times",
                         "down arrow 0 times",
                         "tab 100 times",
                         "tab times",
                         "tab 2",
                         "tab 3 times 2 times",
                         "times",
                         "3 times",
                         "command 3 times",
                         "arrow",
                         "page",
                         "up up",
                         "10",
                         "twelve",
                         "letter",
                         "letter ab",
                         "the a key key",
                         "ab",
                         "go back",
                         "the send button",
                         // Accented or other letters are not the plain key.
                         "é",
                         "command ñ",
                         // Spanish words are not English keys.
                         "comando s",
                         "intro",
                         "flecha abajo",
                     });
}

TEST(SpokenKeysTest, SpanishKeys) {
  ExpectReads(kEs,
              {
                  {"comando s", Press(Command(Letter('s')))},
                  {"Comando S", Press(Command(Letter('s')))},
                  {"command s", Press(Command(Letter('s')))},
                  {"comando más s", Press(Command(Letter('s')))},
                  {"comando mayúsculas 4", Press(Command(Shift(Digit('4'))))},
                  {"comando mayus cuatro", Press(Command(Shift(Digit('4'))))},
                  {"control opción borrar",
                   Press(Control(Option(Key(KeyName::kDelete))))},
                  {"control alt retroceso",
                   Press(Control(Option(Key(KeyName::kDelete))))},
                  {"shift tab", Press(Shift(Key(KeyName::kTab)))},
                  {"intro", Press(Key(KeyName::kReturn))},
                  {"enter", Press(Key(KeyName::kReturn))},
                  {"retorno", Press(Key(KeyName::kReturn))},
                  {"tabulador", Press(Key(KeyName::kTab))},
                  {"tab", Press(Key(KeyName::kTab))},
                  {"espacio", Press(Key(KeyName::kSpace))},
                  {"barra espaciadora", Press(Key(KeyName::kSpace))},
                  {"escape", Press(Key(KeyName::kEscape))},
                  {"esc", Press(Key(KeyName::kEscape))},
                  {"borrar", Press(Key(KeyName::kDelete))},
                  {"suprimir", Press(Key(KeyName::kForwardDelete))},
                  {"flecha arriba", Press(Key(KeyName::kUp))},
                  {"flecha abajo", Press(Key(KeyName::kDown))},
                  {"flecha hacia abajo", Press(Key(KeyName::kDown))},
                  {"flecha izquierda", Press(Key(KeyName::kLeft))},
                  {"flecha a la derecha", Press(Key(KeyName::kRight))},
                  {"derecha", Press(Key(KeyName::kRight))},
                  {"inicio", Press(Key(KeyName::kHome))},
                  {"fin", Press(Key(KeyName::kEnd))},
                  {"página arriba", Press(Key(KeyName::kPageUp))},
                  {"pagina abajo", Press(Key(KeyName::kPageDown))},
                  {"re pág", Press(Key(KeyName::kPageUp))},
                  {"RePág", Press(Key(KeyName::kPageUp))},
                  {"av pág", Press(Key(KeyName::kPageDown))},
                  {"f5", Press(Function(5))},
                  {"f 12", Press(Function(12))},
                  {"efe cinco", Press(Function(5))},
                  {"función 5", Press(Function(5))},
                  {"la tecla a", Press(Letter('a'))},
                  {"tecla intro", Press(Key(KeyName::kReturn))},
                  {"la tecla escape", Press(Key(KeyName::kEscape))},
                  {"letra a", Press(Letter('a'))},
                  {"la letra b", Press(Letter('b'))},
                  {"escape tecla", Press(Key(KeyName::kEscape))},
                  {"la tecla comando s", Press(Command(Letter('s')))},
                  {"cinco", Press(Digit('5'))},
                  {"comando uno", Press(Command(Digit('1')))},
              });
}

TEST(SpokenKeysTest, SpanishCounts) {
  ExpectReads(kEs,
              {
                  {"flecha abajo tres veces", Press(Key(KeyName::kDown), 3)},
                  {"flecha abajo 3 veces", Press(Key(KeyName::kDown), 3)},
                  {"escape dos veces", Press(Key(KeyName::kEscape), 2)},
                  {"tab una vez", Press(Key(KeyName::kTab), 1)},
                  {"tab 1 vez", Press(Key(KeyName::kTab), 1)},
                  // "once" is eleven in Spanish.
                  {"tab once veces", Press(Key(KeyName::kTab), 11)},
                  {"borrar veinte veces", Press(Key(KeyName::kDelete), 20)},
                  {"la tecla a dos veces", Press(Letter('a'), 2)},
                  {"comando z cinco veces", Press(Command(Letter('z')), 5)},
              });
}

TEST(SpokenKeysTest, SpanishRefusals) {
  ExpectNotKeys(kEs, {
                         "",
                         "aceptar",
                         "enviar",
                         "comando",
                         "s comando",
                         "comando comando s",
                         "comando mayus mayusculas s",
                         "f13",
                         "flecha",
                         "flecha abajo veintiuna veces",
                         "flecha abajo cero veces",
                         "tab veces",
                         "la tecla a tecla",
                         "letra",
                         "tecla",
                         "ñ",
                         // English words that aren't Spanish keys.
                         "down arrow",
                         "tab twice",
                         "the a key",
                         "letter a",
                     });
}

TEST(SpokenKeysTest, BoundedInput) {
  // Too many words, or too many bytes: none.
  EXPECT_FALSE(ParseKeyPress(
      "the the the the the the the the the the the the the the the the s",
      kEn));
  EXPECT_FALSE(ParseKeyPress(std::string(300, 'a'), kEn));
  EXPECT_FALSE(ParseKeyPress("command " + std::string(250, ' ') + "s", kEn));
  // Invalid UTF-8.
  EXPECT_FALSE(ParseKeyPress("command \xff s", kEn));
  EXPECT_FALSE(ParseKeyPress("command \xc3", kEn));
  // A long run of modifiers is read once each, then refused.
  EXPECT_FALSE(ParseKeyPress(
      "command control option shift command control option shift s", kEn));
  // Ten words is still a key press.
  EXPECT_EQ(
      ParseKeyPress("the command option shift down arrow key 20 times", kEn),
      Press(Command(Option(Shift(Key(KeyName::kDown)))), 20));
}

TEST(SpokenKeysTest, InvisibleCharactersAndPunctuation) {
  // Punctuation breaks words; invisible characters don't count.
  EXPECT_EQ(ParseKeyPress("Command + Shift + 4.", kEn),
            Press(Command(Shift(Digit('4')))));
  EXPECT_EQ(ParseKeyPress("es\xe2\x80\x8b"
                          "cape",
                          kEn),
            Press(Key(KeyName::kEscape)));
  // A letter with a combining accent is not the letter.
  EXPECT_FALSE(ParseKeyPress("command e\xcc\x81", kEn));
}

TEST(SpokenKeysTest, LooksLikeKeys) {
  // A modifier, a key that isn't a letter or a digit, said as a key, or
  // said with a count.
  for (std::string_view words :
       {"escape", "command s", "down arrow 3 times", "enter", "tab", "shift a",
        "f5", "f 5", "function 5", "the a key", "letter a", "a 3 times",
        "5 twice", "page down", "up", "command 1", "the delete key",
        "delete 5 times", "command delete", "shift home", "the end key",
        "forward delete key"}) {
    EXPECT_TRUE(LooksLikeKeys(words, kEn)) << words;
  }
  // Only keys are named so: keys said alone too.
  for (std::string_view words :
       {"backspace", "back space", "forward delete", "fn delete"}) {
    EXPECT_TRUE(LooksLikeKeys(words, kEn)) << words;
  }
  // A lone letter or digit is something on screen to press (kChoose); so
  // are the keys named as buttons and links often are.
  for (std::string_view words :
       {"a", "s", "5", "five", "the a", "ok", "send", "x button", "f13",
        "command", "21", "delete", "home", "end", "the home"}) {
    EXPECT_FALSE(LooksLikeKeys(words, kEn)) << words;
  }
  for (std::string_view words :
       {"comando s", "escape", "flecha abajo tres veces", "la tecla a",
        "letra a", "intro", "a dos veces", "la tecla borrar",
        "tecla inicio", "borrar dos veces", "retroceso", "supr"}) {
    EXPECT_TRUE(LooksLikeKeys(words, kEs)) << words;
  }
  for (std::string_view words : {"a", "la a", "cinco", "aceptar", "enviar",
                                 "borrar", "suprimir", "inicio", "fin"}) {
    EXPECT_FALSE(LooksLikeKeys(words, kEs)) << words;
  }
}

// Option alone said "option" with a letter or a digit is a quiz's or a
// survey's "Option 2" ("press option 2"); said otherwise, it is keys.
TEST(SpokenKeysTest, OptionAndADigitNameAThing) {
  for (std::string_view words : {"option 2", "option two", "the option 2",
                                 "option b", "option 1", "option zero"}) {
    ASSERT_TRUE(ParseKeyPress(words, kEn)) << words;
    EXPECT_FALSE(LooksLikeKeys(words, kEn)) << words;
  }
  for (std::string_view words :
       {"alt 2", "opt 2", "the option 2 key", "option 2 twice",
        "option 2 3 times", "option plus 2", "option shift 2",
        "command option 2", "shift option a", "option escape", "option up",
        "option left 3 times", "option delete", "alt a"}) {
    EXPECT_TRUE(LooksLikeKeys(words, kEn)) << words;
  }
  for (std::string_view words : {"la opcion 2", "opcion 2", "la opcion dos",
                                 "la opcion b", "la opcion e", "option 1"}) {
    ASSERT_TRUE(ParseKeyPress(words, kEs)) << words;
    EXPECT_FALSE(LooksLikeKeys(words, kEs)) << words;
  }
  for (std::string_view words :
       {"alt 2", "la tecla opcion 2", "opcion 2 dos veces", "opcion mas 2",
        "comando opcion 2", "opcion escape", "opcion flecha arriba"}) {
    EXPECT_TRUE(LooksLikeKeys(words, kEs)) << words;
  }
  // A letter or a number word the choice grammar drops (an article, a
  // conjunction, "one" as in "the one with"): no thing is named, so keys,
  // never neither.
  for (std::string_view words : {"option a", "the option a", "option one"}) {
    ASSERT_TRUE(ParseKeyPress(words, kEn)) << words;
    EXPECT_FALSE(ParseChoiceRef(words, kEn, /*bare_numbers=*/false)) << words;
    EXPECT_TRUE(LooksLikeKeys(words, kEn)) << words;
  }
  for (std::string_view words : {"la opcion a", "la opcion o", "la opcion y",
                                 "opcion a", "la opcion uno"}) {
    ASSERT_TRUE(ParseKeyPress(words, kEs)) << words;
    EXPECT_FALSE(ParseChoiceRef(words, kEs, /*bare_numbers=*/false)) << words;
    EXPECT_TRUE(LooksLikeKeys(words, kEs)) << words;
  }
  // It is still option 2 when read as keys.
  EXPECT_EQ(ParseKeyPress("option 2", kEn), Press(Option(Digit('2'))));
  EXPECT_EQ(ParseKeyPress("la opcion a", kEs), Press(Option(Letter('a'))));
}

// A key's bare name may be a thing's ("Up", "Arriba", "Enter"); said as a
// key, with "arrow", a modifier or a count it is not.
TEST(SpokenKeysTest, KeyNameAlone) {
  for (std::string_view words :
       {"up", "down", "left", "right", "space", "tab", "escape", "enter",
        "return", "page up", "page down", "the up", "home", "delete", "f5"}) {
    EXPECT_TRUE(KeyNameAlone(words, kEn)) << words;
  }
  for (std::string_view words :
       {"up arrow", "arrow up", "the down arrow", "the up key", "space bar",
        "spacebar", "up twice", "down 3 times", "shift tab", "command s",
        "option 2", "letter a", "the a key", "ok", "", "up up"}) {
    EXPECT_FALSE(KeyNameAlone(words, kEn)) << words;
  }
  for (std::string_view words :
       {"arriba", "abajo", "izquierda", "derecha", "espacio", "intro",
        "tabulador", "pagina abajo", "inicio"}) {
    EXPECT_TRUE(KeyNameAlone(words, kEs)) << words;
  }
  for (std::string_view words :
       {"flecha arriba", "flecha hacia abajo", "la tecla arriba",
        "arriba dos veces", "barra espaciadora", "mayusculas tabulador",
        "aceptar"}) {
    EXPECT_FALSE(KeyNameAlone(words, kEs)) << words;
  }
}

TEST(SpokenKeysTest, Describe) {
  EXPECT_EQ(DescribeKeyPress(Press(Command(Letter('s'))), kEn), "Command S");
  EXPECT_EQ(DescribeKeyPress(Press(Command(Shift(Digit('4')))), kEn),
            "Command Shift 4");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kDown)), kEn), "Down Arrow");
  EXPECT_EQ(DescribeKeyPress(Press(Function(5)), kEn), "F5");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kEscape)), kEn), "Escape");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kDown), 3), kEn),
            "Down Arrow 3 times");
  EXPECT_EQ(DescribeKeyPress(Press(Control(Command(Letter('q')))), kEn),
            "Control Command Q");
  EXPECT_EQ(
      DescribeKeyPress(Press(Command(Option(Key(KeyName::kEscape)))), kEn),
      "Command Option Escape");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kForwardDelete)), kEn),
            "Forward Delete");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kPageUp), 2), kEn),
            "Page Up 2 times");

  EXPECT_EQ(DescribeKeyPress(Press(Command(Letter('s'))), kEs), "Comando S");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kDown)), kEs), "Flecha abajo");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kDown), 3), kEs),
            "Flecha abajo 3 veces");
  EXPECT_EQ(DescribeKeyPress(Press(Command(Shift(Digit('4')))), kEs),
            "Comando Mayúsculas 4");
  EXPECT_EQ(
      DescribeKeyPress(Press(Control(Option(Key(KeyName::kDelete)))), kEs),
      "Control Opción Borrar");
  EXPECT_EQ(DescribeKeyPress(Press(Key(KeyName::kReturn)), kEs), "Intro");

  // Every key has a name in both languages.
  for (int k = 1; k <= static_cast<int>(kLastKeyName); ++k) {
    KeyChord chord = Key(static_cast<KeyName>(k));
    chord.character = k == static_cast<int>(KeyName::kDigit) ? '1' : 'a';
    chord.function = 1;
    EXPECT_FALSE(DescribeKeyPress(Press(chord), kEn).empty()) << k;
    EXPECT_FALSE(DescribeKeyPress(Press(chord), kEs).empty()) << k;
  }
}

TEST(SpokenKeysTest, DescribedKeysReadBack) {
  // What is said back reads as the same keys (folded, in English).
  for (std::string_view words :
       {"command s", "command shift 4", "control command q", "down arrow", "f5",
        "escape", "page up 2 times", "option left 3 times", "forward delete",
        "command option escape", "space", "tab"}) {
    const std::optional<KeyPress> press = ParseKeyPress(words, kEn);
    ASSERT_TRUE(press) << words;
    EXPECT_EQ(ParseKeyPress(DescribeKeyPress(*press, kEn), kEn), press)
        << words;
  }
  for (std::string_view words :
       {"comando s", "flecha abajo 3 veces", "control opcion borrar",
        "mayus tab", "suprimir", "pagina arriba", "intro", "f12"}) {
    const std::optional<KeyPress> press = ParseKeyPress(words, kEs);
    ASSERT_TRUE(press) << words;
    EXPECT_EQ(ParseKeyPress(DescribeKeyPress(*press, kEs), kEs), press)
        << words;
  }
}

TEST(SpokenKeysTest, TypesCharacter) {
  EXPECT_TRUE(Letter('a').types_character());
  EXPECT_TRUE(Shift(Letter('a')).types_character());
  EXPECT_TRUE(Digit('4').types_character());
  EXPECT_TRUE(Shift(Digit('4')).types_character());
  EXPECT_TRUE(Key(KeyName::kSpace).types_character());
  EXPECT_TRUE(Shift(Key(KeyName::kSpace)).types_character());
  // Option types accented and other characters on macOS ("ß", "™").
  EXPECT_TRUE(Option(Letter('s')).types_character());
  EXPECT_TRUE(Option(Digit('2')).types_character());

  EXPECT_FALSE(Command(Letter('a')).types_character());
  EXPECT_FALSE(Control(Letter('a')).types_character());
  EXPECT_FALSE(Command(Option(Letter('a'))).types_character());
  EXPECT_FALSE(Command(Key(KeyName::kSpace)).types_character());
  EXPECT_FALSE(Control(Key(KeyName::kSpace)).types_character());
  EXPECT_FALSE(Key(KeyName::kReturn).types_character());
  EXPECT_FALSE(Key(KeyName::kTab).types_character());
  EXPECT_FALSE(Key(KeyName::kDelete).types_character());
  EXPECT_FALSE(Function(5).types_character());
  EXPECT_FALSE(Key(KeyName::kDown).types_character());
}

TEST(SpokenKeysTest, HasModifier) {
  EXPECT_FALSE(Letter('a').has_modifier());
  EXPECT_TRUE(Shift(Letter('a')).has_modifier());
  EXPECT_TRUE(Command(Letter('a')).has_modifier());
  EXPECT_TRUE(Control(Letter('a')).has_modifier());
  EXPECT_TRUE(Option(Letter('a')).has_modifier());
}

TEST(SpokenKeysTest, SameAnswerTwice) {
  for (std::string_view words :
       {"command s", "f 5 times", "down arrow 3 times", "ok", "f13"}) {
    EXPECT_EQ(ParseKeyPress(words, kEn), ParseKeyPress(words, kEn)) << words;
    EXPECT_EQ(LooksLikeKeys(words, kEn), LooksLikeKeys(words, kEn)) << words;
  }
}

}  // namespace
}  // namespace voice
}  // namespace molt_ai
