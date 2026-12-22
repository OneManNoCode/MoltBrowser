// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_web_results.h"

#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace voice {
namespace {

ResultLink Link(std::string url, std::string text, bool heading = true) {
  ResultLink link;
  link.url = std::move(url);
  link.text = std::move(text);
  link.heading = heading;
  return link;
}

TEST(VoiceWebResultsTest, OnlyPlainWebHosts) {
  EXPECT_EQ(ResultHost("https://Www.Example.COM/a?b"), "www.example.com");
  EXPECT_EQ(ResultHost("http://example.org:8080/x"), "example.org");
  EXPECT_EQ(ResultHost("https://en.wikipedia.org"), "en.wikipedia.org");
  for (const char* bad :
       {"ftp://example.com/", "javascript:alert(1)", "https://user@ex.com/",
        "https://user:pw@example.com/", "https://192.168.1.1/",
        "https://10.0.0.1:80/", "https://localhost/", "https://printer.local/",
        "https://intranet/", "https://exa mple.com/", "https://[::1]/",
        "https://example.com:99999999/", "https://ex..com/", "data:text/html,x",
        "https://example.com:/"}) {
    EXPECT_EQ(ResultHost(bad), "") << bad;
  }
  EXPECT_EQ(ResultHost("https://" + std::string(3000, 'a') + ".com/"), "");
}

TEST(VoiceWebResultsTest, SiteLabels) {
  EXPECT_EQ(SiteLabel("www.google.com"), "google");
  EXPECT_EQ(SiteLabel("maps.google.co.uk"), "google");
  EXPECT_EQ(SiteLabel("google.co.uk"), "google");
  EXPECT_EQ(SiteLabel("search.brave.com"), "brave");
  EXPECT_EQ(SiteLabel("r.search.yahoo.com"), "yahoo");
  EXPECT_EQ(SiteLabel("duckduckgo.com"), "duckduckgo");
  EXPECT_EQ(SiteLabel("en.wikipedia.org"), "wikipedia");
  EXPECT_EQ(SiteLabel("bbc.co.uk"), "bbc");
  EXPECT_EQ(SiteLabel("co.uk"), "co");
  EXPECT_EQ(SiteLabel(""), "");
}

TEST(VoiceWebResultsTest, RedirectsUnwrapped) {
  EXPECT_EQ(UnwrapResultUrl("https://www.google.com/url?sa=t&q=https%3A%2F%2F"
                            "example.com%2Fa%3Fb%3D1&ved=x"),
            "https://example.com/a?b=1");
  EXPECT_EQ(UnwrapResultUrl("https://duckduckgo.com/l/?uddg=https%3A%2F%2Fnasa"
                            ".gov%2Fmoon&rut=abc"),
            "https://nasa.gov/moon");
  // Bing: "a1" and the address in base64 ("https://example.com/page").
  EXPECT_EQ(UnwrapResultUrl("https://www.bing.com/ck/a?!&&p=1&u=a1aHR0cHM6Ly9l"
                            "eGFtcGxlLmNvbS9wYWdl&ntb=1"),
            "https://example.com/page");
  EXPECT_EQ(UnwrapResultUrl("https://r.search.yahoo.com/_ylt=A/RV=2/RE=1/RO=10"
                            "/RU=https%3a%2f%2fexample.org%2fx/RK=2/RS=y"),
            "https://example.org/x");
  // Not a redirect, or one to something other than a web page: unchanged.
  EXPECT_EQ(UnwrapResultUrl("https://www.google.com/search?q=moon"),
            "https://www.google.com/search?q=moon");
  EXPECT_EQ(UnwrapResultUrl("https://g.com/url?q=javascript%3Aalert(1)"),
            "https://g.com/url?q=javascript%3Aalert(1)");
  // Broken escapes and base64 don't crash.
  EXPECT_EQ(UnwrapResultUrl("https://b.com/ck/a?u=a1%%%"),
            "https://b.com/ck/a?u=a1%%%");
  EXPECT_EQ(UnwrapResultUrl("https://g.com/url?q=%"), "https://g.com/url?q=%");
}

TEST(VoiceWebResultsTest, DownloadsLeftOut) {
  EXPECT_TRUE(LooksLikeDownload("https://e.com/setup.EXE"));
  EXPECT_TRUE(LooksLikeDownload("https://e.com/a/report.pdf?x=1"));
  EXPECT_TRUE(LooksLikeDownload("https://e.com/app.dmg#top"));
  EXPECT_FALSE(LooksLikeDownload("https://e.com/docs/pdf-guide"));
  EXPECT_FALSE(LooksLikeDownload("https://e.com/?file=a.exe"));
  EXPECT_FALSE(LooksLikeDownload("https://e.com"));
}

TEST(VoiceWebResultsTest, ChoosesTheResults) {
  const std::vector<ResultLink> links = {
      // The engine's own pages and ads.
      Link("https://www.google.com/search?q=moon+images", "Images for moon"),
      Link("https://maps.google.com/?q=moon", "Maps for the moon here"),
      Link("https://www.googleadservices.com/pagead/aclk?x", "Buy moon rocks"),
      Link("https://accounts.google.com/ServiceLogin", "Sign in to Google"),
      // Results, one wrapped in a redirect, one site twice.
      Link("https://en.wikipedia.org/wiki/Moon", "Moon - Wikipedia"),
      Link("https://www.google.com/url?q=https%3A%2F%2Fscience.nasa.gov%2Fmoon"
           "&sa=U",
           "Earth's Moon - NASA Science"),
      Link("https://en.wikipedia.org/wiki/Moon_landing", "Moon landing - Wiki"),
      Link("https://example.com/moon.pdf", "Moon facts (PDF file)"),
      Link("https://192.168.0.1/moon", "Router moon page title"),
      Link("https://www.britannica.com/place/Moon", "Moon | Britannica"),
      Link("https://fourth.example/moon", "A fourth moon result"),
      // A navigation link, not a title.
      Link("https://www.nationalgeographic.com/", "National Geographic home",
           false),
  };
  const std::vector<WebSource> sources =
      ChooseWebSources(links, "www.google.com");
  ASSERT_EQ(sources.size(), 3u);
  EXPECT_EQ(sources[0].url, "https://en.wikipedia.org/wiki/Moon");
  EXPECT_EQ(sources[0].host, "en.wikipedia.org");
  EXPECT_EQ(sources[0].title, "Moon - Wikipedia");
  EXPECT_EQ(sources[1].url, "https://science.nasa.gov/moon");
  EXPECT_EQ(sources[2].host, "britannica.com");

  // Fewer titles than that: every link counts.
  const std::vector<WebSource> plain = ChooseWebSources(
      {Link("https://a.example/x", "First plain result", false),
       Link("https://search.brave.com/search?q=y", "More results", false),
       Link("https://b.example/y", "Second plain result", false),
       Link("https://c.example/", "tiny", false)},
      "search.brave.com", 2);
  ASSERT_EQ(plain.size(), 2u);
  EXPECT_EQ(plain[0].host, "a.example");
  EXPECT_EQ(plain[1].host, "b.example");

  EXPECT_TRUE(ChooseWebSources({}, "duckduckgo.com").empty());
  EXPECT_TRUE(ChooseWebSources(links, "www.google.com", 0).empty());
}

TEST(VoiceWebResultsTest, HostileLinksStayBounded) {
  std::vector<ResultLink> links;
  for (int i = 0; i < 500; ++i) {
    links.push_back(Link(
        "https://s" + std::to_string(i) + ".example/" + std::string(5000, 'a'),
        std::string(5000, 't')));
  }
  links.push_back(Link("https://late.example/", "Past the links read"));
  const std::vector<WebSource> sources = ChooseWebSources(links, "e.com");
  EXPECT_TRUE(sources.empty());  // Every address is too long.
  for (ResultLink& link : links) {
    link.url = "https://x" + std::to_string(links.size()) + ".example/";
  }
  links[0].url = "https://first.example/";
  const std::vector<WebSource> titles = ChooseWebSources(links, "e.com");
  ASSERT_EQ(titles.size(), 2u);
  EXPECT_EQ(titles[0].host, "first.example");
  EXPECT_EQ(titles[0].title.size(), kMaxResultTextBytes);
}

}  // namespace
}  // namespace voice
}  // namespace molt_ai
