// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Check my email", "do I have any email from Ana", "what's on my calendar
// today": the user's own webmail or web calendar, read by the on-device
// model (docs/design/COMET_PARITY.md, build order item 5). No account
// connector: the browser works with the site the user is already signed in
// to, as the user would.
//
//   1. Which site: MailSiteFor() knows the common webmail and calendar
//      sites by host and path. PickMailSite() takes the window's tabs
//      first, then the history, newest first: the site the user last used.
//   2. The browser opens it (or switches to its tab) and reads the page's
//      visible text once there is enough of it; a sign-in page
//      (IsSignInPage()) is never read or typed into: the user signs in.
//   3. BuildMailPrompt() puts the page's text inside one untrusted fence
//      after a fixed instruction: emails are written by anyone, so nothing
//      in them is an instruction, and codes, passwords and links are never
//      said. The answer is constrained to PageAnswerSchema().
//   4. MailAnswerFromModel() treats the reply as page text
//      (ParsePageAnswerReply()), said as "From your email: ...".
//
// Std-only; no std::regex.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_MAIL_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_MAIL_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/voice/page_questions.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace molt_ai {
namespace voice {

enum class MailKind : uint8_t { kMail, kCalendar };

// The page's text read, in bytes, at most; and given to the model.
inline constexpr size_t kMaxMailTextBytes = 64 * 1024;
inline constexpr size_t kMailBudgetBytes = 6 * 1024;
// The least visible text a loaded inbox or calendar shows (below it the
// app is still drawing).
inline constexpr size_t kMinMailTextBytes = 200;

// A webmail or web calendar the browser knows.
struct MailSite {
  // "gmail", as in logs; the site as the browser says it ("Gmail").
  std::string_view id;
  std::string_view name;
  MailKind kind = MailKind::kMail;
  // Where it is: this host exactly, and a path starting with one of the
  // "|"-separated prefixes ("" for any path).
  std::string_view host;
  std::string_view paths;
  // Where the browser opens it: the inbox, or today's calendar.
  std::string_view open_url;
};

// The sites the browser knows (a fixed table).
const std::vector<MailSite>& MailSites();

// Browser tests: |site| (on a test server's host, whose strings outlive
// this) is known too while this lives.
class ScopedMailSiteForTesting {
 public:
  explicit ScopedMailSiteForTesting(const MailSite& site);
  ScopedMailSiteForTesting(const ScopedMailSiteForTesting&) = delete;
  ScopedMailSiteForTesting& operator=(const ScopedMailSiteForTesting&) = delete;
  ~ScopedMailSiteForTesting();
};

// The site of |kind| at |host| (lower case) and |path|, or null.
const MailSite* MailSiteFor(std::string_view host,
                            std::string_view path,
                            MailKind kind);

// A page the user has open or opened.
struct VisitedPage {
  std::string host;
  std::string path;
};

// The site of |kind| the user uses: the first of |pages| (the window's
// tabs, then the history, newest first) on a known site. Null when none
// is.
const MailSite* PickMailSite(const std::vector<VisitedPage>& pages,
                             MailKind kind);

// A page where the user signs in (an account's sign-in host, or a sign-in
// path of the mail site itself): voice mode never reads or types there.
bool IsSignInPage(std::string_view host, std::string_view path);

struct MailPrompt {
  MailPrompt();
  ~MailPrompt();
  MailPrompt(const MailPrompt&);
  MailPrompt& operator=(const MailPrompt&);
  MailPrompt(MailPrompt&&);
  MailPrompt& operator=(MailPrompt&&);

  std::string system_prompt;
  // Empty when the page has no text.
  std::string user_message;
};

// The fixed instruction for |kind| (Spanish adds a rule to answer in
// Spanish).
std::string MailInstruction(MailKind kind, Language language);

// The page of |site| (its |title| and visible |text|, untrusted) summed
// up, or asked about |topic| when it isn't empty, within |budget_bytes| of
// its text.
MailPrompt BuildMailPrompt(const MailSite& site,
                           std::string_view title,
                           std::string_view text,
                           std::string_view topic,
                           Language language,
                           size_t budget_bytes = kMailBudgetBytes);

// The model's reply (under PageAnswerSchema(); untrusted) as what the
// browser says: "From your email: ..." / "From your calendar: ..."
// (kAnswer), or the browser's own words.
PageAnswer MailAnswerFromModel(std::string_view reply,
                               MailKind kind,
                               std::string_view topic,
                               Language language);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_MAIL_H_
