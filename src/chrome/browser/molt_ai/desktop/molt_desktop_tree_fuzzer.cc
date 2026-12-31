// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Another app's window as a hostile app could describe it
// (docs/design/DESKTOP_CONTROL.md §10): any tree, any names, values and
// bounds. A window IsWellFormed() rejects is never used; for one it
// accepts, numbering, matching, the safety rules and what is read aloud
// stay within their limits and never index outside the window.
//
// Input: a few bytes of header, then elements of 12 bytes each followed by
// their name (NUL-terminated), then what was said.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace {

using molt_ai::desktop::AccessFor;
using molt_ai::desktop::DesktopCandidates;
using molt_ai::desktop::DesktopElement;
using molt_ai::desktop::DesktopRect;
using molt_ai::desktop::DesktopWindow;
using molt_ai::desktop::ElementRole;
using molt_ai::desktop::IsWellFormed;
using molt_ai::desktop::kLastElementRole;
using molt_ai::desktop::kMaxDesktopElements;
using molt_ai::desktop::kMaxNumberedElements;
using molt_ai::voice::Language;

class Reader {
 public:
  Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  bool empty() const { return at_ >= size_; }
  uint8_t Byte() { return at_ < size_ ? data_[at_++] : 0; }
  int16_t Short() {
    const uint16_t high = Byte();
    return static_cast<int16_t>((high << 8) | Byte());
  }
  std::string Text(size_t max) {
    std::string out;
    while (at_ < size_ && data_[at_] != 0 && out.size() < max) {
      out.push_back(static_cast<char>(data_[at_++]));
    }
    if (at_ < size_ && data_[at_] == 0) {
      ++at_;
    }
    return out;
  }
  std::string Rest() {
    std::string out(reinterpret_cast<const char*>(data_ + at_), size_ - at_);
    at_ = size_;
    return out;
  }

 private:
  const uint8_t* data_;
  size_t size_;
  size_t at_ = 0;
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Reader in(data, size);
  DesktopWindow window;
  const uint8_t flags = in.Byte();
  window.app.name = in.Text(80);
  window.app.bundle_id = in.Text(80);
  window.app.pid = 7;
  window.app.is_browser = flags & 1;
  window.title = in.Text(400);
  window.bounds = {0, 0, static_cast<double>(in.Short()),
                   static_cast<double>(in.Short())};
  const size_t count = in.Byte() * 4 + in.Byte() % 4;
  for (size_t i = 0; i < count && !in.empty(); ++i) {
    DesktopElement e;
    e.id = static_cast<int>(i);
    // Mostly well-formed: the parent is an earlier element, its depth one
    // more; sometimes anything.
    const uint8_t shape = in.Byte();
    const uint8_t parent = in.Byte();
    if (i == 0) {
      e.parent = -1;
    } else if (shape & 0x80) {
      e.parent = static_cast<int8_t>(parent);
    } else {
      e.parent = static_cast<int>(parent % i);
    }
    e.depth = (e.parent >= 0 && static_cast<size_t>(e.parent) < i)
                  ? window.elements[static_cast<size_t>(e.parent)].depth + 1
                  : 0;
    if (shape & 0x40) {
      e.depth = in.Byte();
    }
    e.role = static_cast<ElementRole>(
        in.Byte() % (static_cast<int>(kLastElementRole) + 2));
    e.bounds = {static_cast<double>(in.Short()),
                static_cast<double>(in.Short()),
                static_cast<double>(in.Short()),
                static_cast<double>(in.Short())};
    e.enabled = shape & 1;
    e.focused = shape & 2;
    e.secure = shape & 4;
    e.can_press = shape & 8;
    e.name = in.Text(420);
    if (shape & 0x10) {
      e.value = in.Text(420);
    }
    window.elements.push_back(std::move(e));
  }
  window.focused = (flags & 2) ? static_cast<int8_t>(in.Byte()) : -1;
  const std::string said = in.Rest();

  if (!IsWellFormed(window)) {
    return 0;
  }
  CHECK_LE(window.elements.size(), kMaxDesktopElements);
  (void)AccessFor(window.app);

  const std::vector<int> numbered = molt_ai::desktop::NumberedElements(window);
  CHECK_LE(numbered.size(), kMaxNumberedElements);
  for (int id : numbered) {
    CHECK_GE(id, 0);
    CHECK_LT(static_cast<size_t>(id), window.elements.size());
    const DesktopElement& e = window.elements[static_cast<size_t>(id)];
    CHECK(molt_ai::desktop::IsActionable(e, window));
    CHECK_LE(molt_ai::desktop::SpokenName(e).size(),
             molt_ai::desktop::kMaxSpokenNameChars * 4);
    // A sensitive field's value is never its spoken name.
    if (molt_ai::desktop::IsSensitiveField(e) && !e.value.empty() &&
        e.name.empty()) {
      CHECK_NE(molt_ai::desktop::SpokenName(e), e.value);
    }
    (void)molt_ai::desktop::NeedsConfirmation(e, window);
  }

  const auto candidates = DesktopCandidates(window, numbered, flags & 4);
  CHECK_EQ(candidates.size(), numbered.size());
  for (Language language : {Language::kEnglish, Language::kSpanish}) {
    if (auto ref = molt_ai::voice::ParseChoiceRef(said, language, true)) {
      molt_ai::voice::MatchOptions options;
      options.language = language;
      const auto match = molt_ai::voice::MatchSpokenChoice(*ref, candidates,
                                                           options);
      if (match.outcome == molt_ai::voice::ChoiceOutcome::kUnique) {
        CHECK_LT(match.index, numbered.size());
      }
      for (size_t index : match.close) {
        CHECK_LT(index, numbered.size());
      }
    }
    (void)molt_ai::desktop::DescribeWindow(window, language);
    (void)molt_ai::desktop::MatchAppName(said, {window.app.name, window.title},
                                         language);
  }

  const size_t max = (flags >> 3) * 64 + 1;
  const std::string text = molt_ai::desktop::WindowText(window, max);
  CHECK_LE(text.size(), max);
  // Nothing of a secure field is read.
  for (const DesktopElement& e : window.elements) {
    // (Names of letters and digits only: cleaned text can't form one
    // across pieces.)
    bool plain = e.name.size() > 8;
    for (char c : e.name) {
      plain &= (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    }
    if (e.secure && plain && window.title.find(e.name) == std::string::npos &&
        window.app.name.find(e.name) == std::string::npos) {
      bool elsewhere = false;
      for (const DesktopElement& other : window.elements) {
        elsewhere |= &other != &e && (other.name.find(e.name) !=
                                          std::string::npos ||
                                      other.value.find(e.name) !=
                                          std::string::npos);
      }
      if (!elsewhere) {
        CHECK_EQ(text.find(e.name), std::string::npos);
      }
    }
  }
  if (auto target = molt_ai::desktop::ScrollTarget(window)) {
    CHECK_LT(static_cast<size_t>(*target), window.elements.size());
  }

  molt_ai::voice::ParseContext context;
  context.expecting_choice = true;
  (void)molt_ai::desktop::RouteDesktopCommand(
      molt_ai::voice::ParseVoiceCommand(said, context));
  return 0;
}
