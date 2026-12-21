// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Compare these tabs", "what do my tabs say about the price": the
// window's open pages compared by the on-device model
// (docs/design/COMET_PARITY.md, build order item 3).
//
//   1. The browser reads the visible text of at most kMaxComparedTabs web
//      tabs of the window (the active one first), each capped at
//      kMaxTabTextBytes (voice_browser_actions.cc).
//   2. CompareTabExcerpt() picks what fits each tab's share of the budget:
//      the start of the page, and with a topic the lines that name its
//      words. Linear in the text; no std::regex.
//   3. BuildCompareTabsPrompt() puts every tab's text inside one untrusted
//      fence (agent_safety::FenceUntrustedText()) after a fixed
//      instruction; the user's topic is sanitized and asked after it. The
//      answer is constrained to PageAnswerSchema().
//   4. TabsAnswerFromModel() treats the reply as page text: parsed strictly
//      and checked for the wake phrase (ParsePageAnswerReply()), and said
//      as "Across your tabs: ...". Nothing in it is a command or a step.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_COMPARE_TABS_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_COMPARE_TABS_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/voice/page_questions.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace molt_ai {
namespace voice {

// Tabs compared at most, and the least that makes a comparison:
// kMaxComparedTabs and kMinComparedTabs (voice_command.h).
// One tab's text read from the page, in bytes, at most.
inline constexpr size_t kMaxTabTextBytes = 64 * 1024;
// All the tabs' text given to the model, in bytes (as a page question's).
inline constexpr size_t kCompareTabsBudgetBytes = 6 * 1024;
// One line of a tab's text, in code points.
inline constexpr size_t kMaxTabLineChars = 600;

// One tab as the model reads it.
struct TabText {
  TabText();
  ~TabText();
  TabText(const TabText&);
  TabText& operator=(const TabText&);
  TabText(TabText&&);
  TabText& operator=(TabText&&);

  std::string title;
  std::string host;
  // The page's visible text (untrusted), lines split by "\n".
  std::string text;
};

// |text|'s lines that fit |max_bytes|, speech-safe, joined by "\n": the
// page's start, and with |topic| first the lines that hold one of its
// words (of three letters or more), in the page's order.
std::string CompareTabExcerpt(std::string_view text,
                              std::string_view topic,
                              size_t max_bytes);

struct CompareTabsPrompt {
  CompareTabsPrompt();
  ~CompareTabsPrompt();
  CompareTabsPrompt(const CompareTabsPrompt&);
  CompareTabsPrompt& operator=(const CompareTabsPrompt&);
  CompareTabsPrompt(CompareTabsPrompt&&);
  CompareTabsPrompt& operator=(CompareTabsPrompt&&);

  std::string system_prompt;
  // Empty when there are fewer than kMinComparedTabs tabs.
  std::string user_message;
};

// The fixed instruction (Spanish adds a rule to answer in Spanish).
std::string CompareTabsInstruction(Language language);

// |tabs| (at most kMaxComparedTabs are used) compared, or asked about
// |topic| when it isn't empty, within |budget_bytes| of their text.
CompareTabsPrompt BuildCompareTabsPrompt(
    const std::vector<TabText>& tabs,
    std::string_view topic,
    Language language,
    size_t budget_bytes = kCompareTabsBudgetBytes);

// The model's reply (under PageAnswerSchema(); untrusted) as what the
// browser says: "Across your tabs: ..." (kAnswer), or the browser's own
// words.
PageAnswer TabsAnswerFromModel(std::string_view reply,
                               std::string_view topic,
                               Language language);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_COMPARE_TABS_H_
