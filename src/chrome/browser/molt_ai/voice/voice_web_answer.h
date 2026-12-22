// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Find out when the museum opens", "what does the web say about the new
// iPhone": a spoken answer from the web, with its sources
// (docs/design/COMET_PARITY.md, build order item 7).
//
//   1. The browser opens the user's own search engine's results for the
//      words in a new tab, and picks at most kMaxWebSources result pages
//      (voice_web_results.h: ChooseWebSources()).
//   2. It opens them in background tabs, reads each one's visible text
//      once it has loaded (a bounded wait and size), and closes them. The
//      results page stays open, so "open the second result" still works.
//   3. BuildWebAnswerPrompt() puts every page's text, numbered, inside one
//      untrusted fence after a fixed instruction: answer only from the
//      sources, and name which ones the answer comes from. The reply is
//      constrained to WebAnswerSchema().
//   4. WebAnswerFromModel() treats the reply as page text
//      (ParsePageAnswerReply(): parsed strictly, the wake phrase withheld)
//      and checks the source numbers against the pages read: "From the
//      web: ... Sources: wikipedia.org and nasa.gov." A source is only ever
//      a page the browser read, named by its site.
//
// Nothing here runs a step or follows a link: the model's words are read,
// never acted on. No std::regex.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_WEB_ANSWER_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_WEB_ANSWER_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/voice/page_questions.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"
#include "chrome/browser/molt_ai/voice/voice_web_results.h"

namespace molt_ai {
namespace voice {

// One source page's text read, in bytes, at most; all of them given to the
// model (as a page question's budget).
inline constexpr size_t kMaxWebSourceTextBytes = 64 * 1024;
inline constexpr size_t kWebAnswerBudgetBytes = 6 * 1024;
// A source page below this much visible text isn't used (still drawing,
// a cookie wall, an error page).
inline constexpr size_t kMinWebSourceTextBytes = 200;

// A source page as the model reads it.
struct WebSourceText {
  WebSource source;
  // The page's visible text (untrusted), lines split by "\n".
  std::string text;
};

struct WebAnswerPrompt {
  WebAnswerPrompt();
  ~WebAnswerPrompt();
  WebAnswerPrompt(const WebAnswerPrompt&);
  WebAnswerPrompt& operator=(const WebAnswerPrompt&);
  WebAnswerPrompt(WebAnswerPrompt&&);
  WebAnswerPrompt& operator=(WebAnswerPrompt&&);

  std::string system_prompt;
  // Empty when no source has enough text, or there is no question.
  std::string user_message;
  // The sources in the message, in their numbered order (1 first).
  std::vector<WebSource> sources;
};

// The reply's JSON schema: PageAnswerSchema()'s, and "sources", the
// numbers of the sources the answer comes from.
std::string_view WebAnswerSchema();

// The fixed instruction (Spanish adds a rule to answer in Spanish).
std::string WebAnswerInstruction(Language language);

// |question| (the user's words) asked of |pages| (at most kMaxWebSources
// are used; those with less than kMinWebSourceTextBytes of text are left
// out) within |budget_bytes| of their text.
WebAnswerPrompt BuildWebAnswerPrompt(
    const std::vector<WebSourceText>& pages,
    std::string_view question,
    Language language,
    size_t budget_bytes = kWebAnswerBudgetBytes);

// The source numbers in the model's reply (untrusted): those of |count|
// sources (1 to |count|), each once, in the reply's order. Empty when there
// are none or the reply isn't JSON.
std::vector<size_t> CitedSources(std::string_view reply, size_t count);

// |text| without the citation marks a model writes in its answer ("[1]",
// "[1, 3]", "[2][3]"): the sources are said apart.
std::string WithoutCitationMarks(std::string_view text);

// The model's reply (under WebAnswerSchema(); untrusted) as what the
// browser says: "From the web: ... Sources: a and b." (kAnswer; the
// sources it names, else every source read), or the browser's own words.
// |sources| are the prompt's, in order.
PageAnswer WebAnswerFromModel(std::string_view reply,
                              const std::vector<WebSource>& sources,
                              std::string_view question,
                              Language language);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_WEB_ANSWER_H_
