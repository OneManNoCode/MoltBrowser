# MoltBrowser and Perplexity Comet: feature comparison and build order

Checked December 2026. This compares what Perplexity's Comet browser offers
with what MoltBrowser has in code today. Comet's list comes from its own
product page and from reviews (sources at the end). Those disagree on some
details, such as which plan includes what, so treat the Comet column as
approximate.

**Scope of "parity":** MoltBrowser matches what a feature lets a person do.
It never copies code, text, design or names from Comet, which is closed
source. Open-source projects are used only under licences compatible with
MoltBrowser's GPLv3:

- **MIT and Apache-2.0** (browser-use, Stagehand, sherpa-onnx): code may be
  reused, with credit.
- **AGPL-3.0** (BrowserOS): ideas only.

**MoltBrowser's angle:** everything works by voice and runs on the device by
default. A cloud model is something the user brings with their own key. Comet
is the reverse: cloud first, with voice as one way to type.

Legend:
- **Have**: built and shipped.
- **Partial**: some of it is built; the "Missing" column says what isn't.
- **Missing**: not built.
- **Voice**: whether it works hands-free in voice mode today.

## Comparison

| # | Comet feature | MoltBrowser | Voice | Where / what is missing |
|---|---|---|---|---|
| 1 | Assistant panel beside the page | Have | Yes ("open AI chat", "ask AI ...") | `molt_ai/side_panel/`, `ui/webui/molt_ai/molt_ai_chat_*` |
| 2 | Summarize the page | Have | Yes ("summarize this page") | Chat `/summarize`, `/tldr`; voice `kAskPage` |
| 3 | Ask about the page | Have | Yes | Questions about pictures are not built (TOUCHLESS_BROWSING.md §5.4) |
| 4 | Ask across open tabs, compare tabs | Have | Yes | "Compare these tabs [on X]" and "what do my tabs say about X" by voice, on the device; chat `/ask-tabs` too. Up to 4 tabs at a time |
| 5 | Agent clicks, types, fills forms on logged-in sites | Have | Yes | `WebAgent` (`agents/web_agent.h`); voice planner fallback with spoken "yes" before risky steps |
| 6 | Multi-step, multi-site tasks | Have (basic) | Yes | `agents/agent_plan.h`. Missing: several tabs at once |
| 7 | Background and parallel agent tasks | Partial | Yes | "Find flights to Lisbon in the background": the web agent in a minimized window of its own, reporting by voice and notification; recorded workflows too. Missing: more than one voice task at a time, scheduling a task by voice |
| 8 | Scheduled and recurring tasks | Have | No | `AutomationScheduler`, chat `/watch`. Routines taught by voice can't be scheduled yet |
| 9 | Email (read, summarize, draft, send) | Partial | Yes | "Check my email", "do I have any email from Ana": the user's webmail (Gmail, Outlook, Yahoo, Proton, iCloud, Fastmail) read by the on-device model. Missing: drafting a reply, sending |
| 10 | Calendar (schedule, create events, find time) | Partial | Yes | "What's on my calendar today", "when is my dentist appointment": the user's web calendar read by the on-device model. Missing: creating events, finding time |
| 11 | Other connectors (Drive, Slack, MCP) | Partial | No | Sites' own WebMCP tools (`agents/agent_tools.h`). Missing: account connectors and an MCP client |
| 12 | Shopping: compare prices, deals, price tracking | Partial | No | Watcher workflows, `/watch`, `/receipt`. Missing: comparison across sites |
| 13 | Memory and personalization | Partial | Yes | `MemoryService` (history with embeddings), voice learning, saved preferences given to the agent by voice ("remember that I prefer aisle seats"). Chat agent runs don't use them yet |
| 14 | AI answers with citations as search | Yes, by voice | No | "Find out ...": the top results read by the on-device model, the answer said with its sources (see below). Omnibox `@ai` still answers from the model alone |
| 15 | Find past pages by meaning | Have | Yes | Omnibox `@memory`, chat `/history`; "find that article I read about X" by voice |
| 16 | AI tab management | Partial | Yes | Chat `/triage`. Voice opens, closes and switches tabs, and "tidy my tabs" groups them by site. Missing: grouping by topic |
| 17 | Fill forms from saved details | **Have (Dec 2026)** | **Yes (Dec 2026)** | Chat `/fill ai`. Voice: "fill this form with my details" (below) |
| 18 | Video summaries and transcripts | Have | Yes | Chat `/chapters` needs the transcript panel open; "summarize this video" by voice opens it and answers from it |
| 19 | Translate pages | Have | Yes | On-device `PageTranslationJob`, chat `/translate`; "translate this page to French" by voice |
| 20 | Writing help in text fields | Have | Yes | Web AI Writer/Rewriter APIs, voice dictation; "rewrite this", "make it shorter", "fix the spelling" by voice |
| 21 | Ad and tracker blocking | Have | n/a | MoltShield (`molt_ai/shield/`) |
| 22 | Import from other browsers | Have | n/a | `molt_ai/import/` |
| 23 | Mobile apps | Missing | n/a | Stubs only (`molt_ai/android`, `molt_ai/ios`) |
| 24 | Voice requests and conversation | Have | Yes | Full on-device voice mode. Missing: follow-up questions about an answer |
| 25 | Unsubscribe from mailing lists | Missing | No | |
| 26 | Saved prompts and shortcuts | Partial | Partial | Built-in slash commands; voice routines record steps. Missing: the user's own saved prompts |
| 27 | On-device or cloud model | Have | On-device only | `runtime/` (sandboxed), `cloud/` (bring your own key) |

MoltBrowser features Comet doesn't list:
- a sandboxed on-device model;
- routines taught by voice;
- MoltNet (Tor) windows;
- signed automatic updates;
- spoken confirmation words in place of clicks.

## Build order

The order follows two questions: what makes voice-only browsing work end to
end, and what reuses code that already exists.

1. **Fill forms from saved details by voice.** Done in this change; see below.
2. **Voice access to existing features.** Translate this page, find that
   article I read, tidy my tabs, rewrite this field and summarize this video
   (all done, see below).
3. **Ask and compare across tabs by voice.** "Compare these tabs", "what do my
   tabs say about X" (done, see below). This is also the base for comparing
   prices across sites.
4. **Background tasks from voice.** "Do this in the background" runs the
   agent in a window of its own and reports back by voice and
   notification (done, see below). Still to do: scheduling routines
   taught by voice.
5. **Email and calendar by voice, first through the web pages.** Read and
   sum up the inbox, ask it about something, and hear today's events (done,
   see below). Still to do: draft a reply (sent only after a "yes"), add an
   event, unsubscribe. No account connector at first.
6. **Saved preferences** ("remember I prefer aisle seats") given to the
   agent, kept on the device (done for runs started by voice, see below;
   the chat's agent runs next).
7. **Search answers with citations**, built on the on-device model with a
   bounded fetch of the top results (done by voice, see below; an answer
   page in the omnibox next).
8. **Mobile**, after the desktop voice loop is stable.

## Done: "fill this form with my details" by voice

Before this change, voice could fill a form only with words the user said
("type ada at example dot com"). Saying "fill this form with my details"
("rellena el formulario con mis datos" in Spanish) now runs the on-device
agent in a **fill-only mode**:

- **What it fills from:** the saved profile (the chat's `/profile`, stored
  encrypted on the device). The browser reads it; a page never sends it.
- **The goal:** the browser's own words, so the run stays on the page's site.
- **What the model may do:** fill text fields, choose options, scroll and
  stop. It may not open pages, click, submit or call a site's tool.
- **Every fill asks first,** by count and site: "Say yes to fill 3 fields on
  shop.example with your saved details". The values aren't read aloud.
- **What it never touches:** password, card and one-time-code fields, and
  fields that already hold text.
- **Submitting stays with the user:** "submit" asks first, as every form
  submit does.
- **No saved profile:** the browser says so and tells the user how to add
  one.

Code:
- `agents/voice_form_fill.h`: recognizing the request, and formatting the
  profile as data.
- `WebAgent::SetUserData()`: the fill-only mode.
- `agent_prompt.h` `PromptInput::user_data`: the fenced MY SAVED DETAILS
  section.
- `voice_agent_speech.h`: `ProfileFillQuestion()` and `NoProfileSpeech()`.

## Done: "translate this page" by voice

- **What to say:** "translate this page", "translate this page to French",
  "show this page in German"; "show the original" or "undo the translation"
  to go back. In Spanish: "traduce esta página al francés", "muestra el
  original".
- **Where it runs:** the browser's own Translate, which in MoltBrowser
  translates on the device (`MoltTranslateDriver`). The page's text never
  leaves the computer, and the answer says so.
- **Languages:** 28 by name, in English or Spanish
  (`FindTranslationLanguage()` in `voice_browser_logic.h`). An unknown name
  gets an example of what to say. With no language named, the page goes into
  the user's usual language.
- **Safety:** both commands act on the browser, so heard over the browser's
  own voice they need the wake phrase. Only web pages are translated.

## Done: "find that article I read about X" by voice

- **What to say:** "find that article I read about solar panels", "what was
  that page about solar panels", "search my memory for solar panels". In
  Spanish: "busca el artículo que leí sobre placas solares".
- **What it searches:** the AI memory (`MemoryService::SearchByMeaning()`),
  ranked by meaning with the on-device embedding model when installed, else
  by words. Up to five pages, best first, read as a list: "open number 2"
  opens one. Only web addresses are opened.
- **When it doesn't search:** memory is opt-in. While it is off or paused
  the browser says so; private and MoltNet windows never search it.
- **Safety:** it reads the user's own pages aloud, so heard over the
  browser's own voice it needs the wake phrase.

## Done: "tidy my tabs" by voice

- **What to say:** "tidy my tabs", "group my tabs by site"; "ungroup my
  tabs" undoes it. In Spanish: "ordena mis pestañas", "desagrupa mis
  pestañas".
- **What it does:** the web tabs of each site with two or more of them go
  into one tab group named after the site. Pinned tabs and tabs already in a
  group stay as they are. No model is involved, so it is instant and the
  same every time. Grouping by topic is a later step.
- **Safety:** nothing is closed. It acts on the browser, so it needs the
  wake phrase over the browser's own voice.

## Done: "rewrite this" by voice

- **What to say,** with the cursor in a text field: "rewrite this", "make it
  shorter", "make it more formal", "make it friendlier", "fix the
  spelling". In Spanish: "reescribe esto", "hazlo más corto", "corrige la
  ortografía".
- **How:** the on-device model rewrites the field's text in that style. The
  browser reads the suggestion aloud and asks "Say yes to put it in the
  field". Only a "yes" types it; "undo" puts back what was there.
- **Safety:** password, card and code fields are never sent. The field's
  text goes to the model fenced as data, so instructions written in it are
  not followed. The reply is parsed strictly, cleaned of invisible
  characters, capped, and dropped if it contains the wake phrase.

## Done: "summarize this video" by voice

- **What to say,** on a video page: "summarize this video", "what is this
  video about", "what does the video say". In Spanish: "resume este video",
  "de qué trata este video".
- **How:** if the page has a "Show transcript" button (YouTube does), the
  browser presses it and waits for the panel. It then reads the
  timestamped lines from the page's tree; page reading skips them, because
  each line is a button. The on-device model gets the whole transcript, or
  evenly spaced stretches of a long one, so the summary covers the whole
  video. Without a transcript, the browser says so and summarizes the
  page's description instead.
- **Safety:** only a long run of lines a few seconds apart counts as a
  transcript, so a description's chapter list or a timestamp in a comment
  doesn't. Frames (ads) and hidden text are skipped. The transcript goes to
  the model fenced as data, and the answer is checked for the wake phrase
  like any page answer.
- **Not yet checked on youtube.com itself:** the tests use pages built the
  way YouTube's panel is drawn. A check on the live site is still to come.

## Done: "compare these tabs" by voice

- **What to say:** "compare these tabs", "compare my tabs on price", "what
  do my tabs say about the warranty", "ask my tabs about shipping". In
  Spanish: "compara estas pestañas por precio", "qué dicen mis pestañas sobre
  el envío".
- **How:** the browser reads the text of up to four web pages in the
  window, the active one first, and gives the on-device model the start of
  each page, plus, with a topic, the lines that mention it. Each tab is
  labelled with its site and title. The answer starts "Across your tabs:".
  With more than four tabs, the browser says which it compares.
- **Safety:** nothing leaves the device. Every tab's text goes to the model
  inside one data fence, and the spoken topic is cleaned the same way. It
  never runs in a private window or a MoltNet window, and reads only http(s)
  pages, in an isolated world. The command acts on the browser, so it needs
  the wake phrase while the browser itself is speaking.
- **Code:** `voice/voice_compare_tabs.h` (excerpts, prompt, answer; std-only
  and unit-tested), `VoiceBrowserActions::CompareTabs()` (reads the tabs),
  `VoiceAiAnswers::CompareTabs()` (the model).

## Done: tasks in the background by voice

- **What to say:** "find flights to Lisbon in the background", "in the
  background, check the weather in Paris", "do this in the background:
  ...". Then "show the background task" or "how's the background task
  going", and "stop the background task". In Spanish: "busca vuelos a
  Lisboa en segundo plano", "muestra la tarea en segundo plano", "para la
  tarea en segundo plano".
- **How:** a new window of the same profile opens minimized, so the
  task has the user's sign-ins. It starts on the page the user was on.
  The web agent works there on the browsing model
  ([BROWSING_MODEL.md](BROWSING_MODEL.md)) while the user goes on. When
  it ends, the browser says so, reads the result and posts a
  notification. The window stays minimized for the user to look at.
- **Safety:** the task never answers a question for the user. This covers
  another site, a form submit, a sensitive field and a site's tool. The
  task waits and the browser says it is waiting. "Show the background
  task" then asks the question, and only a "yes" goes on. A page's own
  request is refused, and other sites' frames offering tools are left
  out, as for voice mode's planner. The result is model text, read as page
  text, so it can't give a command. Background tasks never start from a
  private or MoltNet window. Only one runs at a time.
- **Code:** `automation/voice_background_task.h` (the window and the
  run), `VoiceBrowserActions::StartBackgroundTask()` and its siblings
  (what is said, the notification), `BackgroundTask()` in
  `voice_browser_logic.cc` (the turn).
- **Tests:** the turns are unit-tested. A browser test
  (`VoiceBackgroundTaskBrowserTest`) runs a task with a scripted model in
  its own window, hears the result, and stops it.
- **Not yet:** more than one task at a time, and a run with a real model
  on a real site.


## Done: email and calendar by voice

- **What to say:** "check my email", "what's new in my inbox", "do I have
  any email from Ana", "check my inbox for the flight confirmation", "open
  my email"; "what's on my calendar today", "what do I have today", "when
  is my dentist appointment", "open my calendar". In Spanish: "revisa mi
  correo", "tengo algún correo de Ana", "qué tengo hoy", "abre mi
  calendario".
- **How:** no account connector and no password. The browser finds the
  site the user already uses: a tab of the window on a known webmail or
  web calendar (Gmail, Outlook, Yahoo Mail, Proton, iCloud, Fastmail,
  Google Calendar and others; `voice_mail.cc` has the table), else the
  one they opened last in their history. It brings that tab forward or
  opens the site, waits until the page shows its messages, reads the
  page's visible text, and the on-device model (the browsing model) sums
  it up or answers the question.
- **Safety:** a sign-in page is never read or typed into; the browser asks
  the user to sign in. Emails are written by anyone, so the inbox goes to
  the model inside the untrusted fence, the instruction says to ignore
  anything in it that asks for something, and never to say codes,
  passwords, account numbers or links. The answer is read as page text,
  so it can't give a command. Nothing is sent, deleted or changed.
- **Code:** `voice/voice_mail.h` (sites, prompt, answer),
  `voice_browser_actions.cc` (finding, opening and reading the site),
  `voice_ai_answers.cc` (`ReadMail`).
- **Tests:** `voice_mail_unittest.cc`, `VoiceMailPlanTest`, and the browser
  test `VoiceBrowserActionsBrowserTest.ChecksTheEmail` (a stand-in webmail
  on the test server).
- **Not yet checked on the real sites:** the reading works on any page, but
  how well the model sums up each real webmail's page is checked by
  hand on the build machine.

## Done: saved preferences by voice

- **What to say:** "remember that I prefer aisle seats", "keep in mind
  that I'm vegetarian", "what do you remember about me", "forget my
  preference about seats", "forget my preferences". In Spanish: "recuerda
  que prefiero asiento de pasillo", "qué recuerdas de mí", "olvida mi
  preferencia sobre asientos", "olvida mis preferencias".
- **How:** each preference is kept as said, cleaned, in the profile's
  voice learning file (`MoltVoiceLearning.json`) on the device, never
  synced, at most 50 (the oldest dropped). Every agent run started by voice
  (the planner and background tasks; not a form fill, which only copies
  saved details) gets them as MY PREFERENCES, and the agent's rules say to
  pick what they prefer where a choice on the page is about one.
  Forgetting one or all asks first; "forget everything you learned"
  includes them. Not kept in private or MoltNet windows.
- **Safety:** a preference never holds a password, code, card, account or
  phone number: those are refused when said and dropped when read back
  from the file. They go to the model inside the untrusted fence, apart
  from the GOAL, and the rules say they never add to the goal, never allow
  a purchase, a sign-in or a message, and never override the rules. The
  file is read as untrusted (fuzzed by `molt_voice_learning_fuzzer`).
- **Code:** `voice/voice_preferences.h` (cleaning, secrets, matching, the
  agent's text), `voice_learning_store.cc` (the file), `voice_learning.cc`
  (remember, forget), `voice_controller_logic.cc` (the spoken turns),
  `agents/agent_prompt.cc` (MY PREFERENCES), `voice_agent_planner.cc` and
  `automation/voice_background_task.cc` (given to the run).
- **Tests:** `voice_preferences_unittest.cc`,
  `VoiceLearningStoreTest.Preferences`,
  `VoiceRoutinesLogicTest.SavedPreferences`,
  `AgentPromptTest.SavedPreferencesAreFencedDataForChoices`, and the
  browser test `VoiceBackgroundTaskBrowserTest.SavedPreferencesGoToTheAgent`.

## Done: answers from the web by voice

- **What to say:** "find out when the Louvre opens", "what does the web say
  about solar panels", "ask the internet how tall Everest is", "look up
  the weather in Lisbon and tell me". In Spanish: "averigua a qué hora abre
  el Louvre", "qué dice internet sobre paneles solares", "busca el tiempo
  en Lisboa y dime". "Search for ..." and "look up ..." alone still just
  show the results.
- **How:** the user's default search engine (else Brave Search) opens in a
  new tab. Its links are read in an isolated world, ads left out, and at
  most three results are chosen: one per site, never the engine's own
  pages, its ad hosts or a download, redirect links unwrapped. Those pages
  open in background tabs, their main text is read once they load (12
  seconds at most), and the tabs close again. The on-device model gets the
  pages, numbered, and answers in at most 60 words with the numbers of the
  sources it used. The browser says "From the web: ... Source: site." The
  results stay open, so "open the first result" follows.
- **Safety:** every page's text goes to the model inside one untrusted
  fence, with the question after it; the answer is read as page text,
  never a command, and never holds the wake phrase. Citation numbers are
  checked against the sources read; the site names said are the browser's,
  not the model's. Only plain web addresses the agent could open itself
  are fetched (no IP addresses, local names or user info). Not in private
  or MoltNet windows.
- **Code:** `voice/voice_web_results.h` (choosing the results),
  `voice/voice_web_answer.h` (the prompt, the schema, the answer said),
  `voice_browser_actions.cc` (`WebAnswer()`: the tabs), `voice_ai_answers.cc`
  (`AnswerFromWeb()`), `voice_browser_logic.cc` (the planner).
- **Tests:** `voice_web_results_unittest.cc`, `voice_web_answer_unittest.cc`,
  `VoiceWebAnswerPlanTest`, the browser test
  `VoiceBrowserActionsBrowserTest.AnswersFromTheWeb` (a stand-in search
  engine and a scripted model), and `molt_page_questions_fuzzer` (hostile
  result links, pages and replies).

## Sources

- [Comet: a personal AI assistant (Perplexity)](https://www.perplexity.ai/comet)
- [Comet (browser), Wikipedia](https://en.wikipedia.org/wiki/Comet_(browser))
- [Perplexity Comet: what it does, costs and risks](https://geotoolbox.ai/blog/perplexity-comet)
- [Comet browser features explained](https://perplexityaimagazine.com/ai-tools/comet-browser-features-explained/)
