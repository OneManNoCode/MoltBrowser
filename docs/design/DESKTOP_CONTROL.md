# Desktop control: the whole computer by voice, and by looking

Status: design, Phase 1 in progress (December 2026).
Builds on [TOUCHLESS_BROWSING.md](TOUCHLESS_BROWSING.md) (the voice loop),
[AGENT_ACTIONS.md](AGENT_ACTIONS.md) (the agent) and
[SANDBOXED_INFERENCE.md](SANDBOXED_INFERENCE.md) (the on-device model).

## 1. Why

Voice mode runs the browser without hands. But people's work also lives in
Mail, Notes, Finder, Slack, Excel and the system's own settings. In
December 2026 OpenAI shipped Skydive: an agent in the ChatGPT desktop app
that watches a live video of the whole screen and works any app.

- It streams the screen to OpenAI's servers.
- It needs a paid plan ($100 or $200 a month, with weekly hour limits).
- It is driven mainly by typing, with voice on the side.

MoltBrowser's answer keeps what makes it different. Nothing it sees or
hears leaves the device, it costs nothing to use, and it is voice-first:
every action can be done by voice alone. Looking at the screen is an
optional, faster way to point.

The browser stays the strongest place to act. Desktop control extends the
same voice loop, the same words and the same safety rules to the app in
front.

## 2. What "done" looks like

- With another app in front, the words that work on a web page work there
  too: "click Send", "show numbers", "click 7", "type I'll be late",
  "scroll down", "read this", "what's on my screen".
- New words for apps: "switch to Notes", "open the Calculator app", "go back
  to the browser".
- Pointing without a mouse:
  - by name ("click Reply");
  - by number ("show numbers", then "click 12");
  - by grid ("mouse grid", "5", "2", "click"), for things that have no
    name, such as a spot on a map or a drawing canvas;
  - by looking ("look and say", §5).
- Tasks across apps, planned by the agent: "copy the total from this page
  into my budget spreadsheet", "attach the newest PDF in Downloads to a
  reply to Ana". Each risky step needs a "yes".
- macOS first, then Windows. Linux later (AT-SPI).

### Can voice do every action?

Nearly every one, without a camera:

- **Things with a name** (buttons, menu items, fields, checkboxes, tabs,
  list rows) come from the accessibility tree every app exposes for screen
  readers. They are pressed by name or number.
- **Things with no name** (a point in a photo, a canvas, a map, a game) are
  reached with the grid. The screen is split into nine numbered squares,
  then the chosen square into nine, and so on, until the point is exact.
  Then "click", "double-click", "right-click" or "drag from here … to here".
- **Keys:** "press command S", "press escape", "press down arrow 3 times".
- **Text:** dictation with "type …", "new line", "delete the last word",
  "select all", "copy", "paste".

What voice can't do well is continuous motion: painting, fine dragging,
games. That is where looking (or the user's own hands) helps.

## 3. Principles

1. **One voice, one set of words.** The same commands act on whatever is in
   front. The user never switches modes.
2. **Accessibility tree first, pixels last.** The tree gives names, roles
   and exact positions, cheaply and locally. It is also how the agent
   already reads web pages. Screenshots go to the on-device vision model
   only for what the tree doesn't describe (Phase 3).
3. **Off by default, turned on with a click.** It needs the operating
   system's Accessibility permission (and, for looking, the camera). Voice
   can never turn it on.
4. **Never leaves the device.** No frames, audio, screen text or actions
   are sent anywhere.
5. **Every app's text is untrusted.** A button name, a window title, a
   document or an email can carry instructions. It is data, never a
   command (§6).
6. **Ask before acting where a mistake costs.** Send, delete, pay, buy,
   quit or anything that can't be undone gets a spoken "yes".

## 4. How it works

### 4.1 Routing by the app in front

The voice loop runs in the browser and keeps listening while another app is
in front. When a command is heard, the voice controller asks the desktop
backend which app is frontmost:

- **MoltBrowser in front:** as today.
- **Another app in front, desktop control on:** commands that make sense
  for an app go to the desktop controller (`molt_ai/desktop/`): choosing
  (kChoose), numbers, dictation, scrolling, reading. Browser-only commands
  ("new tab", "go back") say that they work in the browser and offer
  "switch to the browser".
- **Desktop control off:** the browser says once how to turn it on, in
  settings.

### 4.2 Reading an app

The backend reads the frontmost app's focused window as a tree of
elements:

- role and subrole, name (title, description or label), value, whether it
  is enabled, focused or a secure (password) field;
- its frame in screen coordinates;
- the actions it supports (press, show menu, increment, decrement…).

**Bounds:** at most 4,000 elements and 40 levels deep, within a time
budget. Each call to another app has a 0.25 s timeout, so a frozen app
can't freeze the browser. All of this runs off the UI thread.

**Platforms:**

- **macOS:** the Accessibility API (`AXUIElement`), which needs the
  Accessibility permission (System Settings → Privacy & Security →
  Accessibility).
- **Windows:** UI Automation (Phase 4).

### 4.3 Matching what was said

The element name heard in "click Reply to all" is matched the way the
page's names are: normalised words, exact over prefix over contained, with
the phonetic key for near-misses. Two close matches are read back as a
numbered choice, as on pages.

### 4.4 Acting

- **Press:** the element's own press action. Only if it has none, a mouse
  click at its centre.
- **Typing:** into the focused element. First its value is set (fast, and
  exact for text fields), else the text is typed as keyboard events. Never
  into a secure field.
- **Scrolling:** wheel events over the window.
- **Apps:** switching activates a running app. Opening one launches it from
  the system's Applications folders, by its name as the system shows it.

### 4.5 Numbers and the grid on screen

A transparent overlay window sits above every app. It takes no clicks,
can't be focused and is invisible to assistive technology. It draws the
same yellow badges as on web pages, placed by `voice_overlay_layout.h`.
The grid is drawn the same way.

## 5. Looking: "look and say", and blinks

### 5.1 How precise a laptop camera is

The built-in camera can track the head well and the eyes roughly:

- **Eyes (iris):** a few degrees of error. At laptop distance that is the
  size of a large button or a toolbar, not a word or a small icon. It
  drifts as the head moves and the light changes, and needs a short
  calibration (look at five dots).
- **Head:** steadier, but slower to aim. macOS's own Head Pointer
  (Accessibility → Pointer Control) uses it.

So the eyes alone can't move a cursor precisely. Dedicated eye trackers do
better (Windows' Eye Control needs one); a webcam doesn't.

### 5.2 Look and say

Looking and talking together are precise, because each covers the other's
weakness:

1. The cursor (or a soft highlight) follows the user's gaze, smoothed.
2. The user says what to do: "click", "open this", "type here", "select
   this", "what is this?".
3. The browser picks the actionable element nearest the gaze point from the
   accessibility tree: the target snaps, like a magnet. When two are about
   equally near, they get numbers ("one or two?").

"Move the cursor here" and "click here" work the same way, at the gaze
point. "A bit left", "up", "more" nudge it.

### 5.3 Blinks

A double blink (two full blinks of both eyes within 0.7 s) can be "click"
while the gaze rests on a target. It is off by default even when looking is
on, for three reasons:

- Natural blinks come in pairs about once a minute, so false clicks happen.
- Blinking moves the gaze estimate.
- It is tiring as the only way to click.

**Safeguards:**

- The double blink acts only after the gaze has rested on the same target
  for 0.4 s.
- The target is highlighted before it acts.
- A double blink never confirms a risky action: those always need a spoken
  "yes".

A long blink (eyes closed for 1 s) can pause looking.

### 5.4 How it is built (Phase 3)

- **Camera:** opened by the browser process through Chromium's video
  capture service. Frames stay in memory and are dropped once read; none
  are stored, recorded or sent.
- **Reading the face:**
  - macOS: the system's Vision framework (face landmarks, pupils, eye
    openness). It runs on device and needs no model download.
  - Windows and Linux: an open-source face landmark model in the sandboxed
    inference service. MediaPipe's face landmarker (Apache 2.0), via
    Chromium's TFLite.
- **Gaze:** a small per-user calibration maps eye and head position to the
  screen, smoothed with a filter that is steady when still and fast when
  moving.
- **The camera light shows** while looking is on. Looking turns off with
  "stop looking" and whenever the screen locks.

## 6. Safety

An agent that can press anything on the computer is a much bigger target
than one confined to web pages. It keeps the browser's rules and adds
more.

- **Apps it never acts in:**
  - the system's security and login prompts (`SecurityAgent`,
    `coreautha`, `loginwindow`, the screen saver);
  - Keychain Access and the Passwords app;
  - password managers (1Password, Bitwarden, LastPass, Dashlane, KeePassXC
    and others by bundle id);
  - System Settings' Privacy & Security, its users and its passwords;
  - Terminal, iTerm and other shells. A typed command is code: Phase 1
    reads them but never types or presses there.
  
  Reading such a window is also refused, apart from its title.
- **Fields it never types in:** secure text fields (`AXSecureTextField`),
  and fields named like passwords, codes, card numbers or PINs. These use
  the same checks as the agent's credential-field detection.
- **Confirmation:**
  - Pressing something whose name means sending, deleting, paying, buying,
    transferring, publishing, quitting, emptying the trash or erasing
    (English and Spanish words) needs a spoken "yes" first.
  - The same applies to any press in a dialog that says it can't be undone.
  - The same goes for a grid click on such a thing or in such a dialog
    (a label's text counts as its name), for a grid click on something
    the app can't say in time, and for Return or Space pressed there.
  - Keys that quit, close, delete or send also need a "yes" (Phase 2):
    Delete outside a text field, Return in a text field however it is
    said (it sends the message or the form; option Return, a line break,
    doesn't ask), Return where the window read stopped before it found
    the focus (it may be such a field), and Return or Space while a menu
    may be open (after a right click, a menu or pop-up button pressed or
    clicked, or one focused and opened with Space or an arrow; its items
    aren't in the window read).
  - After a "yes" the window is read again: another app in front, a moved
    window, a moved focus (for keys) or something else under the point
    (for a grid click) presses nothing.
- **Keys never pressed:** the system's own (Force Quit, lock the screen,
  log out), in any app. In a shell, only keys that move.
- **Untrusted text:**
  - What the browser reads from an app goes to the on-device model inside
    the untrusted fence, apart from the user's request.
  - A name read from an app is spoken as page text, never as the browser's
    own words.
- **Never on its own.** Phase 1 acts only on a command the user just said.
  The agent's tasks across apps (Phase 2) show each step, keep to the apps
  the task named, and stop at any app above.
- **The browser itself:** desktop control never presses MoltBrowser's own
  windows through the desktop path. Its own dialogs keep the voice gesture
  (TOUCHLESS_BROWSING.md §7.3).
- **Permission scope:** the OS permission belongs to MoltBrowser.
  - Phase 1 calls the Accessibility API from the browser process, behind
    the setting, and only in response to the user's voice.
  - A separate helper holding the permission, so that a compromised
    renderer or browser bug can't reach it, is considered for Phase 2 (§9).
  - The renderer never gets it.

## 7. Privacy

- Screen text, element trees, camera frames and audio stay in memory on
  the device. Nothing is logged beyond what the voice test log already
  keeps when the user turns it on (never other apps' text).
- Not in MoltNet windows. Desktop control is off while a MoltNet window is
  in front.

## 8. Phases

- **Phase 1 (macOS, this round): voice in the app in front.**
  - The setting.
  - The Accessibility permission flow.
  - Reading the frontmost window.
  - "click <name>", "show numbers" and "click <number>".
  - "type …", "scroll", "read this" and "what's on my screen" (in Phase 1
    the app, the window and what it holds; the on-device model's summary
    of the window's text, fenced, follows).
  - "switch to <app>", "open the <app> app", "go back to the browser".
  - The safety rules of §6.

  Built (`chrome/browser/molt_ai/desktop/`): the rules in
  `desktop_logic.*` and `desktop_tree.*` (std-only, unit tested and
  fuzzed by `molt_desktop_tree_fuzzer`), the backend interface and its
  macOS implementation (`desktop_backend*.{h,cc,mm}`), the commands in
  `desktop_voice.*` (routed from `VoiceController::PlanAndRunUtterance`),
  the numbers window (`ui/views/molt_ai/desktop/`), the setting
  ("Control other apps by voice", `voice_control_other_apps`, changed only
  by a click), and the grammar (`kSwitchApp`, `kOpenApp`; the rest reuses
  the page commands' words).
- **Phase 2: tasks across apps.**
  - The agent plans across the browser and apps (copy from a page into a
    spreadsheet; attach a file).
  - Keys ("press command S").
  - The mouse grid.
  - Clipboard commands.
  - A floating caption bar over every app.

  Built (keys, editing, the grid and the caption):
  - **Keys:** `voice/spoken_keys.*` reads what follows "press" as one key
    press ("press command S", "press down arrow 3 times", "pulsa comando
    S"; `kPressKeys`, std-only). A letter must be a plain ASCII letter as
    said, so "comando ñ" is no command N. Delete, Forward Delete, Home and
    End alone are things on screen ("press delete" presses the Delete
    button, asking first), keys when said as keys, with a modifier or a
    count ("press the delete key"). So is option alone, said "option" or
    "opción", with a letter or a digit, when the choice grammar reads the
    words as a thing: "press option 2" and "pulsa la opción 2" press a
    quiz's Option 2, "press alt 2" and "press the option 2 key" are keys,
    and so are "press option a", "press option one" and "pulsa la opción
    o", whose last word the choice grammar drops (an article, a
    conjunction, "one"). `desktop/desktop_keys.*` decides what is pressed:
    - never the system's own chords (Force Quit, lock the screen, log out);
    - in a read-only app only the arrows, Page Up/Down, Home and End;
    - nothing in a blocked app;
    - a spoken "yes" first for quit, close, delete and send chords, and
      for command D ("Don't Save" in a save sheet on older macOS).
  - **Editing in the app in front:** select all, copy, cut, paste, undo,
    delete the last word, clear, new line and submit press macOS keys
    (`KeysForEditCommand()`). "Undo" is command Z there, never the
    browser's undo. "New line" is option return, a line break where plain
    return would send a message (Messages, Mail) or submit a form. With another app in front, the dictation words
    ("send", "done", "clear", a misheard "type") are the app's only while
    its last reading found a text field focused, and neither numbers nor
    the grid show; each is checked again in the window read when it runs.
    Safety:
    - deleting ("clear", "delete the last word") and "new line" only with
      a text field focused in the app, never command A then delete in a
      list of mail; clearing a multi-line field (a document, a message
      body) asks first;
    - the Delete key outside a text field asks first;
    - Return in a text field asks first however it is said ("submit",
      "tap enter", "press return twice", "pulsa intro"), apart from
      option return ("new line"); so does Return where the read stopped
      (too many elements, too deep, or out of time) before it found the
      focus, which may be a chat's message field past a long list;
    - a misheard "type" types only into a text field;
    - nothing typed or pasted into a password or code field, nor copied
      out of one (the backend checks the focus again for command C, X, V);
    - Return or Space asks first in a window that says it can't be undone,
      with a risky button focused, with a risky button in a sheet or a
      dialog (Return presses its default button, which isn't read), or
      while a menu may be open: after a right click, after a menu or
      pop-up button was pressed or clicked (by name or on the grid), or
      after Space or an up or down arrow was sent to a focused one (Full
      Keyboard Access, a web page's list box reached with Tab), until
      Return, Space or Escape is sent or another app comes to the front;
      Space said more than once on a focused menu or pop-up button asks
      too (the second chooses in the menu the first opened);
    - after a "yes" to keys the window is read again, and they go to that
      reading: another app in front or a moved window presses nothing,
      and nor does a moved focus when what the keys do depends on it
      (Return, Space, a delete key, a character: "clear" asked about in a
      message body, then the message list clicked by hand, deletes
      nothing); a field that has become a password field is refused;
    - keys go only to the window read: another window of the app in front
      since makes them stale.
  - **The same edit commands and the safe keys on web pages**
    (`voice/voice_browser_actions.*`): the tab's own edit commands, and
    Escape, Tab, the arrows, Page Up/Down, Home, End, Space and Delete.
    Delete and Forward Delete outside a text field ask first (they delete
    what the page has selected, a web mail's message). A thing on the
    page may be named like a key or an edit command:
    - a key's bare name said with the verb alone ("press up", "tap
      enter", "pulsa arriba") presses the one thing named just that, when
      there is one and no text field has the focus; "the up key", "up
      arrow" and "up twice" are keys;
    - "select all", "copy" and "show grid" press a thing so named only
      while no text field has the focus ("show grid" also a control named
      with "grid" as a word of its own, such as "Grid view"; never a
      headline link about a power grid).
  - **The mouse grid** (`desktop/desktop_grid.*`, std-only, unit tested
    and fuzzed by `molt_desktop_tree_fuzzer`), drawn by the numbers window:
    - "show the grid" splits the front window into nine numbered squares;
    - a number narrows to that square;
    - "go back" widens it, and from the whole window hides it;
    - "click", "double click" or "right click" acts at the centre.
    Before a click, `ElementAt()` reads what the click would press: the
    element the app has at the point and up to six of its parents, so
    the control around a label or an icon, named by its label when it has
    no name of its own (`PressedElement()`). Web content WebKit draws in
    another process (a Safari page, a Mail message) counts when its
    parents lead into the window read. What the app can't say within a
    reading's budget, or can't tie to that window, is unknown
    (`UnknownElement()`). `RuleForPoint()` then applies the same rules as
    a press: refused outside the window and in blocked or read-only apps;
    a "yes" first for a risky element (by its name, or by its text for a
    label: a Send button's text in Slack or Chrome is static text with no
    name), for an unknown one ("Should I click there in Mail?"), or
    anywhere in a window that can't be undone; a right click never asks.
    After a "yes", the window is read again and the element under the
    point found again: a moved window or anything else there (another
    element, or a label with other text) clicks nothing. Then `ClickAt()`
    clicks, but only if what the app has at the point is in the window
    read and that window (or a sheet in it) is on top there, not another
    window of the app. A click on a menu or pop-up button, or on an
    unknown element (a web page's list box may be one), notes that a menu
    may be open, as a right click does. A window that moved, or another
    app in front, hides the grid.
  - **The floating caption** (`desktop/desktop_caption_ui.h`,
    `ui/views/molt_ai/desktop/desktop_caption_views.*`): voice mode's
    caption at the bottom of the screen of the app in front, while another
    app is in front.
  - **The backends:** `PressKeys()`, `ElementAt()` and `ClickAt()` on macOS
    (`desktop_backend_mac.mm`) and in the fake. Letters follow the keyboard
    layout, so command A is never command Q on AZERTY. All of it goes
    through `desktop_voice.*`.

  Still to do in Phase 2:
  - Tasks across apps, planned by the agent (copy from a page into a
    spreadsheet; attach a file), each step shown and kept to the apps the
    task named.
  - Dragging: "drag from here … to here", with two points of the grid.
  - Reading the clipboard: "what did I copy", and the clipboard as a
    task's input.
  - The helper process that would hold the permission (§9, decision 2).

  Known limits:
  - "New line" is option return. Web and Electron chat apps (Slack,
    Discord) take shift return for a line break; there option return may
    do nothing.
  - Neither the grid nor the floating caption shows over a full-screen
    app's Space.
  - Copy and select all are refused in read-only apps (shells), where they
    would be safe.
  - A label's text is judged at any length: a grid click on body text
    that mentions sending or deleting asks first.
  - A menu stays noted until Return, Space or Escape is sent, so after a
    click that closed it the next Return or Space still asks once.
  - With the browser in front at the "yes" to keys or a grid click,
    nothing is pressed, but the answer is that the app's window can't be
    read, not that another app came to the front.
  - "Press option 2" with an app in front means a thing named Option 2,
    never the character option 2 types: for that, "press alt 2". "Press
    option a" (or "option one", "la opción o") is the keys: a quiz's
    Option A is chosen by number ("show numbers").
  - When the read stopped before the focus both at the question and at
    the "yes", a move of the focus between them isn't seen: Return is
    pressed after the "yes". Refusing it would leave no way to send a
    chat's message in a window too big to read whole.
- **Phase 3: looking.**
  - Calibration, look and say, magnet targets, nudges.
  - Optional double blink.
  - The vision model for what the tree doesn't name.
- **Phase 4: Windows.** UI Automation, Windows' Voice Access as a
  reference, and the same overlay.

## 9. Decisions for the owner

1. **Name:** this makes MoltBrowser a voice-controlled assistant for the
   whole computer, with the browser at its centre (the "touchless" name
   question).
2. **A separate helper process for desktop control** (Phase 2): stronger
   isolation, at the cost of the user granting the permission to a second
   app in System Settings.
3. **Whether blinks may click at all** (§5.3), even off by default.

## 10. Testing

- **Unit tests (std-only):** reading and filtering trees, matching names,
  numbering, the safety rules, and the confirmation words in both
  languages.
- **A fake desktop backend** for browser tests: a scripted app tree, so the
  voice loop's routing, confirmations and readbacks run in
  `browser_tests` on every build.
- **The Mac backend:** compiled and launch-checked by the Mac release test.
  Its real behaviour (TextEdit, Notes, Finder, Calculator) is checked by
  hand on the build machine (docs/BUILD_MACHINE_CHECKLIST.md).
- **Fuzzing:** a fuzzer over hostile element trees (names, values, depths,
  bounds), as for pages.

## 11. Risks

- **Apps with poor accessibility trees** (some Electron and game UIs). The
  grid, and later the vision model, cover them.
- **AX calls are slow on huge windows** (a spreadsheet with thousands of
  cells). Bounded by the element cap, the timeouts and visible-area
  filtering.
- **The permission prompt is scary.** The settings page explains exactly
  what is read and done, before the system's prompt.
- **Mistaken presses.** Confirmation for risky names, undo where the app
  supports it, and numbers when unsure.
