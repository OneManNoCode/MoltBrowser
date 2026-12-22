// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Find out when the museum opens", "what does the web say about X": the
// links of a search results page, and which of them the browser reads to
// answer (docs/design/COMET_PARITY.md, build order item 7; the answer
// itself is voice_web_answer.h).
//
// The results page is the user's own search engine's, so the links are
// whatever it shows: written by the engine and by the sites it found, and
// all untrusted. ChooseWebSources() keeps the few that are worth a read:
//
//   - http(s) only, with a plain host name: no user name or password in
//     the address, no IP address, no "localhost";
//   - the engine's own redirect links unwrapped to the site they lead to
//     (UnwrapResultUrl()), and the engine's own pages left out (another
//     search, its maps, its sign-in): a link whose site is the engine's
//     (SiteLabel()) or a known ad server's;
//   - no file to download (an installer, an archive, a PDF);
//   - the result titles first (links holding a heading), in the page's
//     order, one per site, at most |max|.
//
// Std-only; no std::regex: every scan is linear in its input.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_WEB_RESULTS_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_WEB_RESULTS_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace molt_ai {
namespace voice {

// Sources read for one answer, at most; links taken from the results page,
// at most; an address, in bytes, at most.
inline constexpr size_t kMaxWebSources = 3;
inline constexpr size_t kMaxResultLinks = 80;
inline constexpr size_t kMaxResultUrlBytes = 2048;
// A link's text kept, in bytes; the least a result's title holds.
inline constexpr size_t kMaxResultTextBytes = 200;
inline constexpr size_t kMinResultTextBytes = 8;

// A link of the results page as the page gave it (untrusted).
struct ResultLink {
  std::string url;
  std::string text;
  // Holds, or sits in, a heading: a result's title.
  bool heading = false;
};

// A page chosen to read.
struct WebSource {
  // http(s), at most kMaxResultUrlBytes; |host| lowercase, without "www.".
  std::string url;
  std::string host;
  // The result's title on the results page (untrusted).
  std::string title;
};

// |host| (lowercase) of an http(s) |url| with a plain host name, or "":
// no user info, no IP address or "localhost", only letters, digits, dots
// and hyphens, at least one dot.
std::string ResultHost(std::string_view url);

// The name of a host's site, without its subdomains and its public suffix
// as far as the browser knows it: "www.google.co.uk" and "maps.google.com"
// are "google", "search.brave.com" is "brave". "" for no host.
std::string SiteLabel(std::string_view host);

// |url| on a search engine's redirect (Google's "/url?q=", DuckDuckGo's
// "/l/?uddg=", Bing's "/ck/a?u=a1...", Yahoo's "/RU=.../RK="), unwrapped to
// the address it leads to when that is http(s); else |url| unchanged.
std::string UnwrapResultUrl(std::string_view url);

// Whether |url|'s path names a file to download rather than a page.
bool LooksLikeDownload(std::string_view url);

// The pages worth reading among |links|, the links of the results page at
// |results_host|: see the file comment.
std::vector<WebSource> ChooseWebSources(const std::vector<ResultLink>& links,
                                        std::string_view results_host,
                                        size_t max = kMaxWebSources);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_WEB_RESULTS_H_
