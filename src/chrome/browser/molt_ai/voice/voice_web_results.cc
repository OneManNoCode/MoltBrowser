// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_web_results.h"

#include <algorithm>
#include <array>
#include <optional>

namespace molt_ai {
namespace voice {

namespace {

// Two-part public suffixes common enough to matter for a site's name
// (without the Public Suffix List, which this std-only file can't use).
constexpr std::array<std::string_view, 34> kTwoPartSuffixes = {
    "co.uk",  "org.uk", "ac.uk",  "gov.uk", "co.jp",  "ne.jp",  "or.jp",
    "com.au", "net.au", "org.au", "co.nz",  "com.br", "com.mx", "com.ar",
    "co.in",  "co.kr",  "com.cn", "com.tw", "com.hk", "com.sg", "co.za",
    "com.tr", "com.es", "com.co", "com.pe", "com.ve", "co.id",  "com.my",
    "com.ph", "co.il",  "com.ua", "com.pl", "gob.mx", "gob.es",
};

// Sites a results page links to for ads or tracking, never for an answer.
constexpr std::array<std::string_view, 6> kAdSites = {
    "doubleclick", "googleadservices",  "googlesyndication",
    "gstatic",     "googleusercontent", "adsrvr",
};

// Files, not pages: nothing to read, and not something to download unasked.
constexpr std::array<std::string_view, 22> kDownloadExtensions = {
    ".exe", ".msi", ".dmg", ".pkg", ".apk",     ".zip", ".rar", ".7z",
    ".tar", ".gz",  ".tgz", ".bz2", ".xz",      ".iso", ".deb", ".rpm",
    ".bin", ".jar", ".bat", ".sh",  ".torrent", ".pdf",
};

char Lower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool StartsWithNoCase(std::string_view text, std::string_view prefix) {
  if (text.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (Lower(text[i]) != prefix[i]) {
      return false;
    }
  }
  return true;
}

bool EndsWith(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.substr(text.size() - suffix.size()) == suffix;
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  c = Lower(c);
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return -1;
}

// "%xx" decoded ("+" kept: these values are addresses, not form text).
std::string PercentDecode(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const int high = HexValue(text[i + 1]);
      const int low = HexValue(text[i + 2]);
      if (high >= 0 && low >= 0) {
        out.push_back(static_cast<char>(high * 16 + low));
        i += 2;
        continue;
      }
    }
    out.push_back(text[i]);
  }
  return out;
}

int Base64Value(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '-' || c == '+') {
    return 62;
  }
  if (c == '_' || c == '/') {
    return 63;
  }
  return -1;
}

// Base64 (standard or URL alphabet, padding optional); nullopt when it
// isn't.
std::optional<std::string> Base64Decode(std::string_view text) {
  while (!text.empty() && text.back() == '=') {
    text.remove_suffix(1);
  }
  std::string out;
  out.reserve(text.size() * 3 / 4);
  unsigned buffer = 0;
  int bits = 0;
  for (char c : text) {
    const int value = Base64Value(c);
    if (value < 0) {
      return std::nullopt;
    }
    buffer = (buffer << 6) | static_cast<unsigned>(value);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((buffer >> bits) & 0xff));
    }
  }
  return out;
}

bool IsHttpUrl(std::string_view url) {
  return StartsWithNoCase(url, "http://") || StartsWithNoCase(url, "https://");
}

// The query of |url| (after "?", before "#"), or "".
std::string_view QueryOf(std::string_view url) {
  const size_t hash = url.find('#');
  if (hash != std::string_view::npos) {
    url = url.substr(0, hash);
  }
  const size_t question = url.find('?');
  return question == std::string_view::npos ? std::string_view()
                                            : url.substr(question + 1);
}

// The value of |name| in |query| (raw, not decoded), or nullopt.
std::optional<std::string_view> QueryValue(std::string_view query,
                                           std::string_view name) {
  while (!query.empty()) {
    const size_t amp = query.find('&');
    const std::string_view pair = query.substr(0, amp);
    const size_t eq = pair.find('=');
    if (eq != std::string_view::npos && pair.substr(0, eq) == name) {
      return pair.substr(eq + 1);
    }
    if (amp == std::string_view::npos) {
      break;
    }
    query.remove_prefix(amp + 1);
  }
  return std::nullopt;
}

// The path of an http(s) |url| (from the first "/" after the host, before
// "?" or "#"), or "".
std::string_view PathOf(std::string_view url) {
  const size_t scheme = url.find("://");
  if (scheme == std::string_view::npos) {
    return std::string_view();
  }
  std::string_view rest = url.substr(scheme + 3);
  const size_t slash = rest.find('/');
  if (slash == std::string_view::npos) {
    return std::string_view();
  }
  rest = rest.substr(slash);
  const size_t end = rest.find_first_of("?#");
  return end == std::string_view::npos ? rest : rest.substr(0, end);
}

std::string WithoutWww(std::string host) {
  if (host.rfind("www.", 0) == 0) {
    host.erase(0, 4);
  }
  return host;
}

}  // namespace

std::string ResultHost(std::string_view url) {
  if (url.size() > kMaxResultUrlBytes || !IsHttpUrl(url)) {
    return std::string();
  }
  std::string_view rest = url.substr(url.find("://") + 3);
  const size_t end = rest.find_first_of("/?#");
  std::string_view authority =
      end == std::string_view::npos ? rest : rest.substr(0, end);
  if (authority.find('@') != std::string_view::npos) {
    return std::string();
  }
  const size_t colon = authority.find(':');
  if (colon != std::string_view::npos) {
    const std::string_view port = authority.substr(colon + 1);
    if (port.empty() || port.size() > 5 ||
        !std::all_of(port.begin(), port.end(),
                     [](char c) { return c >= '0' && c <= '9'; })) {
      return std::string();
    }
    authority = authority.substr(0, colon);
  }
  if (!authority.empty() && authority.back() == '.') {
    authority.remove_suffix(1);
  }
  if (authority.empty() || authority.size() > 253) {
    return std::string();
  }
  std::string host;
  host.reserve(authority.size());
  bool letter = false;
  for (char c : authority) {
    c = Lower(c);
    if ((c >= 'a' && c <= 'z') || c == '-') {
      letter = true;
    } else if (!(c >= '0' && c <= '9') && c != '.') {
      return std::string();
    }
    host.push_back(c);
  }
  // An IP address (all digits and dots), or a name without a dot.
  if (!letter || host.find('.') == std::string::npos ||
      host.find("..") != std::string::npos || host.front() == '.' ||
      host == "localhost" || EndsWith(host, ".localhost") ||
      EndsWith(host, ".local") || EndsWith(host, ".internal")) {
    return std::string();
  }
  // A numeric last label is an IP address, not a site.
  const size_t last_dot = host.rfind('.');
  const std::string_view tld = std::string_view(host).substr(last_dot + 1);
  if (tld.empty() || std::all_of(tld.begin(), tld.end(),
                                 [](char c) { return c >= '0' && c <= '9'; })) {
    return std::string();
  }
  return host;
}

std::string SiteLabel(std::string_view host) {
  if (host.empty()) {
    return std::string();
  }
  std::string_view rest = host;
  for (std::string_view suffix : kTwoPartSuffixes) {
    if (rest.size() > suffix.size() + 1 && EndsWith(rest, suffix) &&
        rest[rest.size() - suffix.size() - 1] == '.') {
      rest = rest.substr(0, rest.size() - suffix.size() - 1);
      const size_t dot = rest.rfind('.');
      return std::string(dot == std::string_view::npos ? rest
                                                       : rest.substr(dot + 1));
    }
  }
  const size_t last = rest.rfind('.');
  if (last == std::string_view::npos) {
    return std::string(rest);
  }
  rest = rest.substr(0, last);
  const size_t dot = rest.rfind('.');
  return std::string(dot == std::string_view::npos ? rest
                                                   : rest.substr(dot + 1));
}

std::string UnwrapResultUrl(std::string_view url) {
  if (url.size() > kMaxResultUrlBytes) {
    return std::string();
  }
  const std::string_view query = QueryOf(url);
  // Google "/url?q=" or "url=", DuckDuckGo "uddg=", others "u=" / "url=".
  for (std::string_view name : {"uddg", "q", "url", "u"}) {
    const std::optional<std::string_view> raw = QueryValue(query, name);
    if (!raw) {
      continue;
    }
    std::string value = PercentDecode(*raw);
    // Bing: "a1" then the address in base64.
    if (name == "u" && value.rfind("a1", 0) == 0) {
      const std::optional<std::string> decoded =
          Base64Decode(std::string_view(value).substr(2));
      if (decoded) {
        value = *decoded;
      }
    }
    if (IsHttpUrl(value) && value.size() <= kMaxResultUrlBytes) {
      return value;
    }
  }
  // Yahoo: ".../RU=<address>/RK=...".
  const std::string_view path = PathOf(url);
  const size_t ru = path.find("/RU=");
  if (ru != std::string_view::npos) {
    std::string_view raw = path.substr(ru + 4);
    const size_t end = raw.find("/R");
    if (end != std::string_view::npos) {
      raw = raw.substr(0, end);
    }
    const std::string value = PercentDecode(raw);
    if (IsHttpUrl(value) && value.size() <= kMaxResultUrlBytes) {
      return value;
    }
  }
  return std::string(url);
}

bool LooksLikeDownload(std::string_view url) {
  std::string path(PathOf(url));
  for (char& c : path) {
    c = Lower(c);
  }
  for (std::string_view extension : kDownloadExtensions) {
    if (EndsWith(path, extension)) {
      return true;
    }
  }
  return false;
}

std::vector<WebSource> ChooseWebSources(const std::vector<ResultLink>& links,
                                        std::string_view results_host,
                                        size_t max) {
  const std::string engine = SiteLabel(
      ResultHost(std::string("https://") +
                 std::string(results_host.substr(
                     0, std::min<size_t>(results_host.size(), 253)))));
  struct Candidate {
    WebSource source;
    bool heading = false;
  };
  std::vector<Candidate> candidates;
  const size_t count = std::min(links.size(), kMaxResultLinks);
  for (size_t i = 0; i < count; ++i) {
    const ResultLink& link = links[i];
    std::string url(link.url);
    std::string host = ResultHost(url);
    if (host.empty()) {
      continue;
    }
    std::string label = SiteLabel(host);
    if (!engine.empty() && label == engine) {
      // The engine's own link: a redirect to a result, or its own page.
      url = UnwrapResultUrl(url);
      host = ResultHost(url);
      label = SiteLabel(host);
      if (host.empty() || label == engine) {
        continue;
      }
    }
    if (std::find(kAdSites.begin(), kAdSites.end(), label) != kAdSites.end() ||
        LooksLikeDownload(url)) {
      continue;
    }
    std::string title =
        link.text.substr(0, std::min(link.text.size(), kMaxResultTextBytes));
    if (title.size() < kMinResultTextBytes) {
      continue;
    }
    Candidate candidate;
    candidate.source.url = std::move(url);
    candidate.source.host = WithoutWww(std::move(host));
    candidate.source.title = std::move(title);
    candidate.heading = link.heading;
    candidates.push_back(std::move(candidate));
  }
  // Result titles first when the page marks enough of them; else every
  // link, in the page's order.
  const size_t headings =
      std::count_if(candidates.begin(), candidates.end(),
                    [](const Candidate& c) { return c.heading; });
  const bool titles_only = headings >= std::min<size_t>(2, max);
  std::vector<WebSource> sources;
  for (Candidate& candidate : candidates) {
    if (sources.size() >= max) {
      break;
    }
    if (titles_only && !candidate.heading) {
      continue;
    }
    const bool seen = std::any_of(sources.begin(), sources.end(),
                                  [&](const WebSource& source) {
                                    return source.host == candidate.source.host;
                                  });
    if (!seen) {
      sources.push_back(std::move(candidate.source));
    }
  }
  return sources;
}

}  // namespace voice
}  // namespace molt_ai
