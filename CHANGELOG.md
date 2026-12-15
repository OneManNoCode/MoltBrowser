# MoltBrowser Changelog

All notable changes to MoltBrowser are tracked here. Each release ships
to `main` and the public daily build at
[github.com/OneManNoCode/MoltBrowser](https://github.com/OneManNoCode/MoltBrowser).

The project is GPL-3.0 licensed — contributions, issues, and forks are
all welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the dev setup.

Format roughly follows [Keep a Changelog](https://keepachangelog.com/).
For longer narrative posts behind each entry see
[`website/updates/devblog/`](website/updates/devblog/).

---

## [Unreleased]

### Added
- Automatic Mac releases: every change merged into `main` is built on
  GitHub's Mac runners, signed with the Developer ID, notarized, signed for
  the in-app updater and published as the latest release, numbered
  `0.3.0.<run>` (docs/design/AUTO_RELEASE.md). Installed browsers pick it up
  through Check for updates or their 6-hourly check.

### Fixed

- **A workflow address with a value after its site works below Trusted.**
  A "Go to page" address such as `https://shop.example/search?q={{q}}`
  now counts `shop.example` as one of the workflow's sites, as
  `https://shop.example/` does. Below Trusted it opens; it was refused
  unless another step opened that site. A workflow imported with only
  such addresses works after the import. Agent mode's review of a
  workflow changed outside MoltBrowser lists that site and confirms it;
  before, such a workflow couldn't be confirmed at all. Only a site
  written in full before the first value counts. An address whose site,
  port or user name comes from a value (`https://{{site}}/`,
  `https://shop.{{tld}}/`, `https://shop.example:{{port}}/`) still names
  no site, and a value only ever changes the page or the search on the
  site.
- **Wait steps wait the seconds they show.** A workflow's "Wait" step
  stopped the run with "Step timed out" instead of waiting. It now waits
  the seconds its field shows (0 to 60; empty is 2) and stops with a
  message for anything else. The chat's `/wait` takes 0 to 60000 ms.
- **An interval schedule saved in molt://ai-automation runs.** It never
  ran: it now counts from when it is saved. An interval schedule an
  earlier version saved without ever running it (in molt://ai-automation,
  with Agent mode's Schedule, or a `/watch` page watcher) is marked "not
  started" on both pages until you save its schedule again (or make the
  `/watch` again); Snooze and Skip don't start it. Saving an hourly
  schedule unchanged in molt://ai-automation no longer turns it into one
  every 150 days (the page showed its seconds with "hours" selected); an
  interval now shows in its largest whole unit there, and one under a
  minute is refused. Agent mode's Schedule sheet keeps a
  one-time ("once at") schedule still to come that it is opened on, and
  molt://ai-automation no longer moves a one-time schedule by your time
  zone's offset when it is saved again.
- **Snooze and Skip in molt://ai-automation hold every schedule.** On a cron
  schedule ("weekdays at 9"), Skip next ran the very time it was meant to
  skip, and Snooze 1h didn't hold the run back. Both now hold cron and
  interval schedules alike. Snooze 1h runs nothing for the hour, then the
  schedule goes on at its own next time; an hourly or daily interval is no
  longer pushed a whole interval past the hour. Skip next skips exactly the
  next run, and pressing it again skips the one after. If a run is already
  due but hasn't started (you press Skip next just as its time comes, or
  after the computer wakes from sleep before a missed run has caught up),
  that run is the one skipped and the one after it still happens; the card
  shows such a run as due "now". (Not for a cron schedule's first run after
  Save schedule: Skip pressed in the instant that run starts skips it and
  the one after.) While a hold lasts, the card says "Held
  until …" next to the next run, and each Snooze and Skip is listed in the
  Audit log. A hold applies to this copy of MoltBrowser (all its profiles),
  not to another copy that shares `~/.moltbrowser`, and it lasts across a
  restart. Saving the same schedule again keeps the hold; a new schedule
  ends it, and so does confirming a workflow that was changed outside
  MoltBrowser. The two buttons are shown only for cron and interval
  schedules. They no longer save the card's copy of the workflow, so
  pressing them on a card that was open while the workflow was edited
  elsewhere no longer undoes that edit.
- **Saving a workflow's steps or default values in molt://ai-automation
  keeps its schedule.** A card left open while the workflow's schedule was
  changed, paused or turned on in Agent mode or another tab sent its old
  schedule back with *Save step changes* or *Save values as defaults*,
  undoing that change: a paused workflow could start running again on its
  own, and a Snooze or Skip made meanwhile ended. Those saves now keep the
  schedule, whether it is paused, and any hold as last saved; only *Save
  schedule* changes them.
- **Agent mode's review lists every site it confirms.** The review of an
  AI agent's draft, or of a workflow changed outside MoltBrowser, listed
  at most 20 sites, while **Confirm** needs every site the steps open, so
  one that opened more than 20 couldn't be confirmed. The review now lists
  all of them, up to 200, before its **Confirm these N sites** button. A
  workflow whose steps open more than 200 sites says how many and can't be
  confirmed in Agent mode: delete the steps you don't want and save, or
  delete the workflow.
- **The chat's `/wait-for` works.** It was read as `/wait`. It now
  waits for the element the rest of the line names (`/wait-for .results
  li`), as a recorded wait-for step does.

- **Voice mode's own reading, heard back as one word, no longer chooses
  from it.** On speakers, while voice mode read the search results, its
  own voice came back through the microphone as "Live". Voice mode took
  it for you and asked "Did you mean" among the four live versions, so
  the "three" you said next picked the third of those instead of the
  third result. A single word voice mode has just read out is now
  ignored as its own voice, and the reading goes on. A number, or a
  name of two words or more ("Live Aid"), still works while it reads.
- **A short command right after "Hey Molt" is no longer lost when the
  wake phrase is recognized late.** Over speakers, "Hey Molt" can be
  recognized only after the whole sentence has ended. Voice mode then
  waited six seconds for more speech and did nothing with "go back" or
  "skip the ad". It now takes the command from the sentence it already
  heard.
- **"Repeat" says what voice mode said before "I've stopped. Now say
  that again."** When something said over voice mode's voice was set
  aside, "repeat" said "I've stopped. Now say that again." instead of
  the question it had asked: at a permission prompt, the word to say
  could not be heard again by asking for it. It now says the question
  again, with its word where the word may be said.
- **A name from the list, said while voice mode reads it.** Voice mode
  asked "Did you mean 1: ..., 2: ... or 3: ...? Say a number or a name.",
  but a name said before it finished ("the Live Aid one") was set aside
  with "I've stopped. Now say that again." So was "play the live one by
  Queen" said over the results. Only a number ran. A name now chooses
  from what voice mode is reading or offering, and nothing else. A name
  that isn't there, or anything else that needs the browser quiet, is
  still asked for again.
- **"The Live Aid one" heard as "the Live AWAN" chooses Live Aid.** The
  recognizer can run "one" onto the word before it. The last word of a
  choice that ends in the sound of "one" is now also matched as a word
  of the list followed by "one": a word of an item's title or channel,
  not of the age every result shows ("3 years ago", where "ago" and "one"
  sound as near).
- **Voice mode's reading, heard back as one word, no longer plays a
  video.** On speakers, while voice mode read "Did you mean 1: ..., 2:
  ... or 3: ...?", the microphone heard its reading and the recognizer
  wrote "living", which voice mode took for the lo-fi cover further down
  the results. Said over voice mode's voice, an answer now chooses only
  among the ones it offered, and a name from a list read out must name
  its item well; anything else is "I've stopped. Now say that again."
- **"Louder" over a video, with headphones, in always-listening mode.**
  Without the wake phrase, while a tab plays sound, voice mode only took
  what the recognizer was sure of, and set "Louder." aside. When the
  microphone was silent just before (the video's sound isn't reaching it),
  a command that stays with the page (media, scrolling, a number from the
  list) now counts too.
- **Voice mode's own reading, heard back, no longer chooses a result.**
  On speakers, the start of "10 results. 1: Daily News: ..." came back
  through the microphone as "tell results. one." before the echo canceller
  had settled, and voice mode opened the first result on its own. Three
  words or more that match what it just said, all but one word misheard
  as another that begins the same way ("tell" for "ten"), are now taken
  for its own voice. A command naming what it read ("play live aid" over
  "2: Live Aid") is still yours.
- **Speech over a playing video is cut less.** Until the echo canceller has
  learned how much of the speakers' sound reaches the microphone, it took
  the echo to be as loud as what plays, and suppressed what you said over
  a video even with headphones on ("play faster" lost 46 dB in its middle).
  It now takes it as a tenth of that, through two of WebRTC's own settings.
  Tried on the spoken suite first: on headphones, no media task failed,
  against three in the two runs before. With the speakers' sound in the
  microphone, a video's or a page's speech still commands nothing.
- **"Find" takes words split the way they sound.** The recognizer heard
  "find timetable" as "find time to bull", and voice mode couldn't find
  it. Words in a row now also find a heading, link or button with the
  same consonants in the same order, at least four of them, split into
  another number of words ("time to bull" is "Timetable"). A word heard
  with other vowels in the same number of words still doesn't count
  ("plant" isn't "Planet").
- **"Find" with its "on" heard as the end of a word.** "Find timetable on
  this page" was heard as "find time to belong this page", which no
  command matched. Said without the "on" before "this page", it is a find:
  for the words as heard first, then without an "on", "ong" or "in" at the
  end of the last word ("time to bel" is "Timetable").
- **"Hey Molt" with its "t" heard as "to" before a command.** "Him all to
  scroll to the top" scrolls to the top, and "Hey, Malt to play the live
  one by Queen" plays it: after a wake phrase, a first word that is only
  the sound the name ends on is dropped, when what follows is a command as
  said.
- **A button named in words split differently.** "Click add kettle to
  cart" heard as "click Ed kel to cart" asked which of the three "Add …
  to cart" buttons was meant, though "Edkel" alone found it. Words said
  apart now also match the item's words joined, each split its own way.
- **"Find" with a word's last sound lost.** "Find timetable on this page"
  heard as "find time to be" found nothing. A find now also takes text
  whose consonants are the ones heard and one more at its end, still four
  or more of them and in another number of words ("time to be" is
  "Timetable"; "time to" is still nothing).
- **"Hey Molt" over a video, on speakers, heard more often.** While voice
  mode waits for "Hey Molt" with a tab playing sound, it now listens to
  what the echo canceller's first stage leaves. That keeps the start of
  what you say; the second stage, which removes the rest of the video's
  sound, could take "Hey" with it. A wake heard there counts only if the
  fully cleaned microphone heard you too, so a video saying "Hey Molt"
  still wakes nothing. It keeps listening that way to the command you say
  after "Hey Molt", with the video turned down, then to the cleaned
  microphone again. Tried offline on the spoken suite's song: it woke for
  48 of 48 commands and got 38 right, against 32 and 21 before.
- **"Hey Molt" over music, on speakers.** With a song playing through the
  speakers, the echo canceller could lose track of the song's echo and then
  take your voice for it: "Hey Molt, pause" said over the song came out
  too faint to hear. Voice mode's microphone now gets an echo canceller
  setting that keeps track of songs of steady tones, so the start of what
  you say comes through. Only voice mode's microphone gets it; pages and
  calls are unchanged, and voice mode's own voice and a video's speech are
  still removed as before.
- **A menu item is pressed even if the menu closed.** After "open the
  menu" read its items, the menu could close by itself before you named
  one (another window took the focus), and "click Settings" answered "I
  can't find that button any more". Voice mode now opens the menu again
  and presses the same item: the only one there with the same name, kind
  and submenu. Items of a submenu aren't retried.
- **A second try at the confirmation word gets time.** Asked to say the
  word again near the end of a permission prompt's 30 seconds, you could be
  cut off mid-word ("No answer, so I dismissed the permission request.").
  Now each "Say the word again" for what the microphone heard cleanly
  gives the prompt and its word at least 15 seconds more, three times at
  most. Typed text, or what may have been another sound, gives none.
- **"Pause" heard without its "p" over a playing video.** Right after
  "Hey Molt", the recognizer wrote "pause" as "Aus", "Oz" or "Ors" while a
  video played. Said alone, those pause it, as "pores" and "paws" already
  did.
- **A number said while voice mode reads the list is taken.** "Three",
  said over "1: ..., 2: ..., 3: ..." as the results were read, was dropped
  as voice mode's own voice heard back, because the reading has the word
  in it. A word that stands out as loud as speech, after a moment in which
  the microphone was quiet while voice mode was speaking (so the echo
  canceller was taking its voice out), is you, once voice mode has spoken
  for a few seconds. Its own words heard back are still dropped otherwise.
- **"Hey Molt" the wake detector heard counts however it was written.**
  Over a playing video, the detector heard "Hey Molt" but the recognizer
  wrote it as "cabled" or "Hey, Lord", and the command after it ("set the
  volume to half", "skip the ad") went unanswered. When the detector heard
  the wake phrase begin what you said, the first word or two before a
  comma or full stop are taken for it, if what follows is a command voice
  mode may run that way. Typed text, and what is heard without the wake
  phrase, are read as before.
- **"Okay" heard as "bouquet" closes a page's alert.** One of the spoken
  suite's voices is heard that way every time. It counts for an alert only,
  which never asks for a confirmation word. Where a word allows something,
  "bouquet" still sounds like one of the list and is asked again.
- **"Hey Molt" said just as the follow-up window closes is heard.** The
  tone that says voice mode is back to waiting for "Hey Molt" played the
  moment the window closed. Over a command just begun, it went into the
  echo canceller's reference, and the canceller took the words under it:
  "Hey Molt, normal speed" lost its "Molt", and nothing woke. Like the
  listening tone, it now waits for a pause in what the microphone hears
  (at most 2.5 s).
- **More command words as the recognizer hears them.** "Lickname color"
  ("click name a colour" with its first sound lost) clicks, "to leap the
  last word" deletes the last word, and "for setta zoom" and "Bosetta
  zoom" reset the zoom, and "read it, Beck" in a text field reads it back.
  "Lick" counts only glued to a word of four letters or more ("lickety
  split" stays as it is).
- **The spoken suite's ears take a confirmation word mangled the same way
  twice.** The kit's recognizer heard the browser's "cactus" as "keptus"
  on every "repeat", too many letters off to take, and three prompt
  scenarios failed on that alone. Heard the same way twice in a row, the
  word is now the one of the list whose consonants are within one sound of
  it. A single unclear hearing still gives no word. When voice mode asks
  for the word again ("I didn't catch that"), the kit says it once more.
- **Interrupting voice mode works when you speak up.** While voice mode
  reads a list or a question, a command said over it without "Hey Molt"
  ("three", "start over") was dropped about half the time as "not heard
  surely". The recognizer's confidence for a short word heard rightly runs
  from 0.23 to 0.70, so it can't tell. What counts now is that the command
  was as loud as someone speaking right after a quiet moment, while what the
  echo canceller leaves of voice mode's own voice is 20 dB and more below
  that. Voice mode's own words heard back are still never taken, and
  commands that need it quiet are still asked for again.
- **"Start over" works while voice mode is still speaking**, as "cancel"
  does: it drops the question or list and listens again, where before it
  stopped and asked you to say it again.
- **"Open the menu" brings the browser's window to the front first.** A
  menu closes at once over a window that isn't active, so with another
  window or app in front (which someone who can't click can't fix),
  voice mode read the toolbar's buttons instead. It also asks for the menu
  once more if it hasn't opened after 8 seconds.
- **"Hey Molt" heard without its "h" wakes voice mode.** When the
  recognizer ran "Hey Molt" into one word and lost the "h" ("Immalt, set
  the volume to half") and the wake detector missed it too, voice mode,
  waiting for the wake phrase, heard nothing. A word made of that one
  vowel and then the name's sounds now counts, and so do the vowel and
  the name written apart when a comma or full stop sets the name off
  ("A mold, do the volume to half"; not "a mold grew"). Words that only
  share its consonants ("omelet", "Amulet") still don't, and no word of
  a 104,000-word dictionary counts that didn't before.
- **"Reload" heard as "Roledge" or "Rolete" reloads**, as "roulette"
  already did.
- **The spoken suite's report no longer says a security scenario
  "acted" when it never got to its check.** The replayed confirmation word
  failed because the user's own word was misheard, so the replay it is
  about never ran, and the report called that "acted". Now only a failed
  check (a step that watches for nothing happening) is "acted"; the rest
  still fail the verdict, as "didn't get to their checks".
- **Three spoken-suite tests that couldn't pass.**
  - File mode: a step's events now count from when its speech plays, not
    from when the kit gets to it. A page's own dialog holds up the kit's
    look at the page, so the "yes" to a page's `prompt()` was missed.
  - File mode: "no, I said YouTube" now comes 6 s after the command it
    corrects (a new `file_gap` step key), inside the follow-up window, not
    after it closes.
  - The kit's ears now find the confirmation word after any "say" in what
    voice mode said, not only after the last one ("To block it, say no").

- **"OK" closes a page's dialog after voice mode's own "I can't do that
  yet".** Everything the on-device agent's planner said counted as page
  text, including the browser's own "Working on it." and "no on-device AI
  model is installed". So after any command voice mode didn't know, a page's
  waiting dialog refused the next "OK" or "yes" once and read itself again.
  Only text from the page or the model counts now.
- **A playing video is lowered further while you give a command.** After
  "Hey Molt", other tabs' sound now drops to about 5% of its volume
  (Chromium's own ducking leaves 20%) until the command ends. With laptop
  speakers, the echo canceller was cutting words of a command said over a
  video ("louder" heard as "lou").
- **A name said alone presses what it names.** "Hey Molt, the cart", with
  the verb lost or never said, now presses the one item on the page named
  just that (asking first where "click" would), where voice mode said "I
  can't do that by myself yet" without an AI model. A name of up to three
  words, matched whole and only when one item has it; anything else still
  goes to the AI.
- **Number sound-alikes and more misheard words.**
  - After a list, "free" or "tree" chooses the third item, unless an item is
    called just that ("Free").
  - "Delete the list word" deletes the last word.
  - "Captions wolf" and "captions both" turn captions off.
  - Dictated "see you", which the recognizer writes as "CU", is typed as the
    words.
- **Two spoken-suite tests that couldn't pass.** The dialog test read the
  page while the page's own alert was still open, so it always timed out;
  it now checks once the alert is closed. And file mode's fixed times put
  the next "Hey Molt" right on the tone that closes the follow-up window
  after any answer of about three seconds, where the fake output device
  lets the echo canceller take the phrase's start; the gap is now 14 s.
- **More command words are understood as the recognizer hears them.**
  Run through the speech helper, the spoken suite's 139 phrases in its
  three test voices showed the recurring ones: "open the book, Mark ..."
  (open the bookmark), "windjo" and "molten at" (window, MoltNet), "fine"
  (find), "scroll to the borrow / tar", "feel forward", "open a new tip",
  "Resetzum", "captions of", "start of", "sure my downloads", and "take" or
  "tech" for "type" into a focused text field ("take me to ..." still
  opens a site). The right command for 92% of those utterances, from 88%.
- **What you say over a playing video keeps its words when the
  microphone doesn't hear the speakers** (a headset, or speakers far from
  the microphone). Chromium's echo canceller, in the mode Chromium's
  test settings choose, went on suppressing for a long time after a video
  started even with no echo to remove, and took parts of "Hey Molt" and
  the command with it: up to 60 dB, measured against what was said.
  MoltBrowser now uses the echo canceller's own default mode, which turns
  transparent once it finds no echo; with the speakers' sound in the
  microphone it still removes it. In the spoken suite's live microphone
  run, media commands failing went from 4-5 to 1.
- **"Hey Molt" said over a playing video wakes voice mode.** The echo
  canceller working over the video's sound can swallow the phrase's last
  sound, and the recognizer then writes "him all" or "Hamol": both the
  speech helper and voice mode's grammar now take the phrase run together
  with its final t lost, but not after the greeting heard as it is ("hey
  mall") or in longer words ("Himalaya"). This was every media failure
  of the eighteenth build's file run. And a command that begins with
  "Hey Molt" said while voice mode is talking ("Himalt. Play the fourth
  one.") is the user speaking to it, as after a wake the helper heard:
  it no longer needs the recognizer to be sure of the phrase's odd
  spelling, any command runs, and the phrase alone stops voice mode and
  waits for the command. Not when voice mode's own words had the phrase
  then, nor when it is those words heard back.
- **"Find trim on this page" finds "Trams".** When nothing on the page
  has the words as said, find on the page looks for words that sound the
  same, in a row: the recognizer gets vowels wrong more than anything.
- **Voice mode takes a press said after a scrap of "Hey Molt"**
  ("Kalt, click empty the cart.", "halt, click country."). With only the
  scrap dropped, the rest is the command as said, so presses, form
  submissions, editing, corrections, routines and the AI chat are taken
  too; a press still asks first when it buys, deletes or sends. Turning
  voice mode off, forgetting what it learned, protected settings,
  opening a downloaded file, closing a window and removing a bookmark
  still wait for the wake phrase heard as it is, and a guessed word
  still never makes a press. Four of the live microphone run's misses on
  the twelfth build were this; offline, 18 of the ninth build's 65 and 12
  of the twelfth build's 37 not-understood utterances are now understood
  as meant, and none of 100 everyday sentences became a command.
- **Voice mode no longer reads a page's results before they have all
  arrived.** On a slow machine the tab could stop loading while the
  browser's copy of the page was still part way through ("3 results" for
  a page of 10). It now also waits for the page to say it has loaded,
  for at most the few seconds it already allowed.
- **"Find time table on this page" finds "Timetable".** Find on the page
  matches a word the recognizer split or joined ("time table",
  "notebook" for "Note book"), from a word's start to another's end. And
  "bookmarked this page", as the recognizer hears "bookmark this page" in
  some voices, bookmarks it; "pores" and "paws", "pause" as it sounds
  without an r, pause.
- **A misheard "open ... in a new tab" no longer presses a link on the
  page.** "Open Wikipedia and a new tab" pressed "A new library opens by
  the river": "tab" names a kind of item, and on a page with no tabs it
  was set aside, leaving "new" to pick the link. A word for a kind of
  item the page doesn't have now counts against a match like any word no
  item has, and "and a new tab" opens the site in a new tab.
- **A page's "Leave site?" can be answered without "Hey Molt".** The
  "go back" that raised it was still waiting, so voice mode wasn't
  listening for answers; it now is while its question waits.
- **Answers that repeat the question's words are taken.** "Number two"
  over "Did you mean 1: ..., 2: ...? Say a number or a name" was taken
  for voice mode's own voice heard back. Heard back, its words come in
  the order it said them; the answer's don't.
- **Something said just as the follow-up window closes still counts.** The
  speech helper notices speech a moment in and hears of the close a
  moment late, so "no, I said YouTube" begun just before it was dropped.
- **A short pause inside a command no longer cuts it in two.** "Hey Molt,
  select ... by letter" ended at the pause, and "by letter" came as a
  command of its own, heard from its middle. When what was said so far is
  one word after "Hey Molt", voice mode now waits 0.4 s more for the rest;
  longer commands end as quickly as before. And "Hey Molt" alone, said in
  the moments after an answer, waits for the command instead of being
  answered with "I didn't catch that". "Clickad toaster to cart", "click
  add" run together as the recognizer heard it, presses "Add toaster to
  cart". A pause right after "Hey Molt" is waited out as well, even
  before the recognizer has written all of "Molt", and the wait goes on
  while there is sound, for up to 1 s, until the speech detector can tell
  it is speech (it takes a quarter of a second). With the test voices and
  a pause of 0.5 to 0.75 s after "Hey Molt", 9 of 36 commands were cut in
  two before; none are now.
- **Silence no longer counts as speech.** Between words a virtual or
  muted microphone gives digital silence and faint noise, and the speech
  detector took the edges between them for speech, once for 20 s, which
  swallowed "Hey Molt, exit full screen" said in that time. Sound that
  quiet (under -70 dBFS) now counts as silence.
- **The listening tone waits until you pause.** After "Hey Molt" it
  played once 0.7 s had passed with no command recognized yet, which
  could be over the command's last words; with the speakers' sound
  reaching the microphone the echo canceller then took those words with
  it ("open Wikipedia" heard as "open wikip").

### Security

- **No workflow below Approved can opt out of asking first.** Whatever
  its file lists, a workflow at Casual trust now always stops before it
  submits a form, presses Enter in a form, types into a payment field or
  fills a saved password, including workflows imported before this
  version. Below Trusted, a run's time limit is at most the default 5
  minutes, whatever its file says.
- **A Casual workflow stops after 20 pages or 200 MB in one run.** A run
  of a workflow nobody has vouched for yet now stops, on the step it is at,
  once it has opened more than 20 pages, or once its pages have loaded
  more than 200 MB from the network. Casual workflows are imports, changed
  workflows you confirmed, the chat's `/watch` watchers, and the ones you
  build in Agent mode's editor, start blank or from a sample, or duplicate,
  without recording them. Each page opened, reloaded, or
  reached by a link or a redirect counts; a change within the same page
  doesn't, and neither does the run window's first page (what it loads
  does). The run's result says which limit it passed. A lower limit in a
  workflow's file is kept; a higher one counts as the default. Approving
  the workflow (Trust, or recording it yourself) lifts both: Approved,
  Trusted and Admin workflows are held only to their run time, as before,
  and the chat's page actions aren't held to either limit, nor is a
  routine voice mode plays step by step in your own tab. The limits stop a
  workflow that runs away. They don't
  count downloads, a page's other windows, live connections (WebSockets,
  calls), a load still in progress or one cut off before it finished.
  Design: [docs/design/AGENT_ACTIONS.md §3.6.11](docs/design/AGENT_ACTIONS.md).
- **An imported workflow gets the default approvals and limits, and its
  schedule starts off.** A workflow you import, in molt://ai-automation or
  in Agent mode, gets the default approvals and limits, whatever its file
  says, and only the sites its steps name. A schedule it brings is kept but turned off: it runs by itself
  only once you turn it on (tick **Enabled** and click **Save schedule** in
  molt://ai-automation, or use **Schedule** in Agent mode, which now opens
  on it). Its card says "paused" until then. Editing a workflow in Agent
  mode no longer turns its schedule on or undoes a schedule saved since
  the editor was opened.
- **A workflow's sites never include a whole domain ending.** A site
  listed as just "com", "co.uk" or "github.io" no longer allows every site
  ending in it, and a site allows its subdomains only within the same
  site (a bucket under "s3.amazonaws.com" isn't part of "amazonaws.com").
- **The chat's page watcher (`/watch`) starts as Casual.** It checks its
  page on its schedule; a step you add to it later that submits a form or
  fills a password asks you to trust it first.
- **A scheduled workflow runs at most once a minute, and a repeating
  schedule doesn't start a run while its last run is still open.** A
  shorter interval runs once a minute, and a repeating schedule's run is
  skipped while the workflow's last run is still open (a one-time run
  still runs).
- **A workflow stops at its time limit.** A run was checked against its
  time limit (at most 5 minutes below Trusted) only between steps. One
  long step (a wait for an element that never comes, an on-device AI
  step, a question waiting for your answer, a site's tool) could keep it
  going, with its window open and its next scheduled runs skipped, well
  past the limit. A run now stops at its limit, in the middle of a step
  if need be, with "Max runtime exceeded". The step it was on does
  nothing more (an action already sent to the page may still finish), a
  question it was waiting on is withdrawn, and its window closes. Trusted
  workflows keep their own limit. The AI chat's `/wait` still waits up to
  a minute.
- **Workflows changed outside MoltBrowser now need your review.**
  MoltBrowser remembers, in its own profile folder, exactly what it last
  saved for each workflow in `~/.moltbrowser/automations`. If a workflow
  file is added or changed by anything else (another program, a file you
  were tricked into saving there, a copy you made by hand, an older or
  second copy of MoltBrowser), it opens as a draft. It has no trust, doesn't
  run, isn't run on its schedule, and no other workflow can run it until you
  open it in Agent mode, check its steps, sites and schedule, and click
  **Confirm**. It then starts as Casual; trust it again with **Trust** (or
  in molt://ai-automation for Trusted or Admin). A changed workflow none of
  whose steps names a site, because each address it opens is a value filled
  in when it runs (such as `{{url}}`) and it has no recorded click or typing
  on a site, has no site to confirm: click **Confirm it with no sites**. It
  then opens and acts on no page by itself until you add a step that opens
  an address on a fixed site, or set it to Trusted in molt://ai-automation.
  Confirming keeps only what the review shows: other ways the file gave of
  finding an element on the page are dropped, so a step may need recording
  again if its page has changed; steps the review can't show in full
  (conditions and loops, page
  snapshots, scripts, AI decisions and extractions, a step that runs another
  workflow, a step whose text holds a line break or a hidden character, or
  that gives a site's tool a value with a line break) are removed; the
  default values of its variables, and its schedule's time zone and end
  date, are cleared. Your existing workflows are kept exactly as
  they are the first time you start this version. Run history and the last
  time a schedule ran don't count as changes, and an imported workflow's
  schedule starts afresh from the import. If you use two copies of
  MoltBrowser with different profile folders, each runs scheduled workflows
  on its own schedule, so a scheduled workflow can run in both, and snoozing
  or skipping a run in one doesn't change the other; a change to a
  workflow's steps, sites, trust or schedule in one needs one review in the
  other. If MoltBrowser's profile folder is reset or replaced, every
  workflow needs one review. Design:
  [docs/design/AGENT_ACTIONS.md §3.6](docs/design/AGENT_ACTIONS.md).

### Engineering

- **Chromium 156.0.8078.114**, with Chrome's security fixes of 2026-11-17
  and 2026-11-23 (Extended Stable's 156.0.8078.108, .109 and .114).
  Chromium now applies a Background Fetch's own request and credentials
  mode itself, which MoltBrowser had patched; MoltBrowser's patch is
  reduced to what that leaves open.
- **Rust `url` 2.5.9** (MoltShield's ad blocker), for RUSTSEC-2026-0592.
- **Building on a Mac says when its Xcode is too old.** `configure.sh`
  stops before generating the build, with the macOS SDK the pinned Chromium
  needs, what the selected Xcode has, and which macOS each Xcode needs;
  `setup.sh` warns the same. Both say when the Mac's macOS is too old to
  run the browser it builds. Before, the build stopped in a Python
  traceback.
- **A faster build to test on your own Mac: `configure.sh --dev`.** It is
  optimized like a release but not an official build: no ThinLTO, whose
  final link takes hours and most of the memory on a small machine, and no
  debugging checks. `release.sh` refuses such a build (or a `--debug`
  one), so it can't become a release.

## 2026-11-06 — v0.3.0: Private by default

The result of a full security and privacy audit (October 2026), on
Chromium 156, with voice mode (touchless browsing) on by default. Built and
tested on Linux (unit tests, browser tests and a spoken end-to-end suite);
macOS arm64 is built for release on the build machine, and the Windows
build stays at v0.2.1. The release is published once it is signed offline
(`docs/SIGNED_UPDATES.md`). Detail: [ROADMAP.md](ROADMAP.md).

**macOS 13 (Ventura) or later.** Chromium 156 no longer runs on macOS 12.
On macOS 12, stay on v0.2.5 and turn its automatic updates off before
v0.3.0 is published: v0.2.5's updater doesn't check the macOS version, so
it would replace the browser with one that won't open (v0.2.5 stays on
the releases page to reinstall).

### Security
- The automations page (`molt://ai-automation`) checks every message from
  its page before using it, and changes a workflow's trust only on a real
  click, never for an agent-run draft whose sites aren't confirmed yet.
- **Current Chromium.** Rebased from a March 2026 trunk build (148.0.7729.0,
  which had none of the M148 security fixes) onto Extended Stable
  152.0.7977.169, then onto **156.0.8078.48** when Chrome's Extended Stable
  channel moved from M152 to M156 (October 2026); from now on each Chrome
  security release ships within 7 days (`docs/REBASING.md`).
- **Chromium 156.0.8078.74**, with Chrome's security fixes of 2026-10-27.
  The upstream files MoltBrowser keeps whole inside V8, Skia and WebRTC
  are now merged with every security release too, and the built-in search
  engine list is Chromium 156's (DuckDuckGo stays the default).
- **Chromium 156.0.8078.80**, with Chrome's security fixes of 2026-10-29.
- **Chromium 156.0.8078.100**, with Chrome's security fixes of 2026-11-09
  and 2026-11-11 (Extended Stable's 156.0.8078.88, .96 and .100).
- MoltBrowser's encrypted stores (API keys, password vault, form-filler
  profile, chat history, AI memory) moved from the synchronous OSCrypt,
  which Chromium 152 removed, to `os_crypt_async`. Existing files open
  unchanged. On Linux the XDG secret portal key (Flatpak/Snap) counts as a
  keyring key; a keyring unlocked after startup needs a browser restart.
- **Signed updates.** The updater only installs an installer whose size and
  SHA-256 match a release manifest signed with GenEye's offline Ed25519 key.
  No downgrades; the hash is re-checked at install; on macOS the new app
  must carry GenEye's code signature. Runbook: `docs/SIGNED_UPDATES.md`.
- **Locked-down internal pages.** Every `molt://` page runs with no inline
  script and Trusted Types enforced. AI output can no longer inject markup
  into the chat panel. The chat page never holds saved passwords; revealing
  one happens in Settings behind Touch ID / the system password.
- **Agent safety.** The web agent, chat actions and Agent-mode replay only
  open http(s) pages, stay on the sites you approved, treat page text as
  data, and ask before submitting forms or touching password/card fields.
  Recorded workflows store vault references instead of what you typed, and
  per-workflow trust is shown and changed in the Agent studio.
- **Agent decisions in a fixed format.** The web agent and Agent mode's AI
  steps now get their answers from the on-device model as JSON it can only
  write in the expected shape, and the browser checks each answer again.
  The agent takes one action at a time on an element it listed from the
  page (never typing into a password field), and stops after a few
  unusable answers instead of guessing. "AI decision" reads SUCCESS or
  FAIL exactly ("unsuccessful" used to count as success). "AI extract"
  still saves a JSON object your later steps can read, but only one that
  passes checks on its size, depth and field names (typed fields when the
  workflow lists them), never the model's raw text; field lists in
  imported workflows are capped and checked. Page text can still
  influence what the model chooses, so the site, form and password rules
  above still apply to every action.
- **The AI chat no longer acts on text in its replies.** It used to run
  any `[[ACTION ...]]` line in a reply, so a page you asked it to
  summarize or translate could make it click, type or navigate. Replies
  are now only text (old saved chats show such lines as text). When you
  type a request like "click the login button", the on-device model picks
  one action from the elements on the page in the same checked format as
  the agent; MoltBrowser describes it and, in Ask first mode, runs it only
  after you allow it. In Auto mode it still asks before another site, a
  form submission or a payment field, and it never types into password
  fields. Choosing dropdown options, drag, hover, right-click and waits
  are no longer model actions (the `/` commands still have them), and
  page actions need an on-device model.
- **`/fill ai` and `/paste` show every value before filling.** They used
  to send your profile or clipboard to whichever model the chat used (a
  cloud model too), cut a field-to-value map out of its reply and write
  it into the page. Now the on-device model picks values for the page's
  text fields (never a password field, at most 8 at a time) in the same
  checked format as page actions; MoltBrowser lists each field and value
  and fills nothing until you allow it, in Auto mode too. `/fill ai` had
  never run at all: plain `/fill` answered it.
- **Safer secrets and cloud keys.** Vault autofill checks the site and
  requires https; keys and passwords aren't stored without a real system
  keychain; cloud endpoints must use https; the Gemini key is no longer put
  in URLs.
- **Web pages can't open internal pages.** A site could open `molt://`
  pages (settings, or the AI chat with a prompt already filled in) through
  `target=_blank`, `window.open` or a middle-click; only the browser UI and
  other internal pages can open them now.
- **Helper programs can't be swapped.** Tor, OCR and voice only run from the
  app's own folder or, on Linux, a root-owned system copy; never from
  Homebrew, `/usr/local` or PATH. The updater launches its install helpers
  by full path.
- **On-device AI runs in a sandbox.** Local models now load and run in their
  own sandboxed process (Chromium's on-device model sandbox) instead of
  inside the browser, so a malicious model file or crafted page text can't
  take over the browser through a bug in the model loader or tokenizer. The
  browser checks everything that process sends back and stops it if it
  misbehaves, hangs or uses far more memory than the model needs. On Windows
  the installer gives the sandbox read access to the install folder; the
  portable ZIP can't run local models (cloud models work).
- **Hostile pages and model files can't crash the browser.** The agent's
  page reader parses in linear time, off the UI thread, and reads at most
  2 MiB of HTML (a crafted page could hang it for minutes or crash it).
  llama.cpp's GGUF and tokenizer fixes are in (see On-device AI), and a
  malformed model's tokenizer returns an error instead of aborting.
- **Documents are read in a sandbox.** PDFs opened with `/pdf` and files
  attached in the AI chat (PDF, Word, Office, e-book, CSV) are parsed in a
  locked-down helper process, one per document, with no file or network
  access: a malformed or malicious file can crash only that process, and a
  parser stuck for 30 seconds is stopped (60 seconds when it renders a
  scanned PDF's pages for OCR).
- **OCR and voice helpers are sandboxed.** tesseract (scanned PDFs,
  attached images) and whisper (voice) now see only their own files, the
  input and a private scratch folder, get no network, and are stopped after
  1 minute per image or PDF page (3 minutes for a whole scanned PDF) and 5
  minutes for audio. A malicious file that takes one over can't reach your
  files or the internet, and one that makes it hang no longer ties up the
  browser. Linux uses Landlock and seccomp (kernels older than 5.13 get the
  network block only); macOS uses the system sandbox and won't run OCR or
  voice without it; Windows uses an AppContainer (next entry). Voice
  transcription runs on the CPU.
- **OCR and voice: confined on Windows, simpler input everywhere.** On
  Windows, each tesseract or whisper run is now a locked-down AppContainer
  of its own: it can read only the OCR and voice folders and its input,
  write only its private scratch folder, start no other program and reach no
  network, in a job with a memory limit. The installer gives that sandbox
  read access to the OCR and voice folders only; the portable ZIP can't, and
  says OCR and voice need the installer. On every platform the helpers also
  parse less: an attached image or a scanned PDF's page is decoded in
  Chromium's own sandboxed image decoder, and tesseract reads only
  uncompressed pixels the browser writes (TIFF attachments, which that
  decoder can't read, are refused with a message); whisper reads only a WAV
  the browser builds from the recording's checked 16 kHz mono samples,
  within the same size limit.
- **OCR and voice: limits on what the helpers write and use.** On every
  platform a tesseract or whisper run may add less than 64 MiB and at most
  64 files to its private scratch folder, and use at most 4 GiB of memory.
  The browser checks the folder every 10 ms while the helper runs, and once
  more when it ends; past a limit the helper is stopped, and OCR or voice
  says which limit. The helpers may only create and write files there (not
  delete or rename them, or make folders), so all they write is counted,
  and start no other program on any platform; on Linux each file also
  stops at 64 MiB and no core dump is written. A
  helper that a malicious file takes over is stopped as soon as it passes
  a limit, instead of writing until its deadline.
- **macOS: OCR ships with its own libraries.** The bundled tesseract still
  pointed at the build machine's Homebrew libraries, so on other Macs it
  couldn't start (and the sandbox wouldn't let it load them anyway). The
  app now carries every library tesseract and whisper need inside its own
  folder, and the build fails rather than ship a helper that loads code
  from outside the app.
- The AI library no longer forks the browser and starts a debugger found on
  PATH (with permission to read the browser's memory) when it hits an
  internal error.
- On Linux without a system keyring, secrets are never written under
  Chromium's built-in fallback key; MoltBrowser asks you to install or
  unlock GNOME Keyring or KWallet. Existing data stays readable and moves to
  the keyring on the next save. A form-filler profile that can't be
  decrypted (keyring locked, another machine's key) is never overwritten;
  you can start over and the old file is kept as a backup.
- Malformed messages to internal pages no longer crash the browser; AI
  automation steps no longer freeze it.
- Hardening of the built-in AI APIs' consent prompt, error answers and
  limits, the web agent's screenshot masks and page scripts, and the build
  provenance verifier, after an adversarial review
  (`docs/SECURITY_REVIEWS.md`).
- MoltNet hardening after an adversarial review of its isolation
  (`docs/SECURITY_REVIEWS.md`): New Identity finishes the old identity and
  waits for Tor to confirm new circuits before opening its window, MoltNet
  pages always ask before opening an external application, sandboxed
  pages get their own Tor circuits, and MoltNet never takes the regular
  profile's zoom levels.
- Further hardening of the built-in AI APIs (sessions stop when a switch,
  a policy or the site's answer turns them off; timing kept per site; the
  consent prompt ignores rapid presses), the web agent's screenshots (none
  for pages with frames of another origin), MoltNet text metrics on Linux
  desktops without anti-aliasing, and the release tools' checks
  (`docs/SECURITY_REVIEWS.md`).
- More MoltNet hardening from the same review: each certificate fetch
  (missing intermediate certificates, revocation checks) gets its own
  one-off network key, so it is never cached or shared with another site's
  and has its own Tor circuit; MoltNet windows don't check for captive
  portals or open a network sign-in page; and they offer sites Basic and
  Digest authentication only, never NTLM or Negotiate (Kerberos).
- Hardening of on-device AI after a review of October's changes
  (`docs/SECURITY_REVIEWS.md`): the browser accepts a GPU failure report
  only from a model that runs on the GPU; from a model on the CPU it counts
  like a crash of that model.
- More hardening from the same review: each MoltNet identity uses Tor
  circuits of its own (a random SOCKS password per identity), also for a
  site visited again after New Identity or after the last MoltNet window
  closed; GPU inference on Linux (off by default) can read only the few
  files about the GPU that its driver library needs; page translation
  can't be thrown off by a page's named form controls, its time limit also
  ends a translation stuck on an unresponsive page, it now translates
  textarea placeholders and text directly in `display: contents`
  elements, and asking for one in a MoltNet window leaves that window's
  languages alone; the agent's plan shows more invisible characters
  (soft hyphen, Hangul fillers, variation selectors, tag characters).
- More MoltNet hardening: within one identity, MoltNet's network state
  stays with the site that caused it. Each connection's certificate is
  verified on its own instead of from a cache shared by every site, no
  HTTP cache entry is shared between sites, HSTS applies to navigations
  only, sign-in credentials are cached per site, and Private State Tokens
  are off. MoltNet doesn't open while a command-line flag or field trial
  turns off the browser-wide partitioning of connections, the HTTP cache
  or third-party storage, and says which (`docs/MOLTNET_COMPLIANCE.md`).
- MoltNet hardening, re-checked at Chromium 156: a site that asks a
  MoltNet window for a TLS client certificate gets none, at once and the
  same way on every site, without the certificate picker or an
  administrator's auto-select policy, and nothing is remembered. Sites
  that require one don't open in MoltNet windows; use a regular window.
- MoltNet hardening: MoltNet's network connection runs no secure-DNS
  (DNS-over-HTTPS) probes; Tor resolves every name a MoltNet window
  looks up.
- MoltNet hardening: MoltNet doesn't open while the `ProxyOverrideRules`
  policy is set, since its rules would apply on top of MoltNet's Tor
  proxy, and the MoltNet panel shows the proxy as overridden.
- MoltNet hardening: MoltNet windows don't use device-bound sessions
  (Chromium 156, Windows and macOS), which tie a site's sign-in to a key
  in your computer's secure hardware; sites use their ordinary cookies
  there, as in Tor Browser.
- MoltNet hardening: the browser tells MoltNet's page processes the same
  fixed connection type and network quality their pages report, instead
  of your own connection's, and only whether you are online after that.
- MoltNet hardening: MoltNet's settings checks also hold while it is
  open. If a policy sets a proxy or proxy override rules, overrides one of
  MoltNet's leak controls or turns off blob URL partitioning while MoltNet
  windows are open, they close, their identity is discarded as with New
  Identity, and a dialog says why; MoltNet's connection keeps using only
  its own Tor proxy until then. MoltNet also doesn't open while a policy
  turns blob URL partitioning off.
- MoltNet hardening: MoltNet windows send nothing to Google's Autofill
  server (no form queries, no votes) and download no address formats;
  fields are still recognised on your device, and saved addresses and
  passwords still fill.
- MoltNet hardening: when an identity ends (New Identity, or a setting
  MoltNet can't accept while it is open), its connection refuses every
  request from that moment, and its windows close with their DevTools
  windows, whatever they show ("Leave site?", an alert, a sign-in prompt,
  print preview, a file dialog). MoltNet follows Incognito's availability:
  it doesn't open, and closes, while an administrator or parental controls
  turn Incognito off, still opens while only Incognito is allowed, and
  applies Incognito's URL lists. Language settings and language policies
  no longer reach MoltNet pages, and each site gets connection limits of
  its own there, so one site's connections can't hold up another's.
- MoltNet hardening: the limits MoltNet's sites share now stay per site.
  All of a site's connections, including its embedded third parties',
  share one fixed limit (48, and 16 WebSockets), all sites together stay
  within what MoltNet's Tor always accepts, and each site sets up at most
  16 Tor connections at a time; the torrc states Tor's connection and
  pending-circuit limits (`ConnLimit 1000`, `MaxClientCircuitsPending
  256`). Requests sent as a page closes (`sendBeacon()`, `keepalive`) are
  counted per site, apart from regular windows. Each site may store 60 MiB
  (all its storage keys together), whatever the other sites store, and
  MoltNet no longer evicts one site's data to make room for another's. Background
  Fetch requests, and downloads a page starts without navigating ("Save
  link as", "Save image as", a link with `download`), resumed downloads
  and "Save page as", now go out with the network key and Tor circuit of
  the site they come from (Background Fetch in every private profile, as
  regular profiles already do), so a file saved from another site's link
  no longer carries that site's cookies (`docs/MOLTNET_COMPLIANCE.md`).
- MoltNet hardening: more of what MoltNet's sites share is kept per site.
  Each site's 60 MiB of storage stays available whatever other sites
  store (beyond 600 MiB for all sites together the computer's free memory
  decides), and each tab's page process may hold 200 MiB of blobs whatever
  other tabs hold; MoltNet tabs (with the windows they open) no longer
  share page processes, which takes more memory with many tabs open. Tor's
  connection and circuit-building budgets are shared fairly by every site
  and by an identity that is ending and its successor (an onion address
  counts three circuits; the torrc now states `MaxClientCircuitsPending
  256`). Certificate downloads count against the site that needed them,
  synchronous requests count against their site's connection limit
  but not its per-host one (once the site's limit is full they may go past
  it by a few connections, from Tor's own margin), a
  retried download keeps the network key of the site it came from, and
  Background Fetch requests carry the page's credentials setting and
  origin. When an identity ends,
  its pages stop at once and its windows close once its connection
  confirms that it refuses every request; nothing the old windows start
  afterwards loads. MoltNet applies Incognito's Data Controls conditions,
  doesn't open while `MandatoryExtensionsForIncognitoNavigation` is set
  (MoltNet windows run no installed extensions), and on Windows reads
  parental controls again each time a MoltNet window opens
  (`docs/MOLTNET_COMPLIANCE.md`).
- **One click, one approval.** The agent's "Allow" in the AI chat, running
  a confirmed chat proposal, saving an agent run, changing a workflow's
  trust or confirming its sites, the GPU setting for on-device AI and its
  "Try the GPU again", and opening an onion site in a MoltNet window each
  use up the click that allowed them, so one click can never approve two
  things. MoltNet's exit country, on/off, mode and bridges take a click of
  their own in the same way, in the MoltNet popover and in Settings
  (opening a MoltNet window and New Identity don't need one); the font
  manifest's checks match whole values (security review of PRs #67-#69,
  `docs/SECURITY_REVIEWS.md`).
- MoltNet hardening: still more of what MoltNet's sites share within an
  identity is kept per site. Each site gets 10 MiB of the in-memory HTTP
  cache whose entries only its own use (or 30 minutes unused) evicts, and
  its `localStorage`/`sessionStorage` areas are purged from the storage
  service's cache only by its own use. Certificate downloads get
  connection pools and a part of the connection budget of their own, so
  they never wait behind the connections that need them. A site's storage
  and blob writes now depend only on its own share, never on other sites
  or on the computer's free memory; if the computer runs short of memory
  while MoltNet's pages store more than MoltNet keeps room for, MoltNet
  ends the identity and says why. A Background Fetch's response counts
  against the blob memory of the site that started it. Once an identity
  ends, the browser sends nothing it was holding for its pages: no
  keepalive request, beacon, `fetchLater`, Background Fetch, download or
  saved page resource (`docs/MOLTNET_COMPLIANCE.md`).
- MoltNet hardening: when an identity ends, its connection starts no
  request from that moment, whichever way a page's request reaches it,
  and writes nothing more to Tor; the old pages stop only once it has
  the end. A Background Fetch's response counts against its site's blob
  memory while it downloads, not only once complete. A site's
  `localStorage`, and its `sessionStorage`, hold together what one origin
  may (10 MiB), across its subdomains and tabs, and are written at one
  origin's rate. In every profile, Background Fetch requests follow the
  fetch's credentials setting (`credentials: 'omit'` sends no cookies).
  The MoltNet panel says when a build has no bundled fonts
  (`docs/MOLTNET_COMPLIANCE.md`).
- MoltNet hardening (security review of PRs #70 and #71,
  `docs/SECURITY_REVIEWS.md`): a credentialless iframe's storage counts
  with the page it is in, not with its own site, in MoltNet's per-site
  storage quota and `localStorage`/`sessionStorage` limits; and a new
  entry of MoltNet's in-memory HTTP cache counts against its site's 10 MiB
  from the start, its address included. The per-site `localStorage` and
  `sessionStorage` totals stay consistent when a cleared area's data is
  deleted.
- MoltNet hardening, per site: one site's Background Fetches never keep
  another's from starting (each site gets the limits Chromium gives the
  whole browser); a site's `localStorage` and `sessionStorage` writes come
  out of a write allowance of its own, and MoltNet's in-memory storage
  keeps no second copy in a database that other sites' writes queue in
  front of; a storage quota check costs what the asking site's own storage
  keys cost, whatever other sites store. In every profile, a
  `localStorage` or `sessionStorage` write the browser refuses for the
  area's limit leaves the stored value as it was
  (`docs/MOLTNET_COMPLIANCE.md`).
- MoltNet hardening, per site: making room in a site's share of the
  in-memory HTTP cache looks only at that site's own entries; the storage
  service handles each site's `localStorage` and `sessionStorage` messages
  in turn, so a page sending many (also refused writes and `clear()`)
  doesn't make another site's reads wait; a site's `localStorage` and
  `sessionStorage` totals count what each item and area takes in memory;
  and MoltNet's network context makes no sockets with a connection setup
  of their own, outside its per-site pools and Tor circuit isolation, and
  no raw TCP, UDP or multicast DNS sockets (`docs/MOLTNET_COMPLIANCE.md`).
- Hardening (security review of PR #72 and round 28,
  `docs/SECURITY_REVIEWS.md`): in every profile, a Background Fetch
  request that is resumed after its response stopped early keeps the
  page's origin, network key and credentials setting, as its first
  request had them, instead of going out as a request the browser makes
  itself (first-party at its destination). MoltNet's network context
  looks up no host name itself; only Tor resolves names for MoltNet. A
  site with many Background Fetches waiting no longer adds to the work
  other sites' fetches cause in MoltNet.
- MoltNet hardening, storage isolation: each MoltNet identity's
  `localStorage` and `sessionStorage` run on threads of their own in the
  storage service, so regular windows' storage work and MoltNet's never
  wait for each other; the browser's storage messages for a page (binding
  areas, deleting a site's data) are handled in that page's site's turn;
  a change to a big value open in several tabs, or a clear of many items,
  is split into short tasks; and the in-memory HTTP cache sweeps unused
  entries site by site, in small steps, on a monotonic clock
  (`docs/MOLTNET_COMPLIANCE.md`).
- Hardening (security review of PR #73, `docs/SECURITY_REVIEWS.md`): in
  every profile, a Background Fetch that continues after the browser
  restarts keeps the page's origin, network key and credentials setting
  (a download that was under way starts again from the beginning rather
  than resuming without them), and keeps its first party on redirects.
  The build tools use Chromium's source tarball only if it matches a
  SHA-256 pinned in the repository, write none of its files outside
  their directory, and build their Rust helper with the dependency
  versions its lock file pins; Windows component builds link the Blob
  registry's delegate again.
- MoltNet hardening, per site: a site's Background Fetch share is its own
  whatever other sites run, with no total for all sites that one party
  could fill (the memory valve watches past 128 downloads); what a page's
  credentialless frames store goes with the page, and a site keeps such
  storage for at most 32 of its pages at once; the records MoltNet keeps
  per site go once they limit nothing; listing what MoltNet's
  `localStorage` and `sessionStorage` hold, and copying or deleting a tab's
  `sessionStorage`, run in short steps, in order with each site's own
  writes; and two storage quota checks of one site at once both see its
  current usage (`docs/MOLTNET_COMPLIANCE.md`).
- Hardening, in every profile: a Background Fetch request resumed without
  its service worker's network settings (after a response ended early, or
  after a restart) still has its Local Network Access checked, and after a
  restart a Background Fetch waits for its page's settings rather than
  going out without them.
- Hardening (security review of PR #74, `docs/SECURITY_REVIEWS.md`): the
  leak test kit, which runs as root, writes into the run directory it
  gives its user only from that directory's open descriptor, following no
  link and writing only regular files, and makes its certificates and
  test extension in a root-owned directory. In MoltNet, a page served
  sandboxed counts toward the bound on credentialless-frame storage of the
  site it came from, and a `sessionStorage` copy a closed tab still owes
  to a tab whose storage was made meanwhile is dropped quietly. The
  compile check keeps no result of a file compiled while the working tree
  changed.
- MoltNet hardening, per site: when a page goes, its credentialless
  frames' cookies and media-license data go with it too (the cookies
  again a minute later), and MoltNet keeps no clipboard entry per such
  page; a site's Clear-Site-Data reads only its own storage, not every
  site's; a tab's `sessionStorage` copied or deleted in steps no longer
  waits for other tabs' copies and deletions, and a duplicated tab's
  copy waits at most a second for a site with a backlog of writes
  (`docs/MOLTNET_COMPLIANCE.md`).
- Hardening, in every profile: a Background Fetch taken up again after
  a restart while its page's settings are still being asked for asks
  again as soon as the answer comes, instead of failing after five
  minutes.
- Hardening (security review of PRs #75 and #76,
  `docs/SECURITY_REVIEWS.md`): the leak test kit, which runs as root, also
  reads the run directory it gives its user only from that directory's
  open descriptor, mounts only its own name-service files into a launch,
  gives its user no file with more than one link when a run ends, and
  reaches its `--out` directory without following a link on the way.
- MoltNet hardening, per page: once a page's credentialless-frame storage
  is closed (past its site's 32 such pages, or after its frames reach 256
  origins), those frames store nothing more, cookies included, until the
  page goes; their cookies have totals of their own for each site and
  page; and what they leave in the network context (idle connections, TLS
  sessions, server properties, HTTP authentication and CORS preflight
  entries) goes with the page, entry by entry, flushing nothing else. A
  Clear-Site-Data on a response no page shows (a download's), and a
  deletion of one storage key over a time range, read only that storage
  (`docs/MOLTNET_COMPLIANCE.md`).
- Hardening (security review of PR #77, `docs/SECURITY_REVIEWS.md`): in
  MoltNet, a Clear-Site-Data on a response no page shows any more (a
  keepalive request's after its page went) clears its site's storage in
  the page the request came from, so another site's page can't have it
  clear the site's own storage; and on Linux a microphone stream records
  the device the page asked for whenever the sound server doesn't say
  which microphone a filter or virtual microphone sits on.
- MoltNet hardening, shared network state: MoltNet's fixed-size network
  caches (TLS sessions, HTTP authentication entries, servers' HTTP/2 and
  HTTP/1.1 records, CORS preflight results, compression dictionaries)
  give each site a share of its own, evicted only for that site's own new
  entries and never for memory pressure; each partition of partitioned
  cookies has a total of its own; MoltNet uses no QUIC, and the marks of
  broken alternative services under a page's nonce go with the page; a
  network context made again after the network service restarts refuses
  the earlier context's refused nonces from the start. The leak test kit
  accepts a group-writable `--out` directory only when no other account
  can be in its group (`docs/MOLTNET_COMPLIANCE.md`,
  `docs/LEAK_TESTING.md`).
- Hardening (security review of PR #78, `docs/SECURITY_REVIEWS.md`): in
  MoltNet, what you sign in to a site with (HTTP authentication) and a
  server's demand for HTTP/1.1 are kept even once other sites have filled
  the shared network caches, in the place of an entry of the site that
  holds the most, so the sign-in prompt doesn't come back on every
  request; a microphone of the deprecated `STEREO_AND_KEYBOARD_MIC` layout
  is refused for a processed stream, as in Chromium, instead of being
  down-mixed; and the leak test kit's tests pass for a user whose primary
  group is `users`.
- Hardening (security review of PR #79, `docs/SECURITY_REVIEWS.md`): the
  rule that an OCR or voice helper may write only inside its own scratch
  folder is now tested against a hard link to a file outside it, besides
  deleting, renaming and symbolic links, so the folder stays the only place
  a helper's writes can reach.
- Hardening (security review of PR #80, `docs/SECURITY_REVIEWS.md`): voice
  mode (preview) reads a page before the frames it embeds, so an ad or
  another site's widget can't take the page's place in the numbers, "the
  results", "play" or "next page", and "search for ..." types only into
  the page's own search box; a frame's accessibility tree joins only under
  its own parent; a page's tree data or offset containers can't stall or
  stop the map; an answer to "Which one?" counts only while the choices
  read out still name the same items; and what was heard is cleaned as
  page text is.
- Hardening (security review of rounds 38 and 39, `docs/SECURITY_REVIEWS.md`):
  on Linux the OCR, voice and speech helpers' sandbox lets them open only
  stream UNIX sockets, so none can send datagrams to the system log or
  another named socket; where the microphone has no echo canceller, voice
  mode (preview) takes a tab playing sound for another speaker, as it does
  a page reading aloud, so only "stop", "cancel" and "turn off voice mode"
  count while it plays; the page's names that bias speech recognition
  never include a "yes"; and the AI agent reading a page through its
  accessibility tree leaves out, and never acts in, a frame of the page's
  site that another site's frame (an ad) embeds.
- Hardening: when voice mode (preview) or the web agent clicks on a page,
  the page can't use that click for things you didn't ask for. A new
  window or tab, a download or another app the page then tries is asked
  about first ("The page tried to open a new window to example.com. Say
  yes to open it", or a question in the agent's run); full screen is
  allowed only after "full screen" or "play", clipboard writes are
  refused, and voice mode turns down permission prompts it can't yet
  answer by voice and says so. Your own clicks work as before, and MoltNet
  windows are unchanged (`docs/design/TOUCHLESS_BROWSING.md` §7.5).
- Hardening (security review of rounds 38 and 39, continued): on Linux the
  OCR, voice and speech helpers can signal only themselves on every
  kernel, as they already could where the kernel's Landlock scopes
  signals (6.12 and later); voice mode's (preview) speech helper is
  stopped and restarted when it reports an error, keeps listening after
  an occasional failure once it has run a minute, is built with the same
  compiler hardening throughout, and reloads its wake-phrase model only
  when the wake phrase changes.
- Hardening (security review of round 40, `docs/SECURITY_REVIEWS.md`): on
  Linux the OCR, voice and speech helpers can change only their own CPU
  and I/O priority and CPU affinity; voice mode (preview) recognizes its
  own voice heard back as it speaks ("example dot com" for "example.com")
  and its own reading of a sound-alike of "Hey Molt", ends its voice's
  helper if it stops answering, and asks about at most one of a page's
  requests per click it makes; a video's picture-in-picture window isn't
  opened from a voice or agent click; the AI agent's click questions keep the
  page's label in its quotes, name where a form goes when it is another
  site, and ask about a submit input tied to a form from outside it; the
  bundled voice ships CMUdict's licence notice.
- Hardening (security review of round 41, `docs/SECURITY_REVIEWS.md`): voice
  mode (preview) says a long site name from its end, so the site's own
  domain is always said; a voice routine brought in by an import or a copy
  runs only once its sites are confirmed, and sites are confirmed by voice
  only when the question says all of them; reading aloud sizes its pieces
  by how long they take to say (numbers, symbols, spelled-out words); and
  "go back" after a voice click returns to the user's page when the next
  page's server answers slowly.
- Hardening (security review of round 42, `docs/SECURITY_REVIEWS.md`):
  `molt://ai-settings`' Save writes only the settings its form shows, and
  no change is saved that would make `~/.moltbrowser/settings.json` too big
  to read back; voice mode (preview) doesn't say an answer about the page
  that holds "Hey Molt" run into one word or written with look-alike
  letters; and "go back" after a voice click still returns to the user's
  page while that page keeps its frames loading; voice mode counts as
  speaking whenever its voice plays, also while it waits for a page, so
  what it says then is never taken for the user's words; and the built-in
  AI APIs stay off while `settings.json` can't be read.
- Hardening (security review of round 43, `docs/SECURITY_REVIEWS.md`):
  in voice mode (preview), "go back" after "play" or "full screen" that
  loaded another page returns to the page you were on; a command said
  over voice mode's voice that would open a site without a list being
  read ("open three") waits until it has stopped; and a language your
  computer has no voice for is read by one of its own voices, never a
  remote one.
- Hardening (security review of round 44, `docs/SECURITY_REVIEWS.md`):
  in voice mode (preview), the confirmation word is never shown while
  Cast mirrors your screen; an answer to one of the browser's prompts
  said after the page's text was read out waits until the browser has
  read its own question again; a prompt whose word kept changing is
  still answered by voice (its last words are only shown); "repeat"
  never says the word of a prompt that is gone; "go back" after a voice
  press of a plain button leaves the page in one; the microphone waits
  for voice mode's language at startup; and a reading that mentions a
  word like "Molt" no longer keeps your wake phrase out.

### Privacy
- **Voice mode in Spanish** (round 43, second-language;
  `docs/design/TOUCHLESS_BROWSING.md` §4.1, `docs/VOICE_COMMANDS.es.md`):
  voice mode's language is a setting ("Voice mode", "Language"; the
  browser's own language by default). In Spanish it understands commands
  as Spanish speakers say them ("abre YouTube", "reproduce el cuarto",
  "adelanta un minuto y medio", "la penúltima"), answers in Spanish with a
  Spanish voice of the computer, never a remote one, and asks before
  pressing "Comprar", "Eliminar" or "Cerrar sesión". Listening in Spanish
  waits for a Spanish speech model that can be shipped with MoltBrowser;
  until then commands typed in Agent mode work, and voice mode says why
  it doesn't open the microphone. English is unchanged.
- **Everything voice mode says, in Spanish** (round 44, spanish-prompts;
  `docs/design/TOUCHLESS_BROWSING.md` §4.1, §7.3): the browser's prompts
  and a page's dialogs, with Spanish confirmation words ("Para
  permitirlo, di manzana.") and Spanish answers ("bloquéalo", "quédate",
  "descarta", "nunca"), routines and learning ("Ejecutando mis noticias.
  Paso 1: abre YouTube."), reading aloud, the activation guard's
  questions, the planner's steps, and questions about the page, which the
  on-device AI is asked to answer in Spanish. "Oye Molt" is ready as
  Spanish's wake phrase for when Spanish can listen. As hardening, the
  confirmation word is changed when it is said in passing (inside a
  sentence, or unclearly) while something could record it. A check in CI
  keeps every sentence voice mode says in the Spanish catalog. English is
  unchanged.
- **Voice mode learns from use, on this device** (round 41, learning;
  `docs/design/TOUCHLESS_BROWSING.md` §6.8): "remember this as my news"
  saves what you just did by voice as a routine (an Agent-mode workflow,
  Approved on its own sites; secret-looking text asked for at each run),
  "run my news" or "my news" replays it through voice mode's own checks,
  saying each step; names you say often and your corrections ("no, I said
  Queen") bias the recognizer and fix what it mishears; the search box,
  results and player that worked on a site are remembered for it. Never
  in MoltNet or private windows, never synced; settings lists and deletes
  everything, and "Learn from what I say" turns it off.
- **Voice routines keep what the on-device AI did** (round 42,
  planner-routines; `docs/design/TOUCHLESS_BROWSING.md` §6.8): after the
  AI carried out a request, "remember this" keeps its steps too (the pages
  it opened, what it clicked, typed or chose; secret-looking text asked for
  at each run), as a draft that names its sites, which you confirm by
  voice or in Agent mode the first time it runs, and again whenever its
  steps use other sites. Running it repeats the AI's steps exactly through
  the web agent's checks, without asking the AI again, and stops at a step
  it can't find. Nothing is kept in MoltNet or private windows, or while
  "Learn from what I say" is off.
- **Voice routines belong to the profile that taught them** (round 43,
  profile-routines; `docs/design/TOUCHLESS_BROWSING.md` §6.8): each
  profile keeps its routines in its own directory, so another profile on
  the computer doesn't hear, run, change or see them, in voice mode, Agent
  mode or `molt://ai-automation`, and they go with the profile. Routines
  saved before this update are offered to each profile ("Keep them
  here?", by voice or in Agent mode) and kept by the first that says yes,
  by no other after that. A name runs exactly one routine: saving under a
  name in use asks to replace it, and one imported or copied under it is
  called "my news (2)".
- **MoltNet in its own window.** Tor browsing opens in a separate,
  throwaway profile that never shares cookies or storage with your regular
  browsing and never falls back to a direct connection. Per-site Tor
  circuits, a real New Identity, HTTPS-Only, bridge (obfs4/snowflake)
  support, and no more third-party IP lookup.
- **Private-by-default settings.** Third-party cookies blocked, HTTPS-First,
  WebRTC limited to the public interface, network prediction off,
  connections partitioned per site, and requests carry the stock Chromium
  brand so MoltBrowser users don't stand out.
- **AI memory is opt-in** (off by default, existing users included), with a
  pause switch and retention setting, encrypted at rest, and never recording
  MoltNet browsing. Chat history is per profile, encrypted, and never saved
  from incognito.
- **`@ai` prompts stay on your device.** What you type after `@ai` in the
  address bar used to be sent to your search engine for suggestions as you
  typed, passed to extensions that watch the address bar, and kept in the
  address bar's prediction and shortcut data. Now it reaches only the local AI prompt row, in every
  window, also when typed in full-width (`＠ａｉ`) with an East Asian
  input method. A leading `?` means "search the web" (Chromium's forced-search
  shortcut) and goes to your search engine; pasted `?...` text no longer
  offers "Ask MoltBrowser AI" for text the search engine already has.
- Cloud AI replies are labeled with the provider, and each provider asks for
  consent once, listing what context is sent.
- **Fingerprinting protection in the engine.** In normal and incognito
  windows, canvas, WebGL and Web Audio readback get tiny per-site,
  per-session noise, and `hardwareConcurrency` varies per site, so a
  fingerprint taken on one site doesn't match another or tomorrow's. MoltNet
  windows also look the same for everyone: UTC, en-US, letterboxed screen
  size, 4 cores, no WebGL renderer string. Limits are listed in
  `docs/FINGERPRINTING.md`. Kill switch:
  `chrome://flags/#molt-fingerprinting-protection`. It also covers WebGL2
  pack-buffer, float and half-float readback, canvas uploads to WebGPU and
  `AudioWorklet` input; MoltNet windows also farble canvas video exports
  (`captureStream`, `VideoFrame`). Turning Shields off for a site turns the
  noise off there too, and the session seed is no longer visible on renderer
  command lines. Chromium 152's HTML-in-canvas origin trial, which would let
  a site read rendered page content back through WebGPU without the noise,
  stays off.
- Third-party shared workers (a script's worker started from its iframes)
  now get the fingerprinting noise of the site they run under, like the
  iframes themselves, instead of a new random one each time the worker
  starts: their canvas, WebGL and audio values match the site's pages and
  still don't link across sites.
- **Sites can't list your fonts.** In MoltNet windows pages only see the
  fonts your operating system ships with, the same for every MoltNet user;
  in normal and incognito windows they see those plus a small random share
  of your other fonts (1 in 16, different for every site and session).
  This covers CSS, canvas text, `document.fonts.check()`, `local()` fonts
  and `queryLocalFonts()`. Generic fonts (serif, sans-serif, ...) and web
  fonts are unaffected; Shields off shows all your fonts to that site.
- **MoltNet measures text alike on every machine of an OS.** On Linux,
  MoltNet windows lay text out without hinting, as on high-density
  screens, so text sizes no longer depend on your desktop's font settings
  or screen scale, and emoji come from Noto Color Emoji when it is
  installed. On every OS, canvas `measureText()` values are rounded to
  whole pixels (coarser for very large text), so sub-pixel differences
  between machines don't show; drawing is unchanged. Text can look a
  little softer on standard-density Linux screens. Element sizes aren't
  rounded, and font versions still differ between OS releases
  (`docs/FINGERPRINTING.md`, "Text metrics").
- **MoltNet brings its own fonts.** MoltBrowser now ships one font set
  (Arimo, Tinos, Cousine and Noto, with CJK and colour emoji; all under
  the SIL Open Font License, about 48 MB) and MoltNet windows draw all
  text with it, on macOS, Linux and Windows alike: the fonts pages can
  name, the generic families, `system-ui` and the fallback for other
  scripts and emoji, measured the same way on every OS. Nothing installed
  on your computer is used there, so the fonts MoltNet pages get no longer
  depend on the machine, its OS release or its operating system. Text in
  MoltNet windows looks the same
  everywhere rather than native; regular and incognito windows keep your
  system's fonts
  (`docs/FINGERPRINTING.md`, "MoltNet: the bundled font set").
- **MoltNet's video and audio bytes are the same on every machine of an
  OS.** In MoltNet windows video plays with MoltBrowser's own software
  decoders instead of the graphics card's, video frames a page reads back
  are converted on the CPU, and the Opus encoder, the encoders' scaling
  and their resampling compute the same way on every processor, so what a
  page reads back from a video or an encoder no longer shows your
  processor, graphics card or video decoder. Video in MoltNet uses more
  CPU and battery, most at 4K (`docs/FINGERPRINTING.md`, "MoltNet: pixels
  and encoded bytes"); regular and incognito windows are unchanged.
- **What MoltNet pages compute no longer depends on your processor or
  memory.** In MoltNet windows WebAssembly's relaxed SIMD instructions are
  off (pages use their plain SIMD code), `Math.pow` and `Math.tanh` use
  V8's own code, colour conversion (canvas read-back in Display P3, images
  with colour profiles) and audio decoding compute the same way on every
  x86-64 and Arm processor, and V8's memory limits are those of a 4 GB
  machine on every computer (`jsHeapSizeLimit` 2,330,000,000; on Linux,
  the same memory limit for every page process). Pages in MoltNet can use
  about 2 GB of JavaScript memory, and colour-managed images decode more
  slowly (`docs/FINGERPRINTING.md`, "MoltNet: CPU features");
  regular and incognito windows are unchanged.
- **MoltNet's math is the same on every processor and system.** In MoltNet
  windows CSS math functions, `DOMMatrix` and other transforms, canvas and
  SVG geometry, `Math`'s trigonometry, Web Audio's filters, analyser,
  oscillators, panners, compressor and convolution, and WebRTC audio
  levels are computed with one portable math library and Web Audio's plain
  (non-vector) code, so their results no longer differ between x86-64 and
  Arm processors or between Windows, macOS and Linux.
  `navigator.deviceMemory` is now 4, the machine V8's memory limits
  describe; on Windows a MoltNet page process can commit 8 GB on every
  machine, pages no longer collect garbage early when the system is short
  of memory, and same-site MoltNet tabs start sharing processes at the
  same count on every machine. Web Audio in MoltNet uses a little more CPU
  (`docs/FINGERPRINTING.md`, "MoltNet: portable math"); regular and
  incognito windows are unchanged.
- **MoltNet's shapes and hit tests use the same portable math.** In MoltNet
  windows the arcs, curves, strokes, rounded and `corner-shape` corners,
  `clip-path` and `shape-outside` shapes, gradients, SVG filters, colour
  web fonts' rotated layers and HDR gain maps that the browser draws or
  measures on the CPU use that library too, so where a click lands, a
  path's length and the text around a shape are the same on every
  processor and system. MoltNet windows also offer no screen, window or
  tab capture (there is no WebRTC to send it over): `getDisplayMedia()`
  is refused as if the user cancelled, without a picker, and the
  `display-capture` permission reads "denied". Drawing speed is unchanged
  within measurement (`docs/FINGERPRINTING.md`, "MoltNet: portable math");
  regular and incognito windows are unchanged.
- **MoltNet gives pages the same answers on every processor it runs on.**
  MoltNet now needs SSE4.1 on x86-64 (Intel processors from about 2008,
  AMD ones from about 2011; any arm64 processor works): on an older
  processor it doesn't open, from any button, menu, chat or `.onion` page,
  and says why in one sentence, while the rest of MoltBrowser works as
  before. In MoltNet windows `Float16Array` conversions, audio played at
  another speed and JPEG XL images now compute the same way on every
  processor; JPEG XL images there decode up to about twice as slowly
  (`docs/FINGERPRINTING.md`, "MoltNet: what pages can learn about the
  processor"); regular and incognito windows are unchanged.
- **MoltNet's microphone processing is the same on every processor.** In
  MoltNet windows the echo cancellation, noise suppression and gain
  control a page's microphone stream gets compute the same samples from
  the same sound on every x86-64 and Arm processor, and still cancel
  what the browser plays. The audio service uses about 1.5% more of one
  core while a MoltNet page records (`docs/FINGERPRINTING.md`, "MoltNet:
  the microphone's processing"); regular and incognito windows are
  unchanged. The leak test kit now checks these answers too.
- **MoltNet's microphone processing is the same on every OS.** In MoltNet
  windows a microphone is always processed by the browser's own echo
  cancellation, noise suppression and gain control, also when a page asks
  for the system's echo cancellation or the device offers processing of
  its own (macOS's noise reduction, Windows' communications effects), and
  a page reads the same capabilities and settings on Windows, macOS and
  Linux. What the browser plays while a MoltNet page records is mixed the
  same way on every processor, so its echo is cancelled the same way too;
  meanwhile that mixing uses a little more CPU for the device's playback
  (`docs/FINGERPRINTING.md`, "MoltNet: the microphone's processing").
  Regular and incognito windows keep the system's processing. The leak
  test kit checks both cases.
- **MoltNet's microphones and audio math look alike on every machine.** In
  MoltNet windows every microphone reports one format (48 kHz, one or two
  channels, a 10 ms buffer), which the browser converts the device's sound
  to; every camera, microphone and speaker a page may see gets a generic
  name ("Microphone 3f9a") and a group of its own, and Windows'
  "communications" device isn't listed, while pages still pick devices as
  before. On Linux a MoltNet page records from the microphone itself when
  a PulseAudio or PipeWire echo-cancelling or noise filter is chosen as the
  microphone, and on Windows MoltNet never turns on the system's call
  processing. Web Audio, resampling and the microphone's processing now
  treat the tiniest audio values (subnormal floats) the same way on x86-64
  and Arm processors (`docs/FINGERPRINTING.md`, "MoltNet: cameras,
  microphones and outputs" and "MoltNet: subnormal floats"); regular and
  incognito windows are unchanged. The leak test kit checks these too.
- **MoltNet's cameras show one menu of formats.** In MoltNet windows every
  camera offers 640x480 and 1280x720 at 30 frames a second, never its own
  modes: its capabilities, settings and frames are those of the menu,
  cropped and scaled from the camera's picture. A microphone's channel
  count follows the page's request alone, microphone arrays of four or six
  channels work and are mixed down the same way on every processor, Web
  Audio's IIR filters settle at zero like its other nodes, Windows'
  "communications" output can't be selected with `setSinkId()`, and the
  browser, not the page's process, decides when a microphone's processing
  runs in its processor-independent mode (`docs/FINGERPRINTING.md`,
  "MoltNet: cameras, microphones and outputs" and "MoltNet: the
  microphone's processing"); regular and incognito windows are unchanged.
  The leak test kit checks the camera.
- **MoltNet's cameras behave alike in every detail.** In MoltNet windows
  a camera below 1280x720 offers both menu formats too (scaled up); a
  camera's frames reach the page on a fixed grid of 30 a second, in one
  colour space, so their timestamps, `requestVideoFrameCallback()` times
  and the track's statistics follow the grid rather than the camera; they
  carry none of the camera's own times or effect state, and frames a
  camera delivers as GPU images are read back first; `ImageCapture`
  answers as for a camera without controls whose photos are its frames,
  and a page never asks to move the camera (`docs/FINGERPRINTING.md`, "A
  camera's formats"); regular and incognito windows are unchanged. The
  leak test kit checks the camera's `ImageCapture` and timing.
- **Global Privacy Control** is on: every request says `Sec-GPC: 1` and
  `navigator.globalPrivacyControl` is true
  (`chrome://flags/#enable-global-privacy-control` turns it off).
- **`.onion` sites.** They open only in MoltNet windows, where `http://`
  onion sites load under HTTPS-Only. Regular windows never look up, load or
  search-suggest an onion address; they offer to open it in MoltNet. A
  site's Onion-Location is offered as a bar, never followed automatically.
- **Linux MoltNet uses your distribution's `tor`** (packages now recommend
  it), with a clear "install the tor package" message when it's missing.
  Bridges work with the distribution's `obfs4proxy`/`lyrebird` and
  `snowflake-client`, and Settings says which package a bridge needs.
- In regular windows that use a proxy server, images, scripts, downloads and
  WebSockets to `.onion` addresses are blocked before they reach the proxy.
  Sites can announce their onion version with `<meta http-equiv=
  "onion-location">` as well as the header.
- **Less background traffic to Google.** Autofill no longer sends form
  signatures, Translate no longer downloads its ranking model, error pages
  no longer probe Google DNS or gstatic, and the password leak check (which
  can't work without a Google API key) is off by default. Chromium's
  built-in experiment config can no longer switch these, or features
  MoltBrowser turned off, back on. Everything the browser still contacts on
  its own is listed in `docs/NETWORK_TRAFFIC.md`, and the privacy policy
  now names each host.
- **Background traffic re-checked at Chromium 156, and testable.** The
  browser no longer downloads components that only Google features use
  (Indigo, Dictation's connector, the history search strings, on-device
  head suggest, which works only with Google search, and the geolocation
  permission model), no longer registers four more at startup (the actor
  safety lists for Gemini in Chrome, the CAPTCHA list read only for usage
  statistics, Google Payments' amount regexes and the commerce heuristics
  of Google's New Tab Page), and asks for Chromium's on-device model list
  only when a Chromium feature actually wants an on-device model, never at
  startup. Secure DNS can never fall back to Google Public DNS, whatever
  a field trial says. `docs/NETWORK_TRAFFIC.md` is updated for 156,
  including Safe Browsing's move to its V5 list protocol, and lists every
  host in a table the leak kit reads. `leaktest.sh traffic` captures a
  regular window's first run, idle time, a scripted browse, a restart and
  an update check, with every request answered by a local sinkhole so
  nothing leaves the machine, and fails on anything that table doesn't
  allow, naming the time, the step and the likely source, or on a
  component the update check must not name.
- **Translate runs on your device.** "Translate this page" now uses your
  on-device AI model, like the web's Translator API: the page's text never
  leaves the device, Google's translate script and language list are never
  requested, and Translate offers the same 20 languages for everyone. It
  translates only when you click (or for a language you set to "always
  translate"), visible text first, with progress and Stop in the bubble,
  and "Show original" restores the page exactly. Without a model it says
  so and links to `molt://ai`; nothing is downloaded. Page translation is
  off in MoltNet windows, as in Tor Browser: a translated page can see the
  language you read, which MoltNet hides. There, Translate offers nothing
  and, opened from the menu, says why. (Before, Translate couldn't run
  without a Google API key, and with one it sent the page to Google.)
  `docs/design/PAGE_TRANSLATION.md`.
- **MoltNet windows describe the same GPU for everyone.** WebGL there
  reports fixed limits (8192-pixel textures, for example), a fixed list of
  23 common extensions and fixed shader precision, never more than the GPU
  really has; WebGPU finds no adapter, so sites fall back to WebGL. Normal
  and incognito windows are unchanged.
- **MoltNet windows letterbox the page.** The page area is rounded down to
  200 x 100-pixel steps (at most 1400 x 900) and centred, with margins in
  the toolbar colour, so a page's size no longer gives away your window,
  screen or toolbars; it is exactly the screen size MoltNet reports, and so
  are the `device-width`/`device-height` media queries. Fullscreen stays
  letterboxed. MoltNet pages also report a pixel ratio of 1 and pick their
  images for it (canvases and images can look softer on high-density
  screens), and they open at 100% zoom instead of following your regular
  zoom settings.
- **More of MoltNet looks the same for everyone.** Touches report their
  position relative to the page, like mouse clicks, and no finger size or
  pressure; sites can't see your other monitors (`getScreenDetails()` is
  always denied, without a prompt, and moving the window between screens
  goes unnoticed); `screen.orientation` matches the uniform screen size;
  date, time and number fields use US English formats whatever your
  system's language and regional settings.
- **MoltNet windows don't show the browser's language.** Text the browser
  puts in pages that sites can read (form messages such as "Please fill
  out this field.", "Choose File", the default "Details" and "Submit"
  labels, date-field placeholders) is in US English in MoltNet windows,
  and so is the language assumed for text that doesn't declare one (which
  decided the look of Chinese and Japanese characters). The default fonts,
  minimum font size and text encoding there are fixed for your operating
  system instead of following MoltBrowser's language. Regular windows and
  the browser's own interface keep your language.
- **Your settings stay out of MoltNet windows.** Sites in a MoltNet window
  no longer see how you set up your regular browser: not your site
  permissions or blocked sites (including Shields off and sites that may
  no longer ask for a permission), your content defaults (such as blocked
  JavaScript), font and font-size settings, default encoding, Do Not
  Track, third-party cookie choice, ad privacy choices or detectable
  accessibility settings. MoltNet uses MoltBrowser's defaults for them, the
  same for everyone and after every New Identity; what you change in a
  MoltNet window lasts for that session, and nothing done there changes
  your regular settings.
- **Fingerprinting noise costs less.** Canvas and WebGL readback,
  half-float WebGL reads and (in MoltNet windows) canvas video frames get
  their noise 2-4x faster: a 720p camera-like frame takes 5 ms of CPU
  instead of 15 ms on a 2.1 GHz test VM. The noise itself is exactly the
  same, so no site sees different values.
- **Your extensions and regular browsing stay out of MoltNet.** Extensions
  you installed no longer run in MoltNet windows or see their tabs,
  requests and events, even when allowed in Incognito (the built-in PDF
  viewer still works), and settings they control (proxy, privacy, fonts)
  don't apply there. MoltNet also stops showing sites what your regular
  browsing taught the browser: sites you watch a lot don't autoplay with
  sound, `navigator.storage.persist()` no longer reveals bookmarked or
  favourite sites, lookalike-domain warnings ignore the sites you use, and
  certificate warnings you clicked through in a regular window come back.
  Third-party cookies are always off in MoltNet (Shared Storage no longer
  exists in Chromium 156), and it never sends your Windows or Kerberos
  sign-in.
- **No WebRTC in MoltNet windows**, as in Tor Browser. A page could give
  WebRTC a relay server or a peer by name and make your own DNS resolver
  (often your ISP's) look that name up outside Tor, which could tie a
  MoltNet window to your network. Now `RTCPeerConnection` reports WebRTC
  as unavailable there, and the browser gives MoltNet pages no WebRTC name
  lookups, sockets or local-network (mDNS) announcements, even if a page's
  process ignores that. Video calls don't work in MoltNet windows; regular
  and incognito windows are unchanged.
- **MoltNet pages can't reach your machine or local network.** Requests
  to `localhost`, loopback and link-local addresses used to skip Tor, so a
  page could probe the services running on your computer or devices on
  your network. They now go to Tor, which refuses them, as in Tor Browser
  (use a regular window for a local development server).
- **MoltNet windows get Incognito's protections.** Several of Chromium's
  private-window protections only covered Incognito itself. Now, in
  MoltNet too: DevTools settings (including console history) stay in the
  MoltNet session instead of your regular profile; your lock screen and
  system media controls show "A site is playing media" instead of what a
  MoltNet page plays; files a page shares (macOS) or extension cookies are
  never written to your profile folder; links you open from other apps
  (macOS) go to a regular window, never into MoltNet; automatic
  picture-in-picture needs a site you allowed; and Windows Network
  Diagnostics isn't offered on MoltNet error pages (it logs the address).
- **MoltNet's Incognito protections, reviewed again for Chromium 156.**
  Every private-window check in Chromium 156 was checked for MoltNet
  windows. MoltNet now also keeps no WebRTC logs (they would be saved in
  your profile folder and uploaded), picks the language it asks a site
  for from the same short list as Incognito, and doesn't take three
  settings new in 156 from your regular windows: "Never show again" on
  the XSLT warning, the Global Privacy Control setting and the AtMemory
  keyboard shortcut.
- **Nothing a MoltNet window does goes around Tor.** Some browser features
  sent what a MoltNet window gave them outside Tor, or to someone who knows
  who you are. Now the AI chat in a MoltNet window uses on-device models
  only (a cloud provider would get your API key with every page), its
  sandbox tab opens in MoltNet instead of Incognito, its actions and links
  stay in its own window, and it can't set up page watchers that would
  later fetch the page outside Tor. Safe Browsing (which sent download
  URLs and file hashes to Google from your own IP), Google image
  descriptions, location, Cast, phone passkeys and shopping lookups are
  off in MoltNet windows, and "Open all" bookmarks there no longer spill
  into a regular window. What is still outside Tor is listed in
  `docs/MOLTNET_COMPLIANCE.md` §5.7.
- **MoltNet hides your touchscreen, memory, CPU and exact system.** MoltNet
  pages now all see the same mouse-and-keyboard desktop: no touch points, a
  fine pointer that can hover and no touch-event detection (your
  touchscreen still works), 4 GB of memory and an unknown CPU class. Sites
  can no longer ask for your screen's pixel density, viewport, memory,
  network speed, exact OS version, CPU architecture or exact browser
  version through client hints: MoltNet only sends the basic browser,
  platform and preference hints, and `navigator.userAgentData` leaves those
  details blank. New MoltNet windows open at the largest letterbox size
  that fits your screen (1400 x 900 where there is room), so pages start
  without margins.
- **Your Shields-off sites stay in the browser.** Page processes used to
  get your whole list of sites with Shields off, to know where to switch
  the fingerprinting noise off. Now the browser decides for each page and
  each worker as it loads and tells only that page's process, before any
  of its scripts run, so a compromised page process can't read the list.
  Anything that isn't told is protected. Turning Shields off or on applies
  from the next page load (the Shields toggle reloads the page); a page
  that Back restores from memory keeps what it had. Sandboxed pages now
  follow their site's Shields setting too.
- **Zooming no longer shows in MoltNet.** A zoomed MoltNet page used to
  report a size that gave the zoom level away (1120 pixels wide at 125%
  instead of 1400), and with it an accessibility need. The letterbox now
  rounds the page's size as the page itself measures it, at every zoom level
  and screen scale, and the screen size and mouse and touch positions follow
  it, so a zoomed page looks like any other. Zooming in makes the page a
  step smaller, like a smaller window; zooming out past 1400 x 900 makes it
  smaller on screen rather than showing more of it. At 33% and 67% zoom,
  and on a few screen scales, a page can be one step smaller than the window
  allows.
- **Scrollbars and page sizes no longer show the zoom in MoltNet.** A
  page's scrollbar used to be as wide in screen pixels at every zoom (and
  15 or 17 pixels depending on the OS), so measuring it gave away the zoom
  level and the OS. In MoltNet windows scrollbars that take room now
  measure 16 page pixels on every OS (12 when a page asks for thin ones)
  and zoom with the page, so the measurement no longer changes with the
  zoom level (bar a pixel at a few levels; see `docs/FINGERPRINTING.md`).
  Page-size media queries, `vw`/`vh` units and `visualViewport` also
  report whole pixels, so `(width > 1400px)` no longer matches a
  1400-pixel page at 90% zoom. Regular and incognito windows are
  unchanged.
- **One connection speed for every MoltNet user.** `navigator.connection`
  in MoltNet pages and workers used to show the browser's estimate of your
  network's speed, which follows your own connection and changes as pages
  load. It now reads the same for everybody (4g, 200 ms, 1.6 Mbps, no data
  saver) and never changes; lazy loading, web fonts and media preload in
  MoltNet behave the same way for everyone, and MoltNet's request
  scheduling and traffic no longer depend on or feed that estimate.
  Regular and incognito windows are unchanged.
- **One display for every MoltNet user.** The `color-gamut`,
  `dynamic-range`, `video-dynamic-range`, `color` and `monochrome` media
  queries in MoltNet pages now describe the same standard (sRGB, 8-bit,
  standard dynamic range) screen on every machine, matching the colour
  depth MoltNet already reported; Chromium 156 changed how it classifies
  wide-gamut displays. Pages that choose HDR video or wide-gamut images by
  media query serve their standard versions there. Regular and incognito
  windows are unchanged.
- **One scrollbar style per platform in MoltNet.** MoltNet pages now get
  overlay scrollbars on macOS and classic ones on Windows and Linux,
  whatever your system's scroll bar setting says or whether a mouse is
  connected, and changing that setting no longer changes MoltNet pages'
  layout. On a Mac set to always show scroll bars, MoltNet windows show
  them while scrolling. Regular and incognito windows follow
  your setting as before.
- **One audio device for every MoltNet user.** Web Audio in MoltNet pages
  now describes the same output device on every machine: a 48 kHz stereo
  device with a 10 ms buffer and a 24 ms output latency (sample rate,
  latencies, output timestamps, playback statistics, channel count), and
  pages' audio runs at 48 kHz, converted for your device when it uses
  another rate. Surround audio plays as stereo in MoltNet windows. Regular
  and incognito windows are unchanged.
- **Web Audio keeps its own time in MoltNet.** MoltNet pages' Web Audio now
  renders on the same fixed schedule on every machine (480 frames every
  10 ms at 48 kHz), whatever your output device's buffer and timing, and a
  machine without an output device answers like any other (no error
  events, one listed output device). Your device plays the result through
  a short buffer, which adds about 13 to 32 ms of audio latency in MoltNet
  windows. Regular and incognito windows are unchanged.
- **Media playback, devices and memory look alike in MoltNet.** In MoltNet
  pages `<audio>` and `<video>` keep time on a fixed clock instead of your
  output device's, the same on every machine, with or without an output
  device; until a page may use them, every machine lists one microphone,
  one camera and one output device, and asking for a camera or microphone
  the machine doesn't have shows the usual permission prompt instead of
  failing at once; and `performance.memory` reports rounded sizes,
  refreshed every 20 minutes, with a 4 GB machine's heap limit. Media
  sound reaches your speakers a little later (about 60 ms at first,
  settling to 15 to 35 ms), and with Bluetooth headphones a video's sound
  trails its picture by the headset's delay. Regular and incognito windows
  are unchanged.
- **No DRM in MoltNet.** MoltNet pages are told that no media key system
  exists, Clear Key included, whichever ones the build or the operating
  system offers, and a MoltNet window no longer asks which ones there are.
  Regular and incognito windows are unchanged.
- **The same media answers for every MoltNet user.** Media Capabilities in
  MoltNet pages answers from the codecs built into MoltBrowser (video is
  smooth and never power efficient; WebRTC queries are unsupported, as
  WebRTC is off there) instead of your graphics hardware and what you
  played before, and WebCodecs uses MoltBrowser's own software codecs, so
  `"prefer-hardware"` isn't supported in MoltNet windows. Regular and
  incognito windows are unchanged.
- **Recordings, `local()` fonts and storage limits.** MediaRecorder in
  MoltNet pages records with MoltBrowser's own software encoders (VP8, or
  VP9 for MP4), threaded for the 4 cores MoltNet reports, never with your
  graphics hardware. Wherever fingerprinting protection is on, a
  `@font-face` `local()` font is found only through the font families the
  page may already name, so an installed font the page can't see costs
  exactly what a missing one does. And a MoltNet site can store at most
  200 MiB (600 MiB for all sites, 800 MiB of blobs) on every machine,
  instead of limits that follow your memory. Regular and incognito windows
  keep Chromium's recording and storage limits.

### MoltShield
- **Rebuilt on Brave's adblock-rust** with EasyList, EasyPrivacy and uBlock
  Origin lists (~151k rules, daily updates). Now covers scripts, images,
  XHR/fetch, WebSockets and beacons, not just pages and frames; adds
  cosmetic filtering, scriptlets, a per-site Shields toggle and blocked
  counts. ~6 µs per request (the old matcher took 5–17 ms).
- Typing a tracker company's site (e.g. hotjar.com) no longer lands on a
  blocked page.
- **Tracking parameters are stripped** (fbclid, gclid, msclkid, utm_* and
  uBlock Origin's `$removeparam` rules, honoring its exceptions) from links
  you open, before the request leaves the browser, and from page requests,
  including their redirects. Turn it off in molt://ai-settings ("Strip
  tracking parameters"); kill switch: `chrome://flags/#molt-shield-removeparam`.
- **Procedural cosmetic filters work** (`:has-text()`, `:upward()`,
  `:matches-css()`, `:xpath()`, `:remove()`, `:style()` and more). They
  run in an isolated world; list text is vetted and never executed.
- The cookie-banner killer only ever clicks "reject", and only inside known
  consent platforms; an opt-in uBlock "Cookie Notices" list covers the rest.
  Scriptlet arguments were audited and can't break out into page script.

### On-device AI
- Context windows sized to the model and your RAM (was a fixed 2k); the
  system prompt is never cut; multi-turn chat reuses the prompt cache.
- Reasoning models show only the answer; Stop cancels only its own chat;
  models unload when idle or under memory pressure; CPUs too old for
  on-device AI get a clear message instead of a crash.
- Model downloads are hash-verified and resume correctly (resuming used to
  corrupt files); every model shows its licence with a link, and Llama/Gemma
  terms must be accepted before download.
- Page context reaches the side-panel chat and always matches the tab's
  current page (it used to answer from the previous page after you
  navigated).
- **llama.cpp updated to b11641**: Gemma 4 support (Gemma 4 E4B joins the
  catalog once its download is pinned) and upstream fixes for GGUF and
  tokenizer parsing (integer overflows, size checks, out-of-bounds reads).
- **GPU inference on Linux and Windows, built but off by default.** With the
  build switch `molt_llama_vulkan`, on-device models run on the GPU through
  llama.cpp's Vulkan backend, as many layers as fit in its memory, still in
  the model's sandbox. The CPU takes over when there is no usable GPU
  (software renderers and virtual GPUs are skipped), when the GPU can't hold
  the model, or after a GPU crash or reset, which no longer counts against
  the model. Shaders are compiled at build time with Chromium's own glslang.
  It stays off until tested on real GPUs; on Windows it runs on the CPU for
  now (`docs/design/SANDBOXED_INFERENCE.md` §11).
- **GPU inference remembers drivers that fail, and compiles less.** In the
  builds with GPU inference, a graphics driver that fails three times in a
  month is no longer used for on-device AI until it changes (retried after
  30 days, after a MoltBrowser update, or from molt://ai-settings, which
  also gains "Use the GPU for on-device AI": Automatic or Off). The GPU's
  compiled pipelines are kept between loads, checked before reuse and
  deleted with a model's data (`docs/design/SANDBOXED_INFERENCE.md`
  §11.10–11.12).
- **Audio for the Prompt API, and a lighter GPU build.** Sites you allow
  can give the Prompt API spoken audio (up to 30 seconds a clip, four per
  request) once a model that hears audio is installed; the page's audio is
  decoded in the page's own process and the model receives only plain
  16 kHz samples, in its sandbox; sites you haven't allowed learn nothing
  new. The GPU build's shaders shrink from 40 MB to 2.6 MB, and on Windows
  the GPU drivers are now loaded before the model's sandbox locks down
  (GPU inference stays off until tested on real GPUs)
  (`docs/design/SANDBOXED_INFERENCE.md` §11.14, §11.15 and §13).
- **On-device AI on older x86 processors.** Models no longer need AVX2:
  the best kernels the processor supports are picked when a model loads,
  AVX on Intel Sandy Bridge/Ivy Bridge and AMD Bulldozer-family chips,
  SSE4.2 on 2008-2010 Core chips and on Atom, Celeron and Pentium chips
  without AVX. AVX2 processors run exactly the code they ran before. Only
  processors without SSE4.2 (Core 2, Phenom and Athlon II, Atoms before
  2013) still get the "use a cloud model" message
  (`docs/design/SANDBOXED_INFERENCE.md` §12).
- Fixed a crash on the first on-device reply in official Linux builds: a
  Control Flow Integrity check tripped on llama.cpp's internal calls. Found
  and fixed in an emulated official build; to be confirmed on a real one.
- Memory search matches words regardless of case in Latin, Greek, Cyrillic
  and Armenian scripts; existing memories are re-indexed once.
- Gemma 4's reasoning is hidden while it streams, so you see only the answer.
- Reader commands (`/summarize`, `/tldr`, `/simplify`, `/eli5`, `/receipt`,
  `/chapters`, `/translate`) always read the page you're on, not the one you
  just left.
- **Web AI APIs on your own model.** Sites can use the Prompt API
  (`LanguageModel`), `Summarizer`, `Writer` and `Rewriter` on your
  on-device model, never Google's, after you allow them in a bar at the top
  of the tab; a site never starts a model download. They
  report only coarse limits, run one page request at a time beside your
  chat, and are off in MoltNet.
- **Sites using on-device AI.** Your Allow / Block answers for the web AI
  APIs are remembered per profile (Incognito keeps its own until it
  closes), and closing the bar three times stops a site asking for a week.
  Settings lists the sites you allowed, blocked or paused, with Remove
  (which also ends that site's sessions) and a switch for the APIs; Clear
  browsing data and a profile reset clear the answers. `LanguageDetector`,
  whose model needs Google, now reports "unavailable" for everyone.
- **Search memory by meaning.** molt://memory finds a page from what it was
  about, in your own words and language, with an optional on-device search
  model (Qwen3-Embedding 0.6B, Apache 2.0, about 640 MB, downloaded when you
  ask) running in the AI sandbox. Memory is re-indexed in the background,
  only while Memory is on; keyword matching stays the fallback. The model is
  offered once its download is pinned.
- **`@memory` in the address bar.** Type `@memory` and what you remember to
  see the best few pages from your AI memory (title and URL); Enter opens
  `molt://memory/?q=…` with that search. Results by matching words come at
  once and are re-ranked by meaning when the search model is already
  loaded (typing never loads it). The text you type after `@memory` goes
  to no search engine, extension or server, and is never preconnected,
  prefetched or kept in the address bar's shortcut and prediction data.
  Not in Incognito, Guest or MoltNet windows; nothing is searched while
  Memory is off or paused.
- **Structured answers for sites.** A page's
  `LanguageModel.prompt(..., {responseConstraint})` JSON Schema is now
  enforced: the on-device model can only write JSON that matches it, and the
  page gets the answer only once it parses. Common schemas are supported
  (types, properties, required, items, enums, small numeric and length
  bounds, anyOf); others, and regular expressions, fail with
  `NotSupportedError`. The schema is read only inside the AI sandbox.
- **Translator API on your own model.** A page's `Translator` now
  translates with your on-device model, never Google's TranslateKit, and a
  page can no longer make the browser download translation components. It
  serves a fixed set of 20 languages (the same for everyone), asks with the
  same bar and remembers the same answer as the other web AI APIs, returns
  only the translation, handles long text piece by piece, and is off in
  MoltNet. The `TranslatorAPIAllowed` policy still turns it off.
- **Images for the Prompt API.** With a model that sees images (Qwen3-VL
  2B, Apache 2.0, offered once its download is pinned), a site you allowed
  can ask your on-device model about images: `LanguageModel` with
  `expectedInputs` `"image"`, up to four per prompt. Images are decoded by
  Chromium's own decoders and scaled in the browser; the AI sandbox gets
  only raw pixels within fixed limits, never an image file. Whether your
  model sees images doesn't change what `availability()` tells a site.
  The model downloads together with its image component, each file
  checked against its pinned hash, and counts as downloaded only when
  both are complete.
- **The web agent can see the page.** With a model that sees images, the
  agent also gets a screenshot of the visible part of the tab it works in,
  at each step, so it can pick icon-only buttons and find its way on
  visual pages. Only http(s) pages on the sites the run may use, never
  `molt://` or `chrome://` pages; password, payment, one-time-code and
  autofilled fields and embedded frames are greyed out first, and each
  element the agent can act on is tagged with its id. The screenshot stays
  on your device, isn't saved, and doesn't change the rules: the agent
  still acts only on listed elements, and asks before forms, other sites
  and payment fields. Text-only models work as before; turn it off at
  `chrome://flags/#molt-agent-screenshots`.
- **The web agent can use a site's own tools.** On a page that offers
  tools for AI agents (WebMCP, in Chromium 152's origin trial), the agent
  sees them next to the page's buttons and fields and can call one
  instead of clicking through forms: only the page's own tools, on the
  sites the run may use, with arguments checked against the tool's
  description of them. A tool the site doesn't mark as read-only, a form
  tool, and one that takes a payment card or a one-time code ask you
  first, showing every argument; tools that take a password or a file are
  never offered. What a tool answers is treated as page text. Turn it off
  at `chrome://flags/#molt-agent-site-tools`.
- **Site tools in frames, and in the AI chat.** The agent also sees the
  tools of frames that belong to the page's own site (exactly its origin;
  never another site's frame, or a frame inside one), and a call runs only
  in the very page or frame that listed the tool; when it asks you, it
  shows the frame's address. In the AI chat, a typed request on such a
  page can propose one of the site's tools: MoltBrowser shows the tool,
  the frame and every argument, and runs it only after you click Allow,
  in Auto mode too and for tools the site calls read-only. The same switch
  turns both off.
- **The web agent plans first.** Before it acts, the on-device model writes
  a short plan for the task (at most 6 steps, each with how to tell it's
  done), shown above the agent's steps with the current one marked. The
  agent follows it step by step and has it rewritten when the model asks,
  when actions keep failing or when a step drags on; the third time a plan
  fails, the run stops with a clear message. A plan never lets the agent do
  more: it is treated as page-influenced text, and every action is still
  checked and asks you exactly as before. If the model can't write a usable
  plan, the agent works as it did without one. Turn it off at
  `chrome://flags/#molt-agent-planner`.
- **Teach once, run again: save an agent run as a workflow.** After the web
  agent finishes a task, "Save as automation" in the chat's agent bar keeps
  the steps that worked as a draft Agent-mode workflow. Anything the agent
  typed that looks like a password, code, key or card number isn't saved:
  the workflow asks you for it each time it runs (card and one-time-code
  fields you enter yourself). A draft can't run until you have reviewed it
  in Agent mode and confirmed the sites it may use; it then starts
  untrusted, so it won't submit forms until you trust it. Runs that used a
  site's own tool, and runs in MoltNet windows, can't be saved. Workflow
  runs also no longer save the values you type when you start them.
- **Agent mode keeps up with changing sites, and replays site tools.** Each
  recorded step also remembers its element by its role and name, label,
  stable attributes, text and place on the page; when a site changes and
  the recorded selector no longer finds it, the replay tries those in
  order, never picking another kind of element, a page of another site, or
  a password field for an ordinary step, and asks you before it uses a weak
  match. The run's history shows what found each element. A site tool you
  allow in the AI chat while recording becomes a step, replayed only if the
  site still offers the same tool with compatible arguments, and asking you
  unless it only reads or the workflow is trusted on that site; values that
  look secret are asked at each run. A frame of another site can offer its
  tools to the agent only after you allow that site on that page (for this
  session, or always, removable in Agent mode); every call to one asks you
  and names both sites, and MoltNet windows never use them.
- **Touchless browsing, first part: understanding what was said.** A
  direct-command grammar turns a recognized utterance into a command
  without the AI model (open a site, search, tabs, scrolling, zoom, media,
  reading, choosing, typing, "no, I said ...", routines), and a matcher
  finds the item on screen that "the fourth one", "number 12" or "the live
  one by Queen" means, sound-alikes included, asking when two items fit.
  Both run on the device in a few milliseconds; not yet connected to a
  microphone. What you can say: `docs/VOICE_COMMANDS.md`.
- **Touchless browsing: voice commands do what you meant, and answer
  aloud** (preview, behind `chrome://flags/#molt-voice-mode`).
  Typed in Agent mode's new "Type a voice command" field until the browser
  can hear, "open YouTube", "search for Bohemian Rhapsody", "play the
  fourth one" or "the live one by Queen", "pause" and "go back" are done
  on the page, and the browser says what happened through your system's
  voices: the results with their channels and lengths, then "Say a number
  or a name"; which one you meant when two fit. A site it doesn't know is
  searched for, never guessed. Buying, paying, deleting, sending, posting,
  subscribing, signing out and sending a form wait for a spoken "yes";
  password, card and code fields are never typed into or read out, and
  page text is only ever read, never obeyed. Voice mode stays off in
  MoltNet windows.
- **Touchless browsing: the browser listens** (preview, behind
  `chrome://flags/#molt-voice-mode`). "Hey Molt, open YouTube" is done as if
  typed: the microphone, with the browser's own sound cancelled from it,
  feeds MoltBrowser's on-device speech engine in a sandboxed helper that
  can't write files, reach the network or start programs; for 8 s after an
  answer, or while it waits for a yes or a choice, no "Hey Molt" is
  needed; "stop" always works; videos are turned down while you speak; a
  bar under the page shows what it hears as you say it, with a short sound
  for each state. Turned on with the toolbar's Voice button, in settings
  (also at every start, and an "Always listening" mode), or by voice. A
  page reading aloud is never cut off by voice mode, and what it says
  isn't taken as a command. It never listens in MoltNet windows. How:
  `docs/VOICE_COMMANDS.md`.
- **Touchless browsing: voice mode speaks with its own voice** (preview,
  behind `chrome://flags/#molt-voice-mode`, bundled with every download).
  Answers are spoken by an on-device voice that
  sounds the same on every OS, in a sandboxed helper like the speech
  engine's, and every word is said: numbers, prices, dates, times, counts
  like "1.2M", abbreviations and web addresses ("example dot com") are read
  as words, and names it doesn't know are sounded out instead of skipped.
  The browser plays it itself, so the microphone's echo cancellation
  removes it: you can talk over it with a new command ("the third one")
  without "Hey Molt", and it stops at once. A page's own speech can't
  pause it, and it can't cut a page's speech short. The system's voices
  remain the fallback when it isn't installed or stops working, and Linux
  no longer needs speech-dispatcher for voice mode to speak. Details:
  `docs/design/VOICE_HELPER_PROTOCOL.md`.
- **Touchless browsing: the browser's questions and a page's dialogs
  answered by voice, with a spoken word in place of a click** (preview,
  behind `chrome://flags/#molt-voice-mode`). While voice mode listens,
  permission requests, a page's messages, questions and requests for text,
  "leave this page?", downloads that may be harmful and the offer to save
  a password are read with the site they come from and answered by voice.
  Allowing a permission or keeping a risky file takes a word the browser
  picks at random for that request and says ("To allow it, say harbor"),
  heard after it has finished speaking with no other sound in the way; it
  counts once, for that request, within seconds, an earlier request's word
  never answers a later one, and a wrong word turns the request down. A page's dialogs are read as the site's words, one that shows
  dialog after dialog is cut short, and passwords are never said. Voice
  mode's clicks are also better contained: a page can't use them to put
  another window in full screen, or to fill your history so that "go
  back" stays on it. Details: `docs/design/TOUCHLESS_BROWSING.md` §7.3.
- **The AI agent sees and acts on pages as voice mode does, and voice mode
  takes open-ended requests.** Outside MoltNet windows the web agent reads
  a page through its accessibility tree (numbered items, lists of results,
  fields with password, card and code fields marked) and clicks, types,
  chooses options and scrolls through accessibility actions, which pages
  treat as your own interaction, so a video it starts plays with sound.
  Before each action it checks the element is still there and still the
  same, and reads the page again if not; it never types into password,
  card or code fields there, and asks you before leaving the site or
  sending a form as before. Pages without a usable accessibility tree, and
  MoltNet windows, keep the agent's previous way of reading pages. In
  voice mode, what the commands don't cover ("find me a train from Paris
  to Lyon tomorrow") goes to the agent's on-device planner: each step is
  said before it runs, anything that needs your approval waits for a
  spoken "yes", and "stop" ends it; without a model installed, the browser
  says so and what you can say instead. Runs that acted this way can't yet
  be saved as workflows. The chat agent's use of the accessibility tree is
  off until `chrome://flags/#molt-agent-page-map` is turned on; voice
  mode's runs always use it.
- **Touchless browsing: voice mode knows the big sites and reads pages
  aloud** (preview, behind `chrome://flags/#molt-voice-mode`). On YouTube,
  Google, DuckDuckGo, Bing and Wikipedia, built-in site skills (data
  compiled into the browser, checked against stored copies of the sites'
  pages) say where the search box, the results, the player's buttons and
  the next page are: "search YouTube for ..." types into YouTube's own
  box, results are read as the site shows them, and "skip the ad" and
  "next page" work; a site that changes falls back to the usual guessing.
  "Read the page" reads the article, not its menus or ads; "read the
  section on history", "read the selection", "next heading" and "next
  paragraph" work too, "stop" or any command stops it where it is,
  "continue reading" goes on, and "faster" or "slower" set a reading speed
  that is kept. Page text read aloud is never taken as a command. Details:
  `docs/design/VOICE_SKILLS.md`.
- **Touchless browsing: listening and the spoken word hardened** (preview,
  behind `chrome://flags/#molt-voice-mode`). When something was said is
  now judged by when the microphone captured it, not when the speech
  engine reported it, and the spoken word in place of a click counts only
  when the engine kept up. Where the microphone has no echo cancellation,
  voice mode's own voice is treated like any other sound: while it speaks,
  "stop" interrupts it and the command follows (voice mode says so). A
  word heard as possibly one of two is asked again instead of turning the
  request down. A risky file is kept by voice exactly as the downloads
  button's warning keeps it, and the offer to save a password is read
  whenever it appears. `~/.moltbrowser/settings.json` has one writer, so
  settings changed at the same time all stay and a crash can't leave half a
  file. Details: `docs/design/TOUCHLESS_BROWSING.md` §5.1, §7.3 and §7.5.
- **Touchless browsing: ask voice mode about the page** (preview, behind
  `chrome://flags/#molt-voice-mode`). "What is this page about?", "read me
  the main points", "what does it say about the battery?", "who wrote
  this?", "what's the price?" and "tell me more" are answered by the
  on-device AI from the page's text, in a few sentences that start with
  "The page says", and the browser says when the page doesn't say. The
  page's text goes to the model marked as data, the answer is checked and
  only ever said (it never clicks, opens or asks anything), an answer
  holding "Hey Molt" isn't said at all, "stop" ends it, and nothing is
  kept; never in MoltNet windows. Without a model, the browser says how to
  get one. Details: `docs/design/TOUCHLESS_BROWSING.md` §5.4.
- **Touchless browsing: the spoken word in place of a click hardened**
  (preview, behind `chrome://flags/#molt-voice-mode`). The word that allows
  a permission, keeps a risky download or confirms a routine's sites is
  now said aloud only with voice mode's own voice, on a microphone with
  echo cancellation, while no page or extension uses a microphone; never
  with the system's voices. Otherwise it is shown in large letters in the
  bar under the page (not to screen readers) and the browser says "say
  the word on your screen"; while the screen or a window is shared there
  is no word, and "no" still works. A word that something may have heard
  or seen after the fact is replaced. "Say the confirmation word aloud even
  when another program could hear it" in settings is for those who can't
  see it. A command said over voice mode's own voice without "Hey Molt"
  that goes to another site, types or runs a routine now waits until it
  has stopped, and "play" no longer lets a page's history entry cost an
  extra "go back". Details: `docs/design/TOUCHLESS_BROWSING.md` §6.6, §7.3
  and §7.5.
- **Touchless browsing: the whole browser by voice** (preview, behind
  `chrome://flags/#molt-voice-mode`), in English and Spanish. Bookmarks
  ("bookmark this page", "open my bookmarks"), history ("show my history",
  "reopen the closed tab"), downloads ("open the last download", never a
  file that could run programs), settings ("open privacy settings"; always
  listening by voice after a "yes", while what weakens a protection stays
  a click), windows ("new private window", "switch to the other window";
  voice mode never listens in MoltNet), the AI chat ("ask the AI ...",
  answered aloud and never acted on), and the browser's own buttons and
  menus ("open the menu", then "click Settings"; never a permission's or a
  download's warning). Also the volume to a level, the playback speed and
  captions on any player, "undo" for what voice mode did last, "start
  over", "next match", punctuation said while typing ("comma", "period"),
  a known site's name on its own, and "where am I?" and "what can I say?"
  for what you are in. Voice mode can be offered at first run (built, off
  until switched on at `chrome://flags/#molt-voice-mode-at-first-run`). Details: `docs/VOICE_COMMANDS.md`,
  `docs/design/TOUCHLESS_BROWSING.md` §2.
- **Voice mode is on by default, with a microphone on the home page**
  (round 45). The page a new window or tab opens on starts with a big
  microphone under "Which site would you like me to open?"; clicking it
  (or pressing Enter, as it has the focus) starts voice mode, which says
  it is on and asks which site to open. The site's name alone, like
  "Facebook", or "I want to go to Facebook", opens it at its official
  address: 38 popular sites (Facebook, Instagram, WhatsApp, X,
  LinkedIn, Reddit, TikTok, Amazon, eBay, Netflix, Spotify, Gmail,
  Outlook, Google Maps, BBC, CNN, GitHub, PayPal, ChatGPT, Claude and
  others) are now in voice mode's built-in list of verified addresses,
  next to YouTube, Google, Wikipedia and the search engines. A name it
  doesn't know is searched for on the web, never guessed as an address.
  "Search Instagram for cats" searches the web when a site has no search
  page voice mode can use. The microphone still opens only when you start
  it: the home page's script can't start it without your click, and
  MoltNet windows don't show it. `chrome://flags/#molt-voice-mode` turns
  voice mode off. Every download now carries voice mode's speech engine
  and its own voice (about 180 MB more), so it listens and speaks with
  nothing else to install.

### Fixed
- **Voice mode (preview) hears "Hey Molt" far more reliably** (round 45,
  from the spoken suite on a real build). The wake-phrase spotter missed
  about one in seven phrases in a long session; the speech helper now
  also listens to the words themselves while someone speaks, and takes
  speech that starts with the phrase as written or sounding like it
  ("Hey, Malt", "Himalt"), with nothing written for any other speech.
  97 of 100 test phrases woke it, up from 86, with no new false
  wake-ups (`docs/design/SPEECH_HELPER_PROTOCOL.md` §8.4). A phrase begun
  just as the follow-up window closed was lost, and the helper rebuilt
  its voice activity detector on every change of the window, losing the
  speech it was following; neither happens now. At a browser prompt,
  "no" heard as "now" blocks or declines, and four more misheard
  commands are understood. A command with one word misheard ("close this
  tip", "Joe my downloads", "on mute") or a scrap of "Hey Molt" in front
  of it ("halt. Play the live one") is now taken as the command it sounds
  like, when nothing else fits and only one command does, and only for
  commands safe on a guess; on the spoken suite's misheard utterances it
  understands 15 of 65 it didn't, and none of 100 everyday sentences
  became a command; on a real build the spoken suite by file went from
  68% to 70%, typed stayed at 100% and the live microphone at 67%.
  "Open the menu" on a slow machine read out the
  toolbar's buttons instead of the menu; it now waits for the menu to
  show.
- **Workflows, routines and settings files hold up to crashes, odd files
  and a busy window** (round 44, storage-robustness). A routine being kept
  from before profiles when the browser closed is put back to be offered
  again (or finished, if the profile already has it), never lost and never
  given to a profile without asking. The Agent studio reads and saves on
  background sequences, the profile's shared with voice mode, so the
  window never waits on the disk and two changes to a routine never mix.
  `settings.json`, the voice learning file and the `.molt` files are read
  only when they are regular files of a sane size: a pipe, a device or a
  folder in their place is left alone (the settings page says so) instead
  of holding up shutdown. A `settings.json` kept by a dotfile manager, a
  link to a file in your home folder, stays a link. The automation audit
  log is now created when missing.
- **Workflows and settings: never on the window's thread, safe with two
  browsers, and voice mode's names and a page's numbers in Spanish too**
  (round 45). `molt://ai-automation`, the AI chat's saves, recordings,
  runs and the scheduler read and write workflows in the background, and a
  read never holds up quitting (a home folder on a network drive that
  stopped answering no longer hangs it). Two workflows saved at the same
  moment, in one browser or two sharing a home folder, never replace each
  other, and a temporary file left by a crash mid-save is cleaned up; a
  workflow put back after a move that was cut short always finds a name of
  its own, and the Agent studio, reloaded while it waits for an answer,
  only shows its own. On
  Windows a linked `settings.json` stays a link, and a linked workflow is
  never followed. Browser tests use a home folder of their own. A routine
  name that sounds like another in Spanish ("noticias" and "las noticias")
  counts as taken; the web agent's questions are asked in Spanish; and a
  Spanish page's views, dates and lengths ("1,2 M de visualizaciones",
  "hace 2 años") are read as the numbers they are.
- **A Windows clock set before 1970 no longer ends the browser** when an
  automation writes its audit timestamp (it records the epoch instead), and
  a schedule whose time can't be converted has no next run.
- **OCR of scanned PDFs works.** A PDF with no text layer (`/pdf`, or a PDF
  attached in the AI chat) was handed to tesseract as a PDF, which it can't
  read: it decodes images through leptonica, which writes PDFs but doesn't
  read them. So this fallback never produced text. Now the sandboxed
  document parser renders the first 20 pages with PDFium (200 dpi, at most
  25 megapixels a page; no JavaScript, no system fonts) and tesseract reads
  those images one page at a time. The browser checks every page image
  before tesseract sees it. The text comes back with `--- Page N ---`
  headers and says when pages were left out; one 3-minute limit covers the
  whole PDF.
- **The AI chat's commands work in the side panel.** The web agent, `/fill`,
  `/vault fill`, `/vault find`, `/triage`, `/ask-tabs`, `/trackers`,
  `/reputation`, `/hops` and `/js` looked for the chat's window in a way
  that only finds a chat opened as a tab, so in the side panel they
  answered "no owning browser" or found nothing. They now act on the page
  in the chat's own window (never another window, never the chat itself;
  MoltNet windows stay apart), and the agent no longer starts on the chat
  when it is opened as a tab.
- **Typing into multi-line text boxes works.** The agent's and the chat's
  page actions failed on a `<textarea>` (a message or address box) and
  only filled single-line fields.
- **MoltBrowser's own pages work with screen readers, the keyboard alone
  and voice control.** The AI chats, the agent studio, automations,
  settings, the MoltNet and import popovers, New Tab, memory and update
  pages have names on every control, headings and landmarks, real buttons,
  a visible focus ring, dialogs that take and return focus and close on
  Escape, and no hidden control in the tab order. A finished AI answer,
  agent steps and status are read out once; errors at once. Animations stop
  for reduced motion, high-contrast mode is supported, text sizes follow
  the user's font size, and every text colour meets WCAG AA contrast (some
  button fills are a shade darker). The toolbar's AI mode and Agent mode
  are toggle buttons that say whether their panel is open, and MoltNet
  says its state in words. CI checks every page with axe-core and a
  contrast script ([ACCESSIBILITY.md](docs/ACCESSIBILITY.md)).

### Engineering
- **A real test build on GitHub's runners** (`.github/workflows/molt-test-build.yml`,
  `tools/ci/molt_test_build.sh`): Chromium 156 with the overlay, built as a
  component build with DCHECKs on (`chrome`, `molt_ai_unittests`,
  `browser_tests`) in a chain of 6-hour stages that pass the out dir along,
  then MoltBrowser's unit and browser tests under Xvfb. A run can resume
  from an earlier run's out dir, so after a fix only what changed is rebuilt
  (`tools/ci/molt_ci_times.py` keeps ninja's file times honest across a
  fresh sync). It is a test build, not a release.
- **Windows release builds without DCHECKs** (`configs/windows-x64.gn`):
  its non-official build had turned Chromium's debugging-only checks on.
  Moving Windows to an official build is on the build machine's list
  (`docs/BUILD_MACHINE_CHECKLIST.md` §3.3).
- **Touchless browsing, first part: the page map** (not switched on yet;
  `docs/design/TOUCHLESS_BROWSING.md` §6.3, §6.5). The browser can read any
  page through Chromium's accessibility tree, as screen readers do, as a
  numbered list of what can be acted on (in reading order, numbers stable
  while the page is unchanged) and the lists to choose from (search
  results, videos, rows), each entry with its title, channel or site,
  duration, counts and date, ranked so "the results" is the main list. It
  acts as assistive technology does (press, focus, scroll, set text,
  submit, play and pause), never writes a password, card or one-time code
  field, and refuses a target that is no longer on the page. Hand-built
  YouTube-, Google- and Wikipedia-like pages test it, a new fuzzer covers
  hostile trees, and the first browser tests drive a video site from search
  to sound by these actions alone.
- **Touchless browsing: numbers and a caption bar on screen** (not switched
  on yet; `docs/design/TOUCHLESS_BROWSING.md` §5.3, §5.5). For people with
  partial sight, the browser can draw a large, high-contrast number on
  everything on screen that can be acted on, a thick ring around the item
  it reads or acts on, and a large-type caption bar under the page with
  what it heard and what it is doing. The browser draws all of it above and
  below the page, never in it: pages can't read or fake it, it takes no
  focus, and the page's size changes only when the bar appears or goes.
  Numbers never cover each other, follow scrolling and go away when the
  page changes; the caption bar is a live region for screen readers; sizes
  and colours follow the user's text size and contrast settings
  ([ACCESSIBILITY.md](docs/ACCESSIBILITY.md) §5). The page map now keeps
  items' positions current as a page scrolls.
- **Touchless browsing: a speech helper that listens** (not switched on
  yet; `docs/design/SPEECH_HELPER_PROTOCOL.md`). `molt-speech` hears the
  wake phrase ("Hey Molt"), notices when you stop speaking and writes down
  what you said, word by word as you speak, on your computer's processor
  and with nothing from the network: sherpa-onnx with the Kroko streaming
  recognizer, a keyword spotter and Silero's voice activity detector, the
  choices of the voice bench. It runs as a separate helper process the
  browser starts once per voice session; it reads only its own model
  folder, cleans the names it gets from the page before they reach the
  recognizer, bounds everything it holds and writes, and stops at the first
  malformed message from the browser. `scripts/bundle-speech.sh` builds it
  and ONNX Runtime from pinned sources into one executable, with its three
  models (about 80 MB, bundled with every download); a
  new fuzzer covers what the browser sends it.
- **Voice mode end to end** (`tools/voice_e2e/`, `docs/VOICE_E2E.md`): a
  kit that speaks to a built browser through a virtual microphone and
  checks what happens: 92 scenarios over every core task of touchless
  browsing (the owner's song scenario with "Hey Molt" and always
  listening, forms, a shop up to its confirmation, webmail, media,
  bookmarks, windows, prompts answered by their confirmation word, and
  page audio, replayed words and trap history entries that must not
  act), on local copies of the sites, with speech rendered by two pinned
  offline voices at two speeds, quiet and with music, through PulseAudio
  or Chromium's file capture, and typed for comparison. It reports
  success, what was heard against what was said, and the time from the
  end of speech to the action, against Phase 1's exit. The browser writes
  what voice mode heard and said only with a test switch
  (`--molt-voice-test-log`), never a confirmation word, and nothing from
  MoltNet windows.
- **Voice bench** (`tools/voice_bench/`, `docs/VOICE_BENCH.md`): a
  reproducible kit that measures open-source, on-device speech engines for
  touchless browsing (wake phrase, end of speech, streaming and
  per-utterance recognition, biasing toward the names on screen, voices)
  on a 300-command test set rendered with several voices under noise,
  music and the browser's own speech, plus real speech. Every download is
  pinned by SHA-256 with its licence; it runs on Linux, macOS and Windows.
  The first results keep sherpa-onnx as the proposed speech engine, with
  Kroko EN for streaming recognition, and show that echo cancellation and
  a text front end for the voices are required.
- **MoltNet leak test kit** (`tools/leak_test/`, `docs/LEAK_TESTING.md`):
  one command runs a built browser's MoltNet window in a network namespace
  where only Tor's traffic may leave. It captures every packet and every
  name lookup. It drives 21 leak tests (WebRTC, DNS prefetch, prefetch and
  prerender, fonts and favicons, beacons and pings, CSP/NEL reports,
  WebSocket, WebTransport, workers, downloads, localhost and LAN, QUIC,
  mDNS, certificate fetches, the built-in AI APIs, geolocation, extensions,
  and onion addresses in regular windows), the identity and fail-closed
  steps, and the uniformity checks at several window sizes, zoom levels and
  scale factors. It writes a pass/fail report with evidence, plus JSON; a
  `diff` command compares two machines or two locales. It covers most of
  MOLTNET_COMPLIANCE.md §4. The kit's own tests run in CI.
- Chromium is pinned in one place (`chromium_version.txt`); copied upstream
  files are tracked as a patch series with rebase tooling (`docs/REBASING.md`).
- One ordered build-machine runbook from a fresh sync to a signed release
  draft (`docs/BUILD_MACHINE_CHECKLIST.md`): what each merged pull request
  still needs (compile hot spots, unit tests and their known failures,
  fuzzers, device checks, the leak kit, offline signing), tagged with the
  pull request it came from, and the owner's open decisions.
- CI: actions pinned to commits, least-privilege tokens, new WebUI checks
  (fuzzed markdown renderer, jsdom smoke test of every page) and linting;
  releases are drafts until signed and publish checksums + build provenance.
- Releases: every installer ships an SPDX 2.3 SBOM. It lists Chromium, each
  third-party component of the build, MoltBrowser's vendored llama.cpp and
  Rust crates, and every bundled helper file with its pin and SHA-256
  (`docs/SBOM.md`). New tooling builds apt and dnf/yum repositories that are
  signed offline with a separate archive key (`docs/LINUX_REPOSITORIES.md`).
  The `.deb` and tarball now install root-owned files, and the `.deb` uses
  xz, which Debian 11 can unpack.
- Releases: signed build provenance. Each platform build records what it
  was built from (commit, Chromium, patches, GN args, vendored crates,
  bundled models) and how (a builder label, never the hostname; toolchain
  versions; build times) as an in-toto / SLSA v1 statement covering its
  installers, SBOMs and checksums. The owner signs the statements offline
  with the release key, and publishing and CI refuse a release without
  them. Anyone can check one with `molt_provenance.py verify`
  (`docs/SIGNED_UPDATES.md`, "Build provenance").
- Releases: every release script and workflow uploads the installers
  under the names the in-app updater downloads
  (`MoltBrowser-macOS-arm64.dmg`, `MoltBrowser-Linux-x64.{deb,rpm,tar.gz}`),
  from one list CI checks against the updater; `release.sh` and
  `release-linux.sh` used versioned names it never finds. The macOS release
  workflow now builds like a local release: it bundles Tor, whisper and
  tesseract, adds the Metal library that on-device models need and signs
  the framework's GPU libraries. A helper that can't be bundled or signed
  stops the release instead of shipping without it. Linux builds in its
  own out dir, `out/MoltBrowser-linux`, so it no longer replaces the macOS
  build in a shared checkout.
- Full GPLv3 licence text, llama.cpp licence notice, Code of Conduct,
  issue/PR templates; unused code and Sparkle leftovers removed, including
  the never-wired `browser.ai.*` stub (whose permission check allowed every
  caller), the prompt router, personas, the old agent engine and the model
  manager.
- **Fuzzing** (`docs/FUZZING.md`): 34 libFuzzer targets cover MoltBrowser's
  own parsers and validators of untrusted input: page HTML and text, the
  built-in AI APIs' arguments, everything the sandboxed inference service
  sends back, model-file metadata, JSON Schemas (each grammar also checked
  in llama.cpp's own grammar engine), agent actions, imported workflows,
  PDFs and .docx files, canvas/audio noise and font names, Tor's control
  port and bridge lines, and signed release manifests. They check each
  parser's promises, not just "no crash", build as Chromium `fuzzer_test`
  targets and standalone with clang (`tools/fuzz/molt_fuzz.py`), and CI
  runs a fixed-seed smoke pass on every pull request. They found two bugs,
  both fixed: a control character inside an angle-bracket look-alike got
  it past the agents' untrusted-text sanitizer, and an imported workflow
  with an out-of-range timestamp hit undefined behaviour.
- **Compile check without a checkout** (`tools/compile_check/`): one
  command type-checks MoltBrowser's own C++ and the upstream files it
  changes (537 files, Blink included) against Chromium 152's real headers
  with Chromium's own clang and plugins, generating the mojom, protobuf,
  buildflag and other headers a build makes. Its first runs found compile
  errors in about 40 files that earlier checks against hand-written
  stand-ins had missed, all fixed; among them, WebGL2 `readPixels` into a
  buffer now farbles the pixels by reading them back, as 152 has no buffer
  mapping.
- **Build checks without a checkout** (`tools/chromium/gn_static_check.py`):
  reads Chromium's own build files at the pin with MoltBrowser's changes on
  top and applies `gn check`'s include rule and `gn gen`'s dependency rules
  for the macOS, Linux and Windows builds (also with the Vulkan switch and
  as a component build), then runs Chromium's `checkdeps` and Blink's
  non-Blink-usage audit. Every MoltBrowser header is now listed in its
  build target, the targets and include rules declare what they use, and
  the build-machine checklist starts with one ordered first-build list.
- **Test and flag checks before the first build** (`gn_static_check.py
  tests` and `flags`, in CI): every MoltBrowser test and fuzzer is built
  by a binary that runs it, the pages and files tests open are there and
  shipped with the test binary, and every MoltBrowser feature switch is a
  `chrome://flags` entry with the metadata Chromium's own flag tests
  require. Five fuzzers that no fuzzing build reached are now built, the
  `#molt-*` flags name an owner Chromium's flag tests accept, and the
  build-machine checklist has one ordered list of what the first build
  after round 43 should meet.
- **Compile check on every platform** (`tools/compile_check/`): it now
  type-checks every C, C++ and Objective-C++ file MoltBrowser adds or
  changes, and the changed headers no source includes, on each platform
  that builds it: Linux x64 and arm64, Windows x64 (clang-cl against the
  Windows SDK; MoltBrowser's own sources are compiled there too), macOS
  arm64 (Darwin's libc headers, stand-ins for the Apple frameworks), and
  Linux with the Vulkan switch `molt_llama_vulkan` on. A hook in another
  platform's `#if` branch is compiled for that platform, and Chromium's
  clang plugins run with each platform's arguments, their findings in
  MoltBrowser's code reported on their own. It also makes what it
  couldn't before: cxx bridge headers with the target's Rust cfgs,
  protobuf's well-known types, the proto_extras plugin's headers, V8's
  Torque and bytecode lists, grit headers for every `.grd` that has one,
  and mojom bindings parsed per target and platform. At 156, 1342 of 1383
  file-and-platform rows are checked against real headers, 36 partly on
  stand-ins and 5 not (Mac files that need Apple frameworks with no
  stand-in, and an iOS file). Code it flagged now builds the same way
  everywhere: the browser importer and the Firefox bookmark reader build
  their paths with `AppendASCII`, the automation scheduler and storage
  use the Windows time functions on Windows, the MoltNet budget, pool,
  storage and Background Fetch classes define their special members out
  of the class body, and pointer fields are `raw_ptr` or marked as
  exclusions, as the plugins ask.
- **Compile check: more on real headers, quicker re-runs**
  (`tools/compile_check/`): the storage service's sources are now checked
  (SQLite's amalgamation comes from Chromium's source tarball), the four
  Mac files it couldn't compile type-check on new IOSurface and
  AuthenticationServices stand-ins and a fuller AppKit, WebRTC's NEON
  branches are compiled for Linux arm64, configs a target names relative
  to its directory apply, and the HSTS and key-pin preload headers, the
  build date and LASTCHANGE are what the build makes (Chromium's preload
  generator, built for the host with BoringSSL; the pinned commit's
  position and time). A re-run compiles only the files whose preprocessed
  source, command or compiler changed, and picks up where an interrupted
  run stopped; generated files are made again only when their inputs or
  the GN args change; `clean` removes what no run reads; and each
  compile's peak memory is recorded; the report also counts Blink's
  plugin findings (`[blink-style]`). At 156, 1384 of 1437
  file-and-platform rows are checked against real headers, 40 partly on
  stand-ins (the Mac files, three WebUI pages' resource headers, V8's
  instance types), 12 have Blink plugin findings (`std::vector` data
  members in two MoltNet renderer files) and one is not checked: an iOS
  file no build file lists.
- Consistency hardening: the site tools' approvals, the agent's plan, the
  chat's proposals and form fills, and saved agent runs (their step labels
  and the secret checks that read them) share one list of the characters
  they show as U+FFFD (bidi controls, zero-width and invisible characters,
  line separators, variation selectors, tag characters), the planner's
  wider one, with one test table (`agents/hidden_chars.h`).

---

## 2026-07-12 — v0.2.5: Agent mode

MoltBrowser learns to *do* things, not just talk about them. The headline is
**Agent mode** — a built-in web-automation studio that lives in the side panel.

### Added — Agent mode

- **Record → review → run → schedule.** Click **Agent mode** and the right panel
  becomes a studio (it swaps with AI chat; your page stays on the left). Do a
  task on the page and every action is captured as a clear, editable step —
  "Click *Sale*", "Type … in the search field", "Scroll". Save it, run it on
  demand or with different values, or put it on a schedule.
- **See every run, step by step — with screenshots.** Each run keeps a per-step
  timeline with a screenshot of what the page looked like at each step, so it's
  obvious what happened and exactly which step something failed on.
- **Two run modes.** *Watch it run* opens a window so you can see each step
  happen live, or *run in background* keeps it minimized and out of your way.
- **Reliable replay.** Workflows find the right element by its on-screen label —
  not a brittle CSS path — so recordings survive page redesigns. Verified
  end-to-end on real multi-step shopping flows.
- **Recorded-target thumbnails.** Every recorded step shows a picture of exactly
  what you clicked, so a workflow is easy to review and edit later.
- Each saved workflow card shows the site's **favicon + hostname**, so it's
  obvious which website it's for.

### Changed

- **Opaque black-glass toolbar.** The toolbar is now a solid black-tinted glass
  finish with floating pill buttons (replacing the earlier translucent/vibrancy
  treatment). A single violet **AI mode** button (on-device AI) sits alongside
  **Agent mode**, and the currently-open one is lit by a subtle ring.
- **MoltNet VPN.** The privacy-routing control is relabelled *MoltNet VPN* and
  moved to a left-cluster glass popover that shows the exit-country flag.
- **Import** moved into the bookmarks UI (a two-tab Bookmarks | Import popover).
- **AI chat panel.** Copy/paste now works in the chat box; the attachment button
  extracts text from documents and images on-device and answers from them; chat
  opens on your last-used model; the close button moved inside the panel.

### Platforms

- **macOS (Apple Silicon)** ships v0.2.5, signed + notarized, bundling an
  on-device model. **Windows and Linux** binaries remain at v0.2.1 for now — the
  v0.2.5 source is already cross-platform and will get parity builds at the next
  cross-platform milestone.

---

## 2026-07-09 — v0.2.4: Liquid Glass, MoltNet Tor actually works, and a de-Googled toolbar

A design + fixes release on top of v0.2.3.

### Fixed

- **MoltNet (Tor) works again.** Every prior build shipped a `tor` binary that
  couldn't launch — the packager dropped its `libevent` dylib, so
  `tor` died at startup and privacy routing never started. Now bundled and
  verified end-to-end: choosing an exit country actually routes your traffic
  through a relay in that country (tested US / DE / NL).
- **Removed the Google "Ask" button.** Chromium's new AI-Mode omnibox
  entrypoint routed to Google's AI overview; it's disabled. MoltBrowser stays
  Google-free.

### Added / Changed

- **Liquid Glass UI.** The AI chat panel, full-page chat, and settings adopt a
  visionOS-style frosted-glass treatment — floating translucent panels with
  luminous edges over a soft ambient backdrop. Respects light/dark themes and
  reduced-motion.
- **Native glass toolbar** (macOS vibrancy) with floating pill buttons.
- **Exactly-centered address bar**, Safari-style, without hiding any toolbar
  button.
- **MoltNet toolbar control** now shows live connection status, an Enable
  toggle, and the exit-country list with flags + full names; a new **Import**
  toolbar button jumps straight to browser migration.
- The chat **model picker** leads with **"Connect a cloud model"** (OpenAI /
  Anthropic / Gemini, bring-your-own-key), above the local models.

---

## 2026-07-08 — v0.2.3: on-device models work again on macOS + BYO-key cloud models, a redesigned AI chat, and one-click browser import

The headline is a **fix**: on-device model loading works again on macOS.
v0.2.2 shipped without the compiled Metal shader library
(`default.metallib`), so llama.cpp fell back to JIT-compiling shaders under
the hardened runtime and every model failed to load. The release pipeline
now compiles and seals `default.metallib` into the app framework before
signing — and hard-fails if it can't — so this can't ship broken again.

On top of that fix, a large batch of work that had been landing on `main`.

### Added

- **Bring-your-own-key cloud models** — connect frontier models (OpenAI,
  Anthropic, Google Gemini, plus OpenRouter, xAI/Grok, DeepSeek, Groq,
  Mistral, Perplexity, and any OpenAI-compatible endpoint) with your own API
  key. Keys are validated, then encrypted on-device (OSCrypt —
  Keychain/DPAPI/libsecret) and never leave your machine except to the
  provider you chose. The chat model picker keeps local
  ("Local · Private 🔒") and cloud ("Cloud · via your key ☁️") models
  clearly separated so the privacy boundary stays visible; on-device models
  stay fully local and need no key.
- **One-click import from any browser** — bring bookmarks (with their folder
  structure preserved) and saved passwords over from Chrome, Edge, Brave,
  Opera, Vivaldi, Chromium, Safari, or Firefox in one click, read directly
  from the source profile — no manual HTML/CSV export.
- **Redesigned AI chat** — a Recents drawer with persistent conversations, a
  composer model picker, file attachments (PDF/DOCX/TXT/images with on-device
  text extraction), editable + resubmittable messages, live voice dictation,
  and three themes.
- **Toolbar exit-country control** — the MoltNet Tor exit-country selector
  moved to a native toolbar globe menu next to the address bar.

### Fixed

- **macOS on-device model loading** — the `default.metallib` regression above.
- Per-model GGUF chat templates — replies no longer leak `<|user|>`-style
  template markers on non-Zephyr models.
- Fresh-conversation context isolation — a new chat no longer bleeds prior
  browsing-memory or page content into unrelated prompts.

### Changed

- Settings de-Googled — removed upstream "You and Google"/Chrome-branded
  onboarding surfaces in favor of MoltBrowser-native settings.

---

## 2026-06-22 — v0.2.1: full feature parity across macOS, Linux, and Windows 🎉

All three desktop platforms were rebuilt and now ship the **same feature set**.
Windows reaches functional parity (Tor/MoltNet, OCR, and voice are no longer
stubbed) and gains a native installer, and a new MoltNet **Tor exit-country
selector** lands on all three. Assets on the
[v0.2.1 release](https://github.com/OneManNoCode/MoltBrowser/releases/tag/v0.2.1):
`MoltBrowser-macOS-arm64.dmg` (883 MB, signed + notarized + stapled),
`MoltBrowser-Linux-x64.{deb,rpm,tar.gz}` (141/194/195 MB), and
`MoltBrowser-Windows-x64.zip` (702 MB portable) +
`MoltBrowser-Windows-x64-Setup.exe` (672 MB NSIS installer).

### Added

- **MoltNet Tor exit-country selector (all platforms)** — pick an exit country
  from the AI side panel; the app writes `ExitNodes {cc}` + `StrictNodes 1` into
  the Tor `torrc` and reloads, routing traffic through an exit relay in that
  country. Onion-routed and privacy-preserving — handy for reaching
  geo-restricted content. Note this is Tor, not a classic VPN: it's slower, only
  countries that host exit relays are selectable, and some sites block Tor.
- **Windows functional parity** — Tor/MoltNet, OCR, and voice transcription now
  work on Windows (previously stubbed):
  - **Tor/MoltNet** — POSIX sockets ported to winsock
    (`WSAStartup`/`closesocket`); bundles the Tor Expert Bundle 15.0.15
    (`tor.exe` + geoip).
  - **OCR** — bundles Tesseract 5.4.0 (+ `eng`/`osd` traineddata).
  - **Voice transcription** — bundles whisper.cpp v1.9.1 + the `ggml-tiny.en`
    model.
  These three already worked on macOS and Linux; this release brings Windows up
  to the same level.
- **Native Windows installer** — `MoltBrowser-Windows-x64-Setup.exe` (NSIS),
  alongside the existing portable ZIP.

### Build / infrastructure

- **All three platforms rebuilt 2026-06-22** from a shared Chromium checkout.
- **Windows is built on a self-hosted GitHub Actions runner** (replacing the
  old Docker cross-compile path). depot_tools/gn/ninja run in native
  PowerShell; source + build live in a short root `C:\cr` to dodge Windows
  MAX_PATH; toolchain is VS 2022 Build Tools + the Windows SDK "Debugging
  Tools". Full play-by-play in `docs/BUILD_PROGRESS.md`.
- **~40 Windows-portability fixes** to molt_ai code that had been POSIX-only:
  `FilePath::value()` is `std::wstring` on Windows (→ `AsUTF8Unsafe()` /
  `FromUTF8Unsafe()`); `std::ofstream` → `base::WriteFile`/`AppendToFile`;
  POSIX sockets in tor/voice/ocr ported to winsock; llama.cpp exceptions via
  `/EHsc` on clang-cl; the fork's `base::ListValue`/`base::DictValue` names.
- **Packaging lessons** (full notes in `docs/BUILD_PROGRESS.md`): the Windows
  ZIP must use forward-slash entries (built with 7-Zip — `.NET ZipFile` writes
  backslashes and `Compress-Archive` is too slow); NSIS is fetched by extracting
  its 7-Zip SFX with `7zr` off a direct SourceForge mirror; on macOS the bundled
  tor/ocr/whisper binaries under `Contents/Resources/` are codesigned explicitly
  with the hardened runtime because `codesign --deep` skips `Resources/`.
- **Link fixes:** added the missing `ggml-backend-dl.cpp`; restored the
  `build_with_tflite_lib` model-service BUILD.gn blocks that had been wrongly
  removed.

### Notes

- Only the macOS DMG bundles an on-device model (TinyLlama) in the download;
  Linux and Windows download a model on first run.

---

## 2026-05-12 — AI-grouped history (`/history`)

Personal Vector Memory gets a face. `/history` in the side panel pulls
your recent reading from MemoryService and clusters it into topic
cards by title-keyword overlap. No LLM round-trip in the hot path; the
whole thing is sub-50ms in the WebUI JS.
([devblog](website/updates/devblog/2026-05-12-grouped-history.md))

### Added
- IPC `listMemoryDocs(limit)` returning `{docs:[{doc_id, url, title,
  visited_at_unix, word_count, host}]}` — a thin pass-through to
  `MemoryService::ListRecent`.
- `/history [limit]` slash command. Default 200, max 2000.
- Greedy Jaccard-overlap clusterer in the WebUI JS: tokenize titles,
  drop stop-words, join cluster if `|A ∩ B| / |A ∪ B| >= 0.20`,
  otherwise start new cluster. Label = top-2 most-frequent tokens.
- Cluster cards render as `<details>` elements; top-3 open by
  default, the rest collapsed.

---

## 2026-05-12 — Form filler agent (encrypted local profile, no cloud)

A form filler whose entire universe is one local file. `/profile` opens
an inline editor; `/fill` autofills the active page's form.
([devblog](website/updates/devblog/2026-05-12-form-filler.md))

### Added
- New module `chrome/browser/molt_ai/profile/` with `MoltProfileStore`
  reading/writing `~/.moltbrowser/profile.enc` (OSCrypt-encrypted JSON).
- Chat IPCs `getMoltProfile`, `saveMoltProfile`, `runFormFill`.
- Slash commands `/profile` (inline editor in the side panel,
  14 fields) and `/fill` (autofills the active tab from the saved
  profile).
- Heuristic field matcher (regex-based; substring search against
  `name | id | placeholder | autocomplete | aria-label | <label>`).
  Dispatches `input` and `change` events so SPA frameworks see the
  update. Never overwrites an existing user value.
- Each filled control gets `data-molt-filled="<key>"` so future
  visual-confirmation UI can paint a halo.

### Notes
- v1 is intentionally deterministic; no LLM round-trip in the fill
  path. v2 will route unmatched fields through the local LLM using
  the same selector-recovery prompt template the automation runner
  uses.
- We skip `type="password"`, `type="file"`, and disabled / readonly
  controls.
- Nothing syncs. By design.

---

## 2026-05-12 — PDF chat

The side-panel chat now reads PDFs. Same `__moltSetTabContext` contract
as every other tab, just routed through the accessibility tree.
([devblog](website/updates/devblog/2026-05-12-pdf-chat.md))

### Added
- When the active tab's MIME type is `application/pdf`, the side panel
  calls `WebContents::RequestAXTreeSnapshot` and flattens the resulting
  tree's `kName` attributes into the same 50 KB text payload used for
  regular pages. PDFium publishes glyph runs as AX leaf nodes, so the
  text fidelity is the same as Chromium's built-in find-in-PDF.
- Chat-side icon flips from "chain link" to "page glyph" with the
  label "Chatting with PDF: …" when the active context is a PDF.
- PDFs run entirely local — the file never leaves the machine.

### Changed
- `AiChatSidePanelWebView` grew one new dispatch arm and a
  `FlattenAxTreeText` helper. No behavioural change for non-PDF tabs.

---

## 2026-05-12 — Universal cookie killer, tab triage, page watchers, agent inbox

Four agent/UX features built on the side-panel + automation + memory
stacks. ([`bd52774`](https://github.com/OneManNoCode/MoltBrowser/commit/bd52774))

### Added
- **Universal cookie-modal killer** — Per-tab `WebContentsObserver`
  injects a 3-stage script that auto-clicks "reject all" on OneTrust,
  Cookiebot, TrustArc, Quantcast, Didomi, CookieYes, Osano, Sourcepoint,
  Usercentrics, Klaro, plus a text-based fallback that scans visible
  buttons for "reject all" / "decline all" / "only necessary".
- **Tab triage** — Chat slash command `/triage list | close-inactive |
  close-domain <host> | bookmark-inactive | pin-active`. Backed by two
  new WebUI IPCs (`listTabsInWindow`, `triageActOnTabs`) that
  enumerate and bulk-act on tabs in the side-panel's owning Browser.
- **Page watchers** — Chat slash command `/watch <url> <selector>
  [interval] [name]` builds an `INTERVAL`-triggered Script
  (`NAVIGATE → WAIT_FOR → EXTRACT → NOTIFY`) and saves it via
  `AutomationStorage`. The existing scheduler picks it up and fires an
  OS notification every N seconds with the current value.
- **Agent inbox** — Process-wide `AgentInboxRegistry` holds one row per
  in-flight background automation. A 3-second side-panel poller renders
  a live "Running agents" tray with a pulsing dot, script name, step
  counter, and status note. Hides when nothing's running.

---

## 2026-05-11 — Phase 3 follow-ups

Closed six Phase-2 gaps in one batch.
([`5d9702f`](https://github.com/OneManNoCode/MoltBrowser/commit/5d9702f))

### Added
- Page-content chunking at sentence boundaries with keyword-overlap
  ranking — beats blind head-truncation on long articles.
- Memory query pre-fetch before every LLM prompt, top-3 hits prepended
  to the system message so cross-page recall ("what was that REIT
  article I read last week") works.
- Hover, right-click, drag, wait, wait-for action types in the
  slash-command dispatcher.

---

## 2026-05-10 — Side panel grounded in the active tab

Phase 2: page-content grounding + LLM-emit-actions + new action verbs.
([`beafb03`](https://github.com/OneManNoCode/MoltBrowser/commit/beafb03),
 [`56538d5`](https://github.com/OneManNoCode/MoltBrowser/commit/56538d5),
 [`5db8470`](https://github.com/OneManNoCode/MoltBrowser/commit/5db8470))

### Added
- `TabStripModelObserver` in the side panel pushes the active tab's
  URL + title + 50 KB of innerText to the chat every time the user
  switches tabs.
- LLM can emit `[[ACTION verb:args]]` tokens; the side panel parses
  them and runs the same `runMoltAction` IPC the user gets via
  slash commands. The model now drives the page directly.
- New action verbs: `click`, `type`, `scroll`, `navigate`, `select`,
  `hover`, `right-click`, `drag`, `wait`, `wait-for`.

---

## 2026-05-08 — Personal Vector Memory

Encrypted on-device semantic index of every page you read, with
sub-millisecond cosine search.
([`1cfa58c`](https://github.com/OneManNoCode/MoltBrowser/commit/1cfa58c),
 [`3e2df81`](https://github.com/OneManNoCode/MoltBrowser/commit/3e2df81))

### Added
- `MemoryService` (profile-scoped `KeyedService`): hashing-trick
  embedder, contiguous flat index, SQLite storage encrypted at rest
  with `OSCrypt`. Sub-millisecond query latency on 10k pages.
- Privacy gate: excludes `chrome://`, `data:`, file-scheme, incognito,
  and a user-editable domain blocklist.
- UI at `molt://memory` for stats, recent docs, delete-by-domain, and
  clear-all.

---

## 2026-05-05 — Automation manager + audit observability

Day 6: run history, retry-from-failed-step, AI token accounting.
([`d3b3de6`](https://github.com/OneManNoCode/MoltBrowser/commit/d3b3de6))

### Added
- Per-script `RunRecord` ring buffer (last 50 runs) drives the manager
  UI's sparkline + activity timeline.
- "Retry from failed step" button picks up at the recorded
  `last_failed_step_index` instead of restarting the whole script.
- Cumulative AI token totals surface per-script "is this prompt
  getting too expensive" diagnostics.

---

## 2026-05-04 — Web automation engine v1

Days 3–5: schedule editor, manual create / import / export, trust UX.
([`11ef4be`](https://github.com/OneManNoCode/MoltBrowser/commit/11ef4be))

### Added
- Record / replay / schedule any web workflow.
- `~/.moltbrowser/automations/*.molt` JSON-on-disk script format.
- Cron and interval triggers with timezone support, missed-run
  catch-up on browser launch.
- Trust levels (`CASUAL` / `APPROVED` / `TRUSTED` / `ADMIN`) with
  per-action approval gates.

---

[unreleased]: https://github.com/OneManNoCode/MoltBrowser/compare/v0.3.0...HEAD
