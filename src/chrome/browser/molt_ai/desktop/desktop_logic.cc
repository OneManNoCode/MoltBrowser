// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/phonetic_key.h"
#include "chrome/browser/molt_ai/voice/spoken_answers.h"

namespace molt_ai {
namespace desktop {

namespace {

using voice::ChoiceRole;
using voice::FoldForComparison;
using voice::Said;
using voice::SpeechSafeText;
using K = voice::VoiceCommandKind;

// Apps desktop control never acts in (§6). Bundle ids, compared as
// written (the system's own are exact).
constexpr std::array<std::string_view, 22> kBlockedBundleIds = {
    // The system's security, login and authentication prompts.
    "com.apple.SecurityAgent",
    "com.apple.coreautha",
    "com.apple.LocalAuthentication.UIAgent",
    "com.apple.loginwindow",
    "com.apple.ScreenSaver.Engine",
    "com.apple.UserNotificationCenter",
    // Keychains and passwords.
    "com.apple.keychainaccess",
    "com.apple.Passwords",
    // System Settings (Privacy & Security, users, passwords live there).
    "com.apple.systempreferences",
    "com.apple.Settings",
    // Password managers.
    "com.1password.1password",
    "com.agilebits.onepassword7",
    "com.agilebits.onepassword-osx",
    "com.bitwarden.desktop",
    "com.lastpass.LastPass",
    "com.dashlane.Dashlane",
    "com.dashlane.dashlanephonefinal",
    "org.keepassxc.keepassxc",
    "com.keepersecurity.passwordmanager",
    "com.callpod.keepermac.lite",
    "com.enpass.Enpass-Desktop",
    "com.nordpass.macos.NordPass",
};

// Shells: read, never typed in or pressed (§6).
constexpr std::array<std::string_view, 9> kReadOnlyBundleIds = {
    "com.apple.Terminal",
    "com.googlecode.iterm2",
    "dev.warp.Warp-Stable",
    "com.mitchellh.ghostty",
    "io.alacritty",
    "org.alacritty",
    "net.kovidgoyal.kitty",
    "co.zeit.hyper",
    "com.github.wez.wezterm",
};

// Words in an app's name that block it, whatever its bundle id.
constexpr std::array<std::string_view, 6> kBlockedNameWords = {
    "password", "passwords", "keychain", "1password", "bitwarden", "keepass",
};

// Words in a field's name that make it sensitive (folded).
constexpr std::array<std::string_view, 22> kSensitiveFieldWords = {
    "password",   "passcode", "passphrase", "pin",       "cvv",
    "cvc",        "csc",      "otp",        "2fa",       "contrasena",
    "clave",      "pwd",      "secret",     "passwort",  "cvv2",
    "iban",       "ssn",      "seed",       "mnemonic",  "token",
    "passwords",  "pincode",
};
// Two-word names of sensitive fields (folded, adjacent).
constexpr std::array<std::pair<std::string_view, std::string_view>, 7>
    kSensitiveFieldPairs = {{
        {"security", "code"},
        {"verification", "code"},
        {"card", "number"},
        {"one", "time"},
        {"recovery", "key"},
        {"recovery", "code"},
        {"social", "security"},
    }};
// Longer names of sensitive fields (folded).
constexpr std::array<std::string_view, 4> kSensitiveFieldPhrases = {
    "codigo de seguridad", "numero de tarjeta", "codigo de verificacion",
    "numero de la tarjeta",
};

// Words in a button's name that need a "yes" before it is pressed
// (folded). Whole words.
constexpr std::array<std::string_view, 48> kRiskyWords = {
    // English.
    "send", "delete", "remove", "erase", "pay", "buy", "purchase", "sell",
    "checkout", "transfer", "publish", "post", "quit", "discard", "uninstall",
    "withdraw", "wipe", "destroy", "deactivate", "unsubscribe", "submit",
    "confirm",
    "approve", "reset", "shutdown", "restart", "donate", "subscribe",
    // Spanish.
    "enviar", "envia", "eliminar", "elimina", "borrar", "borra", "quitar",
    "pagar", "paga", "comprar", "compra", "transferir", "publicar", "salir",
    "descartar", "desinstalar", "vaciar", "confirmar", "apagar", "reiniciar",
};
// Two-word risky names (folded, adjacent).
constexpr std::array<std::pair<std::string_view, std::string_view>, 10>
    kRiskyPairs = {{
        {"sign", "out"},
        {"log", "out"},
        {"shut", "down"},
        {"dont", "save"},
        {"don", "t"},
        {"move", "to"},
        {"no", "guardar"},
        {"cerrar", "sesion"},
        {"place", "order"},
        {"reply", "all"},
    }};
// Phrases in a window that say what it does can't be undone (folded).
// Finder's "You can't undo this action." too; Spanish "No podrás deshacer
// esta acción".
constexpr auto kUndoablePhrases = std::to_array<std::string_view>({
    "cant be undone",
    "cannot be undone",
    "can t be undone",
    "cant undo",
    "can t undo",
    "cannot undo",
    "no se puede deshacer",
    "no podras deshacer",
    "permanently",
    "irreversible",
});

std::vector<std::string> Words(std::string_view folded) {
  std::vector<std::string> words;
  size_t start = 0;
  while (start < folded.size()) {
    size_t end = folded.find(' ', start);
    if (end == std::string_view::npos) {
      end = folded.size();
    }
    if (end > start) {
      words.emplace_back(folded.substr(start, end - start));
    }
    start = end + 1;
  }
  return words;
}

template <size_t N>
bool HasWord(const std::vector<std::string>& words,
             const std::array<std::string_view, N>& list) {
  for (const std::string& word : words) {
    if (std::find(list.begin(), list.end(), word) != list.end()) {
      return true;
    }
  }
  return false;
}

template <size_t N>
bool HasPair(
    const std::vector<std::string>& words,
    const std::array<std::pair<std::string_view, std::string_view>, N>& list) {
  for (size_t i = 0; i + 1 < words.size(); ++i) {
    for (const auto& [first, second] : list) {
      if (words[i] == first && words[i + 1] == second) {
        return true;
      }
    }
  }
  return false;
}

ChoiceRole ChoiceRoleFor(ElementRole role) {
  switch (role) {
    case ElementRole::kButton:
    case ElementRole::kMenuButton:
    case ElementRole::kPopUpButton:
    case ElementRole::kMenuItem:
      return ChoiceRole::kButton;
    case ElementRole::kCheckBox:
      return ChoiceRole::kCheckBox;
    case ElementRole::kRadioButton:
      return ChoiceRole::kRadioButton;
    case ElementRole::kTextField:
    case ElementRole::kTextArea:
    case ElementRole::kComboBox:
      return ChoiceRole::kTextField;
    case ElementRole::kLink:
      return ChoiceRole::kLink;
    case ElementRole::kTab:
      return ChoiceRole::kTab;
    case ElementRole::kRow:
    case ElementRole::kCell:
      return ChoiceRole::kListItem;
    case ElementRole::kImage:
      return ChoiceRole::kImage;
    default:
      return ChoiceRole::kOther;
  }
}

bool ActionableRole(ElementRole role) {
  switch (role) {
    case ElementRole::kButton:
    case ElementRole::kMenuItem:
    case ElementRole::kMenuButton:
    case ElementRole::kPopUpButton:
    case ElementRole::kCheckBox:
    case ElementRole::kRadioButton:
    case ElementRole::kTextField:
    case ElementRole::kTextArea:
    case ElementRole::kComboBox:
    case ElementRole::kLink:
    case ElementRole::kTab:
    case ElementRole::kSlider:
      return true;
    default:
      return false;
  }
}

// The words of |folded| that aren't "the", "app", "application" and the
// like (what "switch to the Notes app" names).
std::vector<std::string> AppWords(std::string_view folded) {
  static constexpr std::array<std::string_view, 9> kFiller = {
      "the", "app", "application", "window", "la", "el",
      "aplicacion", "app.", "ventana",
  };
  std::vector<std::string> words = Words(folded);
  std::erase_if(words, [](const std::string& word) {
    return std::find(kFiller.begin(), kFiller.end(), word) != kFiller.end();
  });
  return words;
}

// The phonetic key of each word, joined: how |folded| sounds.
std::string KeyOf(std::string_view folded) {
  std::string key;
  for (const std::string& word : Words(folded)) {
    key += voice::PhoneticKey(word);
  }
  return key;
}

std::string Joined(const std::vector<std::string>& words) {
  std::string out;
  for (const std::string& word : words) {
    if (!out.empty()) {
      out += ' ';
    }
    out += word;
  }
  return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Apps
// ---------------------------------------------------------------------------

AppAccess AccessFor(const DesktopApp& app) {
  if (app.is_browser) {
    return AppAccess::kBlocked;
  }
  if (std::find(kBlockedBundleIds.begin(), kBlockedBundleIds.end(),
                app.bundle_id) != kBlockedBundleIds.end()) {
    return AppAccess::kBlocked;
  }
  const std::vector<std::string> name_words =
      Words(FoldForComparison(app.name));
  if (HasWord(name_words, kBlockedNameWords)) {
    return AppAccess::kBlocked;
  }
  // A bundle id that names a password manager (any vendor).
  const std::string folded_id = FoldForComparison(app.bundle_id);
  for (std::string_view word : kBlockedNameWords) {
    if (folded_id.find(word) != std::string::npos) {
      return AppAccess::kBlocked;
    }
  }
  if (std::find(kReadOnlyBundleIds.begin(), kReadOnlyBundleIds.end(),
                app.bundle_id) != kReadOnlyBundleIds.end()) {
    return AppAccess::kReadOnly;
  }
  if (HasWord(name_words, std::array<std::string_view, 3>{"terminal", "iterm",
                                                          "shell"})) {
    return AppAccess::kReadOnly;
  }
  return AppAccess::kFull;
}

bool NamesTheBrowser(std::string_view said, Language language) {
  const std::string words = Joined(AppWords(FoldForComparison(said)));
  return words == "browser" || words == "molt" || words == "moltbrowser" ||
         words == "molt browser" || words == "web browser" ||
         words == "navegador" || words == "navegador web";
}

std::optional<size_t> MatchAppName(std::string_view said,
                                   const std::vector<std::string>& names,
                                   Language language) {
  if (NamesTheBrowser(said, language)) {
    return std::nullopt;
  }
  const std::string wanted = Joined(AppWords(FoldForComparison(said)));
  if (wanted.empty()) {
    return std::nullopt;
  }
  // Exact, then the name's leading words ("Microsoft Excel" for "excel" is
  // a contained word), then by sound.
  // PhoneticSimilarity() tops out at 0.9 for long keys.
  constexpr double kMinSound = 0.75;
  std::optional<size_t> best;
  double best_score = 0;
  bool tie = false;
  for (size_t i = 0; i < names.size(); ++i) {
    const std::string name = Joined(AppWords(FoldForComparison(names[i])));
    if (name.empty()) {
      continue;
    }
    double score = 0;
    if (name == wanted) {
      score = 3;
    } else {
      const std::vector<std::string> name_words = Words(name);
      const std::vector<std::string> wanted_words = Words(wanted);
      // Every word said is a word of the name.
      bool all = !wanted_words.empty();
      for (const std::string& word : wanted_words) {
        all = all && std::find(name_words.begin(), name_words.end(), word) !=
                         name_words.end();
      }
      if (all) {
        score = 2;
      } else {
        const double sound =
            voice::PhoneticSimilarity(KeyOf(name), KeyOf(wanted));
        if (sound >= kMinSound) {
          score = 1 + sound / 2;
        }
      }
    }
    if (score <= 0) {
      continue;
    }
    if (score > best_score) {
      best = i;
      best_score = score;
      tie = false;
    } else if (score == best_score) {
      tie = true;
    }
  }
  if (tie) {
    return std::nullopt;
  }
  return best;
}

// ---------------------------------------------------------------------------
// Elements
// ---------------------------------------------------------------------------

bool IsTextEntry(ElementRole role) {
  return role == ElementRole::kTextField || role == ElementRole::kTextArea ||
         role == ElementRole::kComboBox;
}

bool IsSensitiveField(const DesktopElement& element) {
  if (element.secure) {
    return true;
  }
  if (!IsTextEntry(element.role)) {
    return false;
  }
  const std::string folded = FoldForComparison(element.name);
  const std::vector<std::string> words = Words(folded);
  if (HasWord(words, kSensitiveFieldWords) ||
      HasPair(words, kSensitiveFieldPairs)) {
    return true;
  }
  for (std::string_view phrase : kSensitiveFieldPhrases) {
    if (folded.find(phrase) != std::string::npos) {
      return true;
    }
  }
  return false;
}

bool IsActionable(const DesktopElement& element, const DesktopWindow& window) {
  if (!element.enabled) {
    return false;
  }
  if (!element.can_press && !ActionableRole(element.role)) {
    return false;
  }
  if (element.role == ElementRole::kWindow ||
      element.role == ElementRole::kSheet ||
      element.role == ElementRole::kDialog ||
      element.role == ElementRole::kScrollArea) {
    return false;
  }
  const DesktopRect visible = element.bounds.Intersect(window.bounds);
  return visible.width >= 4 && visible.height >= 4;
}

std::vector<int> NumberedElements(const DesktopWindow& window) {
  std::vector<int> ids;
  for (const DesktopElement& element : window.elements) {
    if (IsActionable(element, window)) {
      ids.push_back(element.id);
    }
  }
  // Reading order: rows of items whose tops are within 8 points, each row
  // left to right. Sorted by top first, then grouped.
  constexpr double kRowSlop = 8;
  std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) {
    return window.elements[static_cast<size_t>(a)].bounds.y <
           window.elements[static_cast<size_t>(b)].bounds.y;
  });
  size_t row_start = 0;
  while (row_start < ids.size()) {
    const double top = window.elements[static_cast<size_t>(ids[row_start])]
                           .bounds.y;
    size_t row_end = row_start + 1;
    while (row_end < ids.size() &&
           window.elements[static_cast<size_t>(ids[row_end])].bounds.y - top <=
               kRowSlop) {
      ++row_end;
    }
    std::stable_sort(ids.begin() + static_cast<std::ptrdiff_t>(row_start),
                     ids.begin() + static_cast<std::ptrdiff_t>(row_end),
                     [&](int a, int b) {
                       return window.elements[static_cast<size_t>(a)].bounds.x <
                              window.elements[static_cast<size_t>(b)].bounds.x;
                     });
    row_start = row_end;
  }
  if (ids.size() > kMaxNumberedElements) {
    ids.resize(kMaxNumberedElements);
  }
  return ids;
}

std::string SpokenName(const DesktopElement& element) {
  std::string name = SpeechSafeText(element.name, kMaxSpokenNameChars);
  if (name.empty() && !IsSensitiveField(element)) {
    name = SpeechSafeText(element.value, kMaxSpokenNameChars);
  }
  if (name.empty()) {
    name = std::string(RoleWord(element.role));
  }
  return name;
}

std::vector<voice::ChoiceCandidate> DesktopCandidates(
    const DesktopWindow& window,
    const std::vector<int>& numbered,
    bool numbers_shown) {
  std::vector<voice::ChoiceCandidate> candidates;
  candidates.reserve(numbered.size());
  for (size_t i = 0; i < numbered.size(); ++i) {
    const DesktopElement& element =
        window.elements[static_cast<size_t>(numbered[i])];
    voice::ChoiceCandidate candidate;
    candidate.position = static_cast<int>(i) + 1;
    candidate.screen_number = numbers_shown ? static_cast<int>(i) + 1 : 0;
    candidate.role = ChoiceRoleFor(element.role);
    candidate.title = SpeechSafeText(element.name, kMaxSpokenNameChars);
    candidates.push_back(std::move(candidate));
  }
  return candidates;
}

bool NeedsConfirmation(const DesktopElement& element,
                       const DesktopWindow& window) {
  const std::vector<std::string> words = Words(FoldForComparison(element.name));
  if (HasWord(words, kRiskyWords) || HasPair(words, kRiskyPairs)) {
    return true;
  }
  // "Empty Trash", "Vaciar papelera".
  const std::string folded = FoldForComparison(element.name);
  if (folded.find("empty trash") != std::string::npos ||
      folded.find("empty bin") != std::string::npos) {
    return true;
  }
  // A dialog that says it can't be undone: any press in it.
  std::string all = FoldForComparison(window.title);
  for (const DesktopElement& e : window.elements) {
    if (e.role == ElementRole::kStaticText) {
      all += ' ';
      all += FoldForComparison(e.name);
      all += ' ';
      all += FoldForComparison(e.value);
    }
    if (all.size() > 20000) {
      break;
    }
  }
  for (std::string_view phrase : kUndoablePhrases) {
    if (all.find(phrase) != std::string::npos) {
      return true;
    }
  }
  return false;
}

std::string WindowText(const DesktopWindow& window, size_t max_bytes) {
  std::string out;
  std::string last;
  auto add = [&](std::string_view text) {
    std::string piece = SpeechSafeText(text, kMaxElementTextBytes);
    if (piece.empty() || piece == last) {
      return;
    }
    const size_t need = piece.size() + (out.empty() ? 0 : 2);
    if (out.size() + need > max_bytes) {
      return;
    }
    if (!out.empty()) {
      out += ". ";
    }
    out += piece;
    last = std::move(piece);
  };
  add(window.title);
  for (const DesktopElement& element : window.elements) {
    if (out.size() >= max_bytes) {
      break;
    }
    if (IsSensitiveField(element)) {
      continue;
    }
    add(element.name);
    if (element.role == ElementRole::kStaticText ||
        IsTextEntry(element.role)) {
      add(element.value);
    }
  }
  return out;
}

std::optional<int> ScrollTarget(const DesktopWindow& window) {
  std::optional<int> best;
  double best_area = 0;
  for (const DesktopElement& element : window.elements) {
    if (element.role != ElementRole::kScrollArea) {
      continue;
    }
    const DesktopRect visible = element.bounds.Intersect(window.bounds);
    const double area = visible.width * visible.height;
    if (area > best_area) {
      best = element.id;
      best_area = area;
    }
  }
  return best;
}

std::string DescribeWindow(const DesktopWindow& window, Language language) {
  size_t presses = 0;
  size_t fields = 0;
  for (int id : NumberedElements(window)) {
    if (IsTextEntry(window.elements[static_cast<size_t>(id)].role)) {
      ++fields;
    } else {
      ++presses;
    }
  }
  const std::string app = SpeechSafeText(window.app.name, kMaxSpokenNameChars);
  const std::string title = SpeechSafeText(window.title, kMaxSpokenNameChars);
  std::string out;
  if (title.empty() || title == app) {
    out = Said(language, "You're in {0}.", {app});
  } else {
    out = Said(language, "You're in {0}, in the window {1}.", {app, title});
  }
  out += ' ';
  if (presses == 0 && fields == 0) {
    out += Said(language, "I can't find anything to press in it.", {});
    return out;
  }
  out += Said(language,
              "It has {0} things to press and {1} text fields. Say show "
              "numbers to see them, or read this to hear its text.",
              {std::to_string(presses), std::to_string(fields)});
  return out;
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

DesktopRoute RouteDesktopCommand(const voice::VoiceCommand& command) {
  switch (command.kind) {
    // The app in front.
    case K::kChoose:
    case K::kShowNumbers:
    case K::kHideNumbers:
    case K::kType:
    case K::kNewLine:
    case K::kScrollDown:
    case K::kScrollUp:
    case K::kScrollToTop:
    case K::kScrollToBottom:
    case K::kNextPage:
    case K::kReadPage:
    case K::kReadTitle:
    case K::kDescribeScreen:
    case K::kWhereAmI:
    case K::kSwitchTab:
    case K::kOpenApp:
    case K::kSwitchApp:
    // Keys, the edit commands and the mouse grid (Phase 2). "Undo" is
    // command Z in the app, not the browser's undo; "go back" widens the
    // grid while it shows (desktop_voice.cc takes it first) and is the
    // page's otherwise.
    case K::kPressKeys:
    case K::kSelectAll:
    case K::kCopy:
    case K::kCut:
    case K::kPaste:
    case K::kUndo:
    case K::kDeleteLastWord:
    case K::kClearField:
    case K::kSubmit:
    case K::kShowGrid:
    case K::kClickHere:
    case K::kRightClickHere:
      return DesktopRoute::kDesktop;
    case K::kOpenSite:
      // A name may be an app ("open Notes"); an address is a site.
      return command.site_is_address ? DesktopRoute::kBrowserInFront
                                     : DesktopRoute::kDesktop;

    // The web, in the browser.
    case K::kUnknown:
    case K::kSearch:
    case K::kWebAnswer:
    case K::kNewTab:
    case K::kNewWindow:
    case K::kHome:
    case K::kOpenBookmark:
    case K::kListBookmarks:
    case K::kOpenFromHistory:
    case K::kListHistory:
    case K::kReopenTab:
    case K::kListDownloads:
    case K::kOpenDownload:
    case K::kOpenMail:
    case K::kCheckMail:
    case K::kOpenCalendar:
    case K::kCheckCalendar:
    case K::kOpenSettings:
    case K::kOpenAIChat:
    case K::kFindInMemory:
    case K::kCompareTabs:
    case K::kTidyTabs:
    case K::kUngroupTabs:
    case K::kShowBackgroundTask:
      return DesktopRoute::kBrowserInFront;

    // Voice mode itself, the AI, routines: wherever the user is.
    case K::kRefused:
    case K::kYes:
    case K::kNo:
    case K::kCancel:
    case K::kStop:
    case K::kStopSpeaking:
    case K::kRepeat:
    case K::kHelp:
    case K::kSpeakFaster:
    case K::kSpeakSlower:
    case K::kVerbosity:
    case K::kCorrection:
    case K::kRememberRoutine:
    case K::kForgetRoutine:
    case K::kRunRoutine:
    case K::kListRoutines:
    case K::kForgetWord:
    case K::kForgetLearning:
    case K::kVoiceModeOn:
    case K::kVoiceModeOff:
    case K::kAlwaysListening:
    case K::kProtectedSetting:
    case K::kAskAI:
    case K::kBackgroundTask:
    case K::kStopBackgroundTask:
    case K::kRememberPreference:
    case K::kForgetPreference:
    case K::kForgetPreferences:
    case K::kListPreferences:
      return DesktopRoute::kBrowser;

    default:
      return DesktopRoute::kBrowserOnly;
  }
}

}  // namespace desktop
}  // namespace molt_ai
