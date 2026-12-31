// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_browser_actions.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/molt_ai/automation/automation_notification.h"
#include "chrome/browser/molt_ai/memory/memory_service.h"
#include "chrome/browser/molt_ai/memory/memory_service_factory.h"
#include "chrome/browser/molt_ai/memory/memory_types.h"
#include "chrome/browser/molt_ai/security/activation_guard.h"
#include "chrome/browser/molt_ai/security/activation_policy.h"
#include "chrome/browser/molt_ai/security/agent_safety.h"
#include "chrome/browser/molt_ai/tor/molt_net_profile_id.h"
#include "chrome/browser/molt_ai/tor/molt_net_window.h"
#include "chrome/browser/molt_ai/voice/ai_questions.h"
#include "chrome/browser/molt_ai/voice/browser_ui_map.h"
#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/spoken_answers.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/voice_ai_answers.h"
#include "chrome/browser/molt_ai/voice/voice_browser_logic.h"
#include "chrome/browser/molt_ai/voice/voice_browser_ui.h"
#include "chrome/browser/molt_ai/voice/voice_controller.h"
#include "chrome/browser/molt_ai/voice/voice_learning.h"
#include "chrome/browser/molt_ai/voice/voice_page_controller.h"
#include "chrome/browser/molt_ai/voice/voice_speech_text.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/webui_url_constants.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/download/public/common/download_item.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/translate_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/isolated_world_ids.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/base/base_window.h"
#include "ui/base/models/tree_node_iterator.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "url/gurl.h"

namespace molt_ai {
namespace voice {

namespace {

// Titles and names said, in code points.
constexpr size_t kMaxTitleChars = 160;
// Bookmarks looked at, at most, and history entries asked for.
constexpr size_t kMaxBookmarksScanned = 5000;
constexpr int kMaxHistoryEntries = 50;
// Pages the AI memory is asked for (one hit per page, best first).
constexpr int kMaxMemoryPages = 5;
// A menu's items are read once it has opened (a submenu opens from the
// press that asked for it).
constexpr base::TimeDelta kMenuSettle = base::Milliseconds(150);
// How long the list waits for the app menu "open the menu" asked for. It
// opens in a moment on a quiet machine; on a busy one (the browser tests'
// CI runner) it took more than 3 s, and the toolbar was read instead.
constexpr base::TimeDelta kMenuOpenTimeout = base::Seconds(8);
// How recent the closed tab's entry is, to be the one voice mode closed.
constexpr base::TimeDelta kJustClosed = base::Seconds(3);

// MoltBrowser's AI settings page, and its sections.
constexpr char kAISettingsURL[] = "chrome://molt-ai-settings/";
constexpr char kVoiceSettingsURL[] = "chrome://molt-ai-settings/?section=voice";
constexpr char kMoltNetSettingsURL[] =
    "chrome://molt-ai-settings/?section=moltnet";

std::string Title(std::u16string_view title) {
  return SpeechSafeText(base::UTF16ToUTF8(title), kMaxTitleChars);
}

std::string HostOf(const GURL& url) {
  std::string host(url.host());
  if (host.starts_with("www.")) {
    host.erase(0, 4);
  }
  return SpeechSafeText(host, kMaxTitleChars);
}

// The script's result, as the page's (an isolated world's value, but of
// the page's element): every number clamped.
MediaState MediaStateFrom(const base::Value& result) {
  MediaState state;
  const base::DictValue* dict = result.GetIfDict();
  if (!dict) {
    return state;
  }
  state.found = dict->FindBool("found").value_or(false);
  state.rate = ClampPlaybackRate(dict->FindInt("rate").value_or(
      static_cast<int>(dict->FindDouble("rate").value_or(100))));
  state.volume = std::clamp(dict->FindInt("volume").value_or(static_cast<int>(
                                dict->FindDouble("volume").value_or(100))),
                            0, 100);
  state.muted = dict->FindBool("muted").value_or(false);
  state.caption_tracks =
      std::clamp(dict->FindInt("tracks").value_or(0), 0, 1000);
  state.captions_showing = dict->FindBool("showing").value_or(false);
  return state;
}

// The tab's translate manager: on the device (MoltTranslateDriver), never a
// web service.
translate::TranslateManager* TranslateManagerOf(
    content::WebContents* contents) {
  ChromeTranslateClient* client =
      contents ? ChromeTranslateClient::FromWebContents(contents) : nullptr;
  return client ? client->GetTranslateManager() : nullptr;
}

// The profile's AI memory while it records and may be searched: opt-in,
// not paused, never an off-the-record profile's.
memory::MemoryService* SearchableMemory(Profile* profile) {
  if (!profile || profile->IsOffTheRecord() || tor::IsMoltNetProfile(profile)) {
    return nullptr;
  }
  memory::MemoryService* service =
      memory::MemoryServiceFactory::GetForProfile(profile);
  return service && service->IsEnabled() && !service->IsPaused() ? service
                                                                 : nullptr;
}

bool IsVoiceWindow(BrowserWindowInterface* window) {
  return window && window->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         window->GetProfile() && !tor::IsMoltNetProfile(window->GetProfile());
}

VoiceBrowserActions::WindowListening& Listening() {
  static base::NoDestructor<VoiceBrowserActions::WindowListening> listening;
  return *listening;
}

}  // namespace

VoiceBrowserActions::WindowListening::WindowListening() = default;
VoiceBrowserActions::WindowListening::~WindowListening() = default;
VoiceBrowserActions::WindowListening::WindowListening(const WindowListening&) =
    default;
VoiceBrowserActions::WindowListening&
VoiceBrowserActions::WindowListening::operator=(const WindowListening&) =
    default;

// static
void VoiceBrowserActions::SetWindowListening(WindowListening listening) {
  Listening() = std::move(listening);
}

// A question answered from the web, under way (WebAnswer()).
struct VoiceBrowserActions::WebAnswerRun {
  int run = 0;
  std::string question;
  base::WeakPtr<content::WebContents> results;
  base::TimeTicks until;
  std::vector<WebSource> sources;
  // One per source: its background tab, whether its text is asked for and
  // back, and the text.
  std::vector<base::WeakPtr<content::WebContents>> tabs;
  std::vector<bool> asked;
  std::vector<bool> read;
  std::vector<std::string> texts;
  bool answered = false;
};

VoiceBrowserActions::VoiceBrowserActions(BrowserWindowInterface* browser,
                                         Delegate* delegate)
    : browser_(browser),
      delegate_(delegate),
      ai_answers_(std::make_unique<VoiceAiAnswers>()) {
  // Always listening, as settings say.
  if (Listening().read_always_listening) {
    Listening().read_always_listening.Run(base::BindOnce(
        [](base::WeakPtr<VoiceBrowserActions> self, bool on) {
          if (self) {
            self->always_listening_ = on;
          }
        },
        weak_factory_.GetWeakPtr()));
  }
}

// A web answer under way is dropped; its background tabs close with the
// window (the tab strip may be going away already).
VoiceBrowserActions::~VoiceBrowserActions() = default;

Profile* VoiceBrowserActions::GetProfile() {
  return browser_ ? browser_->GetProfile() : nullptr;
}

bool VoiceBrowserActions::busy() const {
  return pending_run_ != 0;
}

void VoiceBrowserActions::Cancel() {
  EndWebAnswer();
  pending_run_ = 0;
  run_weak_factory_.InvalidateWeakPtrs();
  history_tracker_.TryCancelAll();
  ai_answers_->Cancel();
}

void VoiceBrowserActions::Finish(int run) {
  if (run != pending_run_) {
    return;
  }
  pending_run_ = 0;
  delegate_->BrowserActionDone(run);
}

void VoiceBrowserActions::Deliver(int run,
                                  VoiceStep step,
                                  std::vector<BrowserItem> items) {
  if (run != pending_run_) {
    return;
  }
  pending_run_ = 0;
  delegate_->BrowserItemsReady(run, step, std::move(items));
}

VoiceBrowserActions::Result VoiceBrowserActions::Run(const VoiceStep& step,
                                                     int run) {
  Result result;
  if (!browser_ || !GetProfile() || tor::IsMoltNetProfile(GetProfile())) {
    result.outcome = Outcome::kFailed;
    result.failure = StepFailure::kNotActive;
    return result;
  }
  switch (step.browser_action) {
    case BrowserAction::kNone:
      return result;
    case BrowserAction::kSetPlaybackRate:
    case BrowserAction::kSetVolumeLevel:
    case BrowserAction::kMediaCaptions:
      return RunMedia(step, run);
    case BrowserAction::kAddBookmark:
      return Bookmark(step, /*add=*/true);
    case BrowserAction::kRemoveBookmark:
      return Bookmark(step, /*add=*/false);
    case BrowserAction::kListBookmarks:
      pending_run_ = run;
      ListBookmarks(step, run);
      result.outcome = Outcome::kPending;
      return result;
    case BrowserAction::kListHistory:
      pending_run_ = run;
      ListHistory(step, run);
      result.outcome = Outcome::kPending;
      return result;
    case BrowserAction::kListDownloads:
      pending_run_ = run;
      ListDownloads(step, run);
      result.outcome = Outcome::kPending;
      return result;
    case BrowserAction::kListBrowserUi:
      pending_run_ = run;
      ListBrowserUi(step, run);
      result.outcome = Outcome::kPending;
      return result;
    case BrowserAction::kOpenUrl:
      return OpenUrl(step);
    case BrowserAction::kOpenDownload:
      return OpenDownload(step);
    case BrowserAction::kPressBrowserUi:
      return PressBrowserUi(step, run);
    case BrowserAction::kReopenTab:
      return ReopenTab(step);
    case BrowserAction::kOpenSettings:
      return OpenSettings(step);
    case BrowserAction::kSetAlwaysListening:
      SetAlwaysListening(step.flag);
      return result;
    case BrowserAction::kNewWindow:
      return NewWindow(step);
    case BrowserAction::kCloseWindow:
      return CloseWindow();
    case BrowserAction::kSwitchWindow:
      return SwitchWindow();
    case BrowserAction::kAskAI:
      return AskAI(step, run);
    case BrowserAction::kOpenAIChat:
      if (SidePanelUI* side_panel = SidePanelUI::From(browser_)) {
        side_panel->Show(SidePanelEntryId::kMoltAiChat,
                         SidePanelOpenTrigger::kAppMenu);
        return result;
      }
      result.outcome = Outcome::kFailed;
      return result;
    case BrowserAction::kOpenMenu:
      if (!ShowAppMenu()) {
        result.outcome = Outcome::kFailed;
        return result;
      }
      menu_requested_until_ = base::TimeTicks::Now() + kMenuOpenTimeout;
      return result;
    case BrowserAction::kCloseMenu:
      if (VoiceBrowserUi* ui = VoiceBrowserUi::Get()) {
        ui->CloseMenu(browser_);
      }
      return result;
    case BrowserAction::kTranslatePage:
      return TranslatePage(step);
    case BrowserAction::kShowOriginal:
      return ShowOriginal();
    case BrowserAction::kGroupTabs:
      return GroupTabs(step.flag);
    case BrowserAction::kRewriteText:
      return RewriteText(step, run);
    case BrowserAction::kCompareTabs:
      return CompareTabs(step, run);
    case BrowserAction::kBackgroundTask:
      return StartBackgroundTask(step);
    case BrowserAction::kStopBackgroundTask:
      return StopBackgroundTask();
    case BrowserAction::kShowBackgroundTask:
      return ShowBackgroundTask();
    case BrowserAction::kAnswerBackgroundTask:
      return AnswerBackgroundTask(step.flag);
    case BrowserAction::kOpenMail:
      return Mail(step, run, /*read=*/false);
    case BrowserAction::kCheckMail:
      return Mail(step, run, /*read=*/true);
    case BrowserAction::kWebAnswer:
      return WebAnswer(step, run);
    case BrowserAction::kSearchMemory:
      pending_run_ = run;
      SearchMemory(step, run);
      result.outcome = Outcome::kPending;
      return result;
    case BrowserAction::kEditCommand:
      return EditCommand(step);
    case BrowserAction::kPressPageKey:
      return PressPageKey(step);
  }
  return result;
}

// ---- Media ------------------------------------------------------------------

bool VoiceBrowserActions::RunMediaScript(
    const VoiceStep& step,
    MediaOp op,
    int value,
    base::OnceCallback<void(base::Value)> done) {
  content::WebContents* contents = delegate_->BrowserActionContents();
  VoicePageController* page = delegate_->BrowserActionPage();
  if (!contents || !page) {
    return false;
  }
  // The player's frame; the top-level document's when the map named none.
  content::RenderFrameHost* frame = nullptr;
  if (step.target.valid()) {
    VoicePageController::ActionResult error;
    frame = page->FrameOf(step.target, &error);
  }
  if (!frame) {
    frame = contents->GetPrimaryMainFrame();
  }
  if (!frame ||
      !agent_safety::IsAllowedNavigationURL(frame->GetLastCommittedURL())) {
    return false;
  }
  frame->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(MediaScript(op, value)), std::move(done),
      content::ISOLATED_WORLD_ID_CONTENT_END);
  return true;
}

VoiceBrowserActions::Result VoiceBrowserActions::RunMedia(const VoiceStep& step,
                                                          int run) {
  Result result;
  pending_run_ = run;
  bool started = false;
  switch (step.browser_action) {
    case BrowserAction::kSetPlaybackRate:
      if (step.index == 0) {
        // One step from the element's own speed: asked first.
        started = RunMediaScript(
            step, MediaOp::kQuery, 0,
            base::BindOnce(&VoiceBrowserActions::OnMediaQueried,
                           run_weak_factory_.GetWeakPtr(), run, step));
      } else {
        started =
            RunMediaScript(step, MediaOp::kSetRate, step.index,
                           base::BindOnce(&VoiceBrowserActions::OnMediaDone,
                                          run_weak_factory_.GetWeakPtr(), run,
                                          MediaOp::kSetRate, step.index));
      }
      break;
    case BrowserAction::kSetVolumeLevel:
      started =
          RunMediaScript(step, MediaOp::kSetVolume, step.index,
                         base::BindOnce(&VoiceBrowserActions::OnMediaDone,
                                        run_weak_factory_.GetWeakPtr(), run,
                                        MediaOp::kSetVolume, step.index));
      break;
    case BrowserAction::kMediaCaptions:
      started =
          RunMediaScript(step, MediaOp::kCaptions, step.flag ? 1 : 0,
                         base::BindOnce(&VoiceBrowserActions::OnMediaDone,
                                        run_weak_factory_.GetWeakPtr(), run,
                                        MediaOp::kCaptions, step.flag ? 1 : 0));
      break;
    default:
      break;
  }
  if (!started) {
    pending_run_ = 0;
    result.outcome = Outcome::kFailed;
    result.failure = StepFailure::kNotAllowed;
    return result;
  }
  result.outcome = Outcome::kPending;
  return result;
}

void VoiceBrowserActions::OnMediaQueried(int run,
                                         VoiceStep step,
                                         base::Value result) {
  if (run != pending_run_) {
    return;
  }
  const MediaState state = MediaStateFrom(result);
  if (!state.found) {
    delegate_->BrowserActionSays(
        MediaOutcomeSpeech(MediaOp::kSetRate, 0, state, false,
                           delegate_->BrowserActionLanguage()));
    Finish(run);
    return;
  }
  const int next = NextPlaybackRate(state.rate, step.count > 0);
  if (!RunMediaScript(step, MediaOp::kSetRate, next,
                      base::BindOnce(&VoiceBrowserActions::OnMediaDone,
                                     run_weak_factory_.GetWeakPtr(), run,
                                     MediaOp::kSetRate, next))) {
    Finish(run);
  }
}

void VoiceBrowserActions::OnMediaDone(int run,
                                      MediaOp op,
                                      int asked,
                                      base::Value result) {
  if (run != pending_run_) {
    return;
  }
  content::WebContents* contents = delegate_->BrowserActionContents();
  const bool tab_muted = contents && contents->IsAudioMuted();
  const std::string said =
      MediaOutcomeSpeech(op, asked, MediaStateFrom(result), tab_muted,
                         delegate_->BrowserActionLanguage());
  if (!said.empty()) {
    delegate_->BrowserActionSays(said);
  }
  Finish(run);
}

// ---- Bookmarks --------------------------------------------------------------

VoiceBrowserActions::Result VoiceBrowserActions::Bookmark(const VoiceStep& step,
                                                          bool add) {
  Result result;
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(GetProfile());
  content::WebContents* contents = delegate_->BrowserActionContents();
  const GURL url = !step.url.empty()
                       ? GURL(step.url)
                       : (contents ? contents->GetLastCommittedURL() : GURL());
  if (!model || !model->loaded() || !url.SchemeIsHTTPOrHTTPS()) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  if (add) {
    const std::u16string title = !step.text.empty()
                                     ? base::UTF8ToUTF16(step.text)
                                 : contents ? contents->GetTitle()
                                            : std::u16string();
    bookmarks::AddIfNotBookmarked(model, url, title);
  } else {
    bookmarks::RemoveAllBookmarks(model, url, FROM_HERE);
  }
  return result;
}

void VoiceBrowserActions::ListBookmarks(const VoiceStep& step, int run) {
  std::vector<BrowserItem> items;
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(GetProfile());
  if (model && model->loaded()) {
    std::vector<const bookmarks::BookmarkNode*> nodes;
    if (!step.text.empty()) {
      bookmarks::QueryFields query;
      query.word_phrase_query =
          std::make_unique<std::u16string>(base::UTF8ToUTF16(step.text));
      nodes = bookmarks::GetBookmarksMatchingProperties(model, query,
                                                        kMaxBrowserItems);
    }
    if (nodes.empty()) {
      // All of them (the matcher compares the name by sound too), the
      // bookmarks bar's first.
      ui::TreeNodeIterator<const bookmarks::BookmarkNode> it(
          model->root_node());
      size_t scanned = 0;
      while (it.has_next() && scanned++ < kMaxBookmarksScanned &&
             nodes.size() < kMaxBrowserItems) {
        const bookmarks::BookmarkNode* node = it.Next();
        if (node->is_url()) {
          nodes.push_back(node);
        }
      }
    }
    for (const bookmarks::BookmarkNode* node : nodes) {
      if (!node->url().SchemeIsHTTPOrHTTPS()) {
        continue;
      }
      BrowserItem item;
      item.title = Title(node->GetTitle());
      item.host = HostOf(node->url());
      item.url = node->url().spec();
      if (item.title.empty()) {
        item.title = item.host;
      }
      items.push_back(std::move(item));
    }
  }
  // "Open my bookmarks": the bookmark manager shows them too.
  if (step.text.empty()) {
    chrome::ShowBookmarkManager(browser_);
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&VoiceBrowserActions::Deliver,
                                run_weak_factory_.GetWeakPtr(), run, step,
                                std::move(items)));
}

// ---- History ----------------------------------------------------------------

void VoiceBrowserActions::ListHistory(const VoiceStep& step, int run) {
  Profile* profile = GetProfile();
  history::HistoryService* history =
      profile && !profile->IsOffTheRecord()
          ? HistoryServiceFactory::GetForProfile(
                profile, ServiceAccessType::EXPLICIT_ACCESS)
          : nullptr;
  if (!history) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&VoiceBrowserActions::Deliver,
                                  run_weak_factory_.GetWeakPtr(), run, step,
                                  std::vector<BrowserItem>()));
    return;
  }
  if (step.text.empty()) {
    chrome::ShowHistory(browser_);
  }
  QueryHistory(run, step, /*recent=*/step.text.empty());
}

void VoiceBrowserActions::QueryHistory(int run, VoiceStep step, bool recent) {
  Profile* profile = GetProfile();
  history::HistoryService* history =
      profile && !profile->IsOffTheRecord()
          ? HistoryServiceFactory::GetForProfile(
                profile, ServiceAccessType::EXPLICIT_ACCESS)
          : nullptr;
  if (!history) {
    Deliver(run, std::move(step), std::vector<BrowserItem>());
    return;
  }
  history::QueryOptions options;
  options.max_count = kMaxHistoryEntries;
  options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
  // The history's own words search first; the newest pages when it finds
  // nothing (the matcher then compares the words by sound too).
  const std::u16string text =
      recent ? std::u16string() : base::UTF8ToUTF16(step.text);
  history->QueryHistory(
      text, options,
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, VoiceStep step,
             bool recent, history::QueryResults results) {
            if (!self) {
              return;
            }
            std::vector<BrowserItem> items;
            for (const history::URLResult& result : results) {
              if (!result.url().SchemeIsHTTPOrHTTPS()) {
                continue;
              }
              BrowserItem item;
              item.title = Title(result.title());
              item.host = HostOf(result.url());
              item.url = result.url().spec();
              if (item.title.empty()) {
                item.title = item.host;
              }
              items.push_back(std::move(item));
            }
            self->OnHistory(run, std::move(step), recent, std::move(items));
          },
          run_weak_factory_.GetWeakPtr(), run, step, recent),
      &history_tracker_);
}

void VoiceBrowserActions::OnHistory(int run,
                                    VoiceStep step,
                                    bool recent,
                                    std::vector<BrowserItem> items) {
  if (items.empty() && !recent) {
    QueryHistory(run, std::move(step), /*recent=*/true);
    return;
  }
  Deliver(run, std::move(step), std::move(items));
}

// ---- Downloads --------------------------------------------------------------

void VoiceBrowserActions::ListDownloads(const VoiceStep& step, int run) {
  std::vector<BrowserItem> items;
  content::DownloadManager* manager =
      GetProfile() ? GetProfile()->GetDownloadManager() : nullptr;
  if (manager) {
    content::DownloadManager::DownloadVector downloads;
    manager->GetAllDownloads(&downloads);
    std::vector<download::DownloadItem*> shown;
    for (download::DownloadItem* item : downloads) {
      if (item && !item->IsTemporary() && !item->IsTransient() &&
          item->GetState() != download::DownloadItem::CANCELLED) {
        shown.push_back(item);
      }
    }
    // Newest first, as the downloads page lists them.
    std::sort(shown.begin(), shown.end(),
              [](download::DownloadItem* a, download::DownloadItem* b) {
                return a->GetStartTime() > b->GetStartTime();
              });
    for (download::DownloadItem* download : shown) {
      if (items.size() >= kMaxBrowserItems) {
        break;
      }
      BrowserItem item;
      const std::string name =
          download->GetFileNameToReportUser().AsUTF8Unsafe();
      item.title = SpeechSafeText(name, kMaxTitleChars);
      item.host = HostOf(download->GetURL());
      item.id = download->GetId();
      item.complete =
          download->GetState() == download::DownloadItem::COMPLETE &&
          !download->GetFileExternallyRemoved();
      item.dangerous = download->IsDangerous() || download->IsInsecure();
      item.runs_code = FileCouldRunCode(name);
      items.push_back(std::move(item));
    }
  }
  // "Show my downloads": the downloads page shows them too.
  if (step.index == 0) {
    chrome::ShowDownloads(browser_);
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&VoiceBrowserActions::Deliver,
                                run_weak_factory_.GetWeakPtr(), run, step,
                                std::move(items)));
}

VoiceBrowserActions::Result VoiceBrowserActions::OpenDownload(
    const VoiceStep& step) {
  Result result;
  content::DownloadManager* manager =
      GetProfile() ? GetProfile()->GetDownloadManager() : nullptr;
  download::DownloadItem* item =
      manager && step.index > 0
          ? manager->GetDownload(static_cast<uint32_t>(step.index))
          : nullptr;
  const Language language = delegate_->BrowserActionLanguage();
  // Checked again as the file is now: finished, not dangerous, and not
  // something that runs code.
  if (!item || item->GetState() != download::DownloadItem::COMPLETE ||
      item->GetFileExternallyRemoved()) {
    delegate_->BrowserActionSays(
        Said(language, "I can't open that download now.", {}));
    return result;
  }
  const std::string name = item->GetFileNameToReportUser().AsUTF8Unsafe();
  if (item->IsDangerous() || item->IsInsecure() || FileCouldRunCode(name) ||
      !item->CanOpenDownload()) {
    delegate_->BrowserActionSays(Said(
        language,
        "{0} can run programs on your computer, so I don't open it by "
        "voice. Open it from the downloads page with the mouse or keyboard.",
        {SpeechSafeText(name, kMaxTitleChars)}));
    return result;
  }
  item->OpenDownload();
  return result;
}

// ---- The browser's buttons
// ---------------------------------------------------

void VoiceBrowserActions::ListBrowserUi(const VoiceStep& step, int run) {
  // A menu that is opening (the app menu, a submenu) has its items in a
  // moment; the app menu "open the menu" asked for, once it shows.
  const base::TimeTicks menu_until = menu_requested_until_;
  menu_requested_until_ = base::TimeTicks();
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&VoiceBrowserActions::CollectBrowserUi,
                     run_weak_factory_.GetWeakPtr(), run, step, menu_until,
                     /*asked_again=*/false),
      kMenuSettle);
}

bool VoiceBrowserActions::ShowAppMenu() {
  // A menu stays open only over the active window: shown over another (the
  // person can't click theirs back to the front), or when another takes
  // the focus as it opens, it closes at once.
  ui::BaseWindow* window = browser_->GetWindow();
  if (window && !window->IsActive()) {
    window->Activate();
  }
  return chrome::ExecuteCommand(browser_, IDC_SHOW_APP_MENU);
}

void VoiceBrowserActions::CollectBrowserUi(int run,
                                           VoiceStep step,
                                           base::TimeTicks menu_until,
                                           bool asked_again) {
  VoiceBrowserUi* ui = VoiceBrowserUi::Get();
  if (ui && !menu_until.is_null() && !ui->MenuOpen(browser_)) {
    const base::TimeTicks now = base::TimeTicks::Now();
    if (now >= menu_until && !asked_again) {
      // It didn't show, or closed as it showed: once more, as a person
      // would press the button again (the browser tests' runner, several
      // windows of other tests taking the focus, read the toolbar).
      asked_again = true;
      menu_until = ShowAppMenu() ? now + kMenuOpenTimeout : now;
    }
    if (now < menu_until) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&VoiceBrowserActions::CollectBrowserUi,
                         run_weak_factory_.GetWeakPtr(), run, std::move(step),
                         menu_until, asked_again),
          kMenuSettle);
      return;
    }
  }
  std::vector<BrowserItem> items;
  if (ui) {
    const BrowserUiMap map = BuildBrowserUiMap(ui->Collect(browser_));
    for (const BrowserUiItem& found : map.items) {
      BrowserItem item;
      item.title = found.name;
      item.id = found.id;
      item.region = found.region;
      item.role = found.role;
      item.enabled = found.enabled;
      item.checked = found.checked;
      item.has_submenu = found.has_submenu;
      items.push_back(std::move(item));
    }
  }
  // The app menu's own items, when this list is of the menu "open the
  // menu" showed: a press of one finds it again should the menu close.
  listed_app_menu_.clear();
  if (!menu_until.is_null()) {
    for (const BrowserItem& item : items) {
      if (item.region == BrowserUiRegion::kMenu) {
        listed_app_menu_.push_back(item);
      }
    }
  }
  Deliver(run, std::move(step), std::move(items));
}

void VoiceBrowserActions::SayButtonGone() {
  delegate_->BrowserActionSays(
      Said(delegate_->BrowserActionLanguage(),
           "I can't find that button any more. Say show the browser's buttons.",
           {}));
}

VoiceBrowserActions::Result VoiceBrowserActions::PressBrowserUi(
    const VoiceStep& step,
    int run) {
  Result result;
  VoiceBrowserUi* ui = VoiceBrowserUi::Get();
  if (ui && ui->Press(browser_, static_cast<int32_t>(step.index))) {
    return result;
  }
  // An item of the app menu that closed by itself after it was read
  // (another window took the focus): the menu is shown again, as a person
  // would open it again, and the same item pressed there.
  if (ui && !ui->MenuOpen(browser_)) {
    for (const BrowserItem& item : listed_app_menu_) {
      if (item.id == step.index && ShowAppMenu()) {
        pending_run_ = run;
        base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&VoiceBrowserActions::PressInMenuShownAgain,
                           run_weak_factory_.GetWeakPtr(), run, item,
                           base::TimeTicks::Now() + kMenuOpenTimeout),
            kMenuSettle);
        result.outcome = Outcome::kPending;
        return result;
      }
    }
  }
  SayButtonGone();
  result.outcome = Outcome::kFailed;
  result.failure = StepFailure::kCancelled;
  return result;
}

void VoiceBrowserActions::PressInMenuShownAgain(int run,
                                                BrowserItem item,
                                                base::TimeTicks until) {
  if (run != pending_run_) {
    return;
  }
  VoiceBrowserUi* ui = VoiceBrowserUi::Get();
  if (ui && !ui->MenuOpen(browser_) && base::TimeTicks::Now() < until) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&VoiceBrowserActions::PressInMenuShownAgain,
                       run_weak_factory_.GetWeakPtr(), run, std::move(item),
                       until),
        kMenuSettle);
    return;
  }
  // The same item: the only one of the menu with its name, role and
  // submenu. Press() checks again that it shows and can be pressed.
  int32_t found = 0;
  int matches = 0;
  if (ui && ui->MenuOpen(browser_)) {
    const BrowserUiMap map = BuildBrowserUiMap(ui->Collect(browser_));
    for (const BrowserUiItem& now : map.items) {
      if (now.region == BrowserUiRegion::kMenu && now.name == item.title &&
          now.role == item.role && now.has_submenu == item.has_submenu) {
        found = now.id;
        ++matches;
      }
    }
  }
  if (matches == 1 && ui->Press(browser_, found)) {
    Finish(run);
    return;
  }
  pending_run_ = 0;
  SayButtonGone();
  delegate_->BrowserActionFailed(run, StepFailure::kCancelled);
}

// ---- Keys and editing, on the page -----------------------------------------

namespace {

std::optional<VoicePageController::PageKey> PageKeyFor(KeyName key) {
  using PageKey = VoicePageController::PageKey;
  switch (key) {
    case KeyName::kEscape:
      return PageKey::kEscape;
    case KeyName::kTab:
      return PageKey::kTab;
    case KeyName::kSpace:
      return PageKey::kSpace;
    case KeyName::kDelete:
      return PageKey::kBackspace;
    case KeyName::kForwardDelete:
      return PageKey::kDelete;
    case KeyName::kUp:
      return PageKey::kUp;
    case KeyName::kDown:
      return PageKey::kDown;
    case KeyName::kLeft:
      return PageKey::kLeft;
    case KeyName::kRight:
      return PageKey::kRight;
    case KeyName::kHome:
      return PageKey::kHome;
    case KeyName::kEnd:
      return PageKey::kEnd;
    case KeyName::kPageUp:
      return PageKey::kPageUp;
    case KeyName::kPageDown:
      return PageKey::kPageDown;
    case KeyName::kNone:
    case KeyName::kLetter:
    case KeyName::kDigit:
    case KeyName::kReturn:
    case KeyName::kFunction:
      return std::nullopt;
  }
  return std::nullopt;
}

}  // namespace

VoiceBrowserActions::Result VoiceBrowserActions::EditCommand(
    const VoiceStep& step) {
  Result result;
  result.outcome = Outcome::kFailed;
  result.failure = StepFailure::kNotAllowed;
  if (step.index < 0 || step.index > static_cast<int>(kLastPageEditCommand)) {
    return result;
  }
  content::WebContents* contents = delegate_->BrowserActionContents();
  if (!contents) {
    result.failure = StepFailure::kNoTab;
    return result;
  }
  // The edit menu's commands act on the focused frame: only http(s)
  // documents, as every agent acts on (agent_safety.h).
  content::RenderFrameHost* frame = contents->GetFocusedFrame();
  if (!frame) {
    frame = contents->GetPrimaryMainFrame();
  }
  if (!frame ||
      !agent_safety::IsAllowedNavigationURL(frame->GetLastCommittedURL()) ||
      !agent_safety::IsAllowedNavigationURL(
          contents->GetPrimaryMainFrame()->GetLastCommittedURL())) {
    return result;
  }
  switch (static_cast<PageEditCommand>(step.index)) {
    case PageEditCommand::kSelectAll:
      contents->SelectAll();
      break;
    case PageEditCommand::kCopy:
    case PageEditCommand::kCut:
      // The tab's activation guard refuses a page's clipboard writes while
      // voice mode acts, unless the user asked for a copy: this write is
      // the one asked for.
      ActivationGuard::NoteAction(contents, activation::Intent::kCopy);
      if (static_cast<PageEditCommand>(step.index) == PageEditCommand::kCopy) {
        contents->Copy();
      } else {
        contents->Cut();
      }
      break;
    case PageEditCommand::kPaste:
      contents->Paste();
      break;
  }
  return Result();
}

VoiceBrowserActions::Result VoiceBrowserActions::PressPageKey(
    const VoiceStep& step) {
  Result result;
  result.outcome = Outcome::kFailed;
  result.failure = StepFailure::kNotAllowed;
  // The planner's rule again (PageKeyAllowed()), on the step as it came.
  if (step.index < 0 || step.index > static_cast<int>(kLastKeyName)) {
    return result;
  }
  KeyPress press;
  press.chord.key = static_cast<KeyName>(step.index);
  press.chord.shift = step.flag;
  press.count = step.count;
  const std::optional<VoicePageController::PageKey> key =
      PageKeyFor(press.chord.key);
  if (!PageKeyAllowed(press) || !key) {
    return result;
  }
  VoicePageController* page = delegate_->BrowserActionPage();
  if (!page) {
    result.failure = StepFailure::kNotActive;
    return result;
  }
  switch (page->PressKey(*key, press.chord.shift, press.count)) {
    case VoicePageController::ActionResult::kDone:
      return Result();
    case VoicePageController::ActionResult::kNotActive:
      result.failure = StepFailure::kNotActive;
      return result;
    case VoicePageController::ActionResult::kStale:
      result.failure = StepFailure::kStale;
      return result;
    default:
      return result;
  }
}

// ---- Tabs, pages and settings ---------------------------------------------

VoiceBrowserActions::Result VoiceBrowserActions::OpenUrl(
    const VoiceStep& step) {
  Result result;
  const GURL url(step.url);
  // Only http(s), as for every agent (agent_safety.h).
  if (!agent_safety::IsAllowedNavigationURL(url)) {
    result.outcome = Outcome::kFailed;
    result.failure = StepFailure::kBlockedURL;
    return result;
  }
  content::WebContents* contents = delegate_->BrowserActionContents();
  if (!contents || step.new_tab) {
    browser_->OpenGURL(url, WindowOpenDisposition::NEW_FOREGROUND_TAB);
    return result;
  }
  content::NavigationController::LoadURLParams params(url);
  params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
  contents->GetController().LoadURLWithParams(params);
  return result;
}

void VoiceBrowserActions::NoteTabClosed() {
  sessions::TabRestoreService* service =
      GetProfile() ? TabRestoreServiceFactory::GetForProfile(GetProfile())
                   : nullptr;
  closed_by_voice_.reset();
  if (!service || service->entries().empty()) {
    return;
  }
  // Only the entry this close made: a tab whose page asks before it closes
  // (beforeunload) isn't closed yet, and the newest entry is then another
  // tab's, closed earlier.
  const sessions::tab_restore::Entry& newest = *service->entries().front();
  const base::TimeDelta age = base::Time::Now() - newest.timestamp;
  if (newest.type == sessions::tab_restore::TAB && age >= base::TimeDelta() &&
      age < kJustClosed) {
    closed_by_voice_ = newest.id;
  }
}

VoiceBrowserActions::Result VoiceBrowserActions::ReopenTab(
    const VoiceStep& step) {
  Result result;
  const Language language = delegate_->BrowserActionLanguage();
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(GetProfile());
  if (!service) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  if (step.flag) {
    // "Undo": the very tab voice mode closed, if it is still there.
    std::optional<std::vector<sessions::LiveTab*>> restored;
    if (closed_by_voice_) {
      restored = service->RestoreEntryById(
          BrowserLiveTabContext::From(browser_), *closed_by_voice_,
          WindowOpenDisposition::UNKNOWN);
    }
    closed_by_voice_.reset();
    if (!restored) {
      delegate_->BrowserActionSays(
          Said(language, "I can't reopen that tab any more.", {}));
      return result;
    }
    delegate_->BrowserActionSays(
        step.text.empty() ? Said(language, "Undone: the tab is open again.", {})
                          : Said(language, "Undone: {0} is open again.",
                                 {SpeechSafeText(step.text, kMaxTitleChars)}));
    return result;
  }
  // What was closed last (IDC_RESTORE_TAB reopens it, a tab or a window),
  // and a tab's title.
  std::string title;
  const bool found = !service->entries().empty();
  if (found && service->entries().front()->type == sessions::tab_restore::TAB) {
    const auto& tab = static_cast<const sessions::tab_restore::Tab&>(
        *service->entries().front());
    if (!tab.navigations.empty()) {
      title = Title(tab.navigations[static_cast<size_t>(
                                        tab.normalized_navigation_index())]
                        .title());
    }
  }
  if (!found) {
    delegate_->BrowserActionSays(
        Said(language, "There's no closed tab to reopen.", {}));
    return result;
  }
  if (!chrome::ExecuteCommand(browser_, IDC_RESTORE_TAB)) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  delegate_->BrowserActionSays(
      title.empty() ? Said(language, "Reopened the closed tab.", {})
                    : Said(language, "Reopened {0}.", {title}));
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::OpenSettings(
    const VoiceStep& step) {
  Result result;
  switch (static_cast<SettingsPage>(step.index)) {
    case SettingsPage::kMain:
      chrome::ShowSettings(browser_);
      break;
    case SettingsPage::kPrivacy:
      chrome::ShowSettingsSubPage(browser_, chrome::kPrivacySubPage);
      break;
    case SettingsPage::kAI:
      ShowSingletonTab(browser_, GURL(kAISettingsURL));
      break;
    case SettingsPage::kVoice:
      ShowSingletonTab(browser_, GURL(kVoiceSettingsURL));
      break;
    case SettingsPage::kMoltNet:
      ShowSingletonTab(browser_, GURL(kMoltNetSettingsURL));
      break;
  }
  return result;
}

void VoiceBrowserActions::SetAlwaysListening(bool on) {
  // Settings change (on settings.json's one writer), then every window's
  // listening follows, as the settings page's switch does.
  const bool was = always_listening_;
  always_listening_ = on;
  auto saved = base::BindOnce(
      [](base::WeakPtr<VoiceBrowserActions> self, bool was, bool ok) {
        if (!self || ok) {
          return;
        }
        self->always_listening_ = was;
        self->delegate_->BrowserActionSays(
            Said(self->delegate_->BrowserActionLanguage(),
                 "I couldn't save that setting. Change it in settings.", {}));
      },
      weak_factory_.GetWeakPtr(), was);
  if (!Listening().set_always_listening) {
    std::move(saved).Run(false);
    return;
  }
  Listening().set_always_listening.Run(on, std::move(saved));
}

// ---- Windows
// ------------------------------------------------------------------

std::vector<BrowserWindowInterface*> VoiceBrowserActions::OtherWindows() {
  std::vector<BrowserWindowInterface*> others;
  Profile* mine = GetProfile();
  if (!mine) {
    return others;
  }
  for (BrowserWindowInterface* window : GetAllBrowserWindowInterfaces()) {
    if (window == browser_ || !IsVoiceWindow(window) ||
        window->GetProfile()->GetOriginalProfile() !=
            mine->GetOriginalProfile()) {
      continue;
    }
    others.push_back(window);
  }
  return others;
}

void VoiceBrowserActions::MoveVoiceModeTo(BrowserWindowInterface* other) {
  if (!IsVoiceWindow(other)) {
    return;
  }
  // Listening, if it listens here; voice mode on there either way.
  const WindowListening& listening = Listening();
  if (listening.listening && listening.start &&
      listening.listening.Run(browser_)) {
    listening.start.Run(other);
  }
  if (VoiceController* controller =
          VoiceController::GetOrCreateForBrowser(other)) {
    controller->Start();
    std::string title;
    if (TabStripModel* tabs = other->GetTabStripModel()) {
      if (content::WebContents* active = tabs->GetActiveWebContents()) {
        title = Title(active->GetTitle());
      }
    }
    const Language language = controller->language();
    controller->SayNotice(
        title.empty() ? Said(language, "I'm listening in this window now.", {})
                      : Said(language, "I'm listening in this window now: {0}.",
                             {title}));
  }
}

VoiceBrowserActions::Result VoiceBrowserActions::NewWindow(
    const VoiceStep& step) {
  Result result;
  switch (static_cast<WindowKind>(step.index)) {
    case WindowKind::kNormal:
      if (!chrome::ExecuteCommand(browser_, IDC_NEW_WINDOW)) {
        result.outcome = Outcome::kFailed;
      }
      return result;
    case WindowKind::kPrivate:
      if (!chrome::ExecuteCommand(browser_, IDC_NEW_INCOGNITO_WINDOW)) {
        result.outcome = Outcome::kFailed;
      }
      return result;
    case WindowKind::kMoltNet:
      // Tor first, then the isolated window (molt_net_window.h); voice mode
      // never listens there.
      tor::MoltNetWindow::Open(
          GetProfile(), GURL(),
          base::BindOnce(
              [](base::WeakPtr<VoiceBrowserActions> self, bool ok,
                 std::string error) {
                if (self && !ok) {
                  self->delegate_->BrowserActionSays(
                      Said(self->delegate_->BrowserActionLanguage(),
                           "MoltNet couldn't start. Open it from the "
                           "toolbar to see why.",
                           {}));
                }
              },
              weak_factory_.GetWeakPtr()));
      return result;
  }
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::CloseWindow() {
  Result result;
  // Voice mode goes on in another of the person's windows, first.
  const std::vector<BrowserWindowInterface*> others = OtherWindows();
  if (!others.empty()) {
    MoveVoiceModeTo(others.front());
    if (ui::BaseWindow* window = others.front()->GetWindow()) {
      window->Activate();
    }
  }
  if (!chrome::ExecuteCommand(browser_, IDC_CLOSE_WINDOW)) {
    result.outcome = Outcome::kFailed;
  }
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::SwitchWindow() {
  Result result;
  const std::vector<BrowserWindowInterface*> others = OtherWindows();
  if (others.empty()) {
    delegate_->BrowserActionSays(
        Said(delegate_->BrowserActionLanguage(),
             "There's no other window. Say new window to open one.", {}));
    return result;
  }
  BrowserWindowInterface* other = others.front();
  if (ui::BaseWindow* window = other->GetWindow()) {
    window->Activate();
  }
  MoveVoiceModeTo(other);
  return result;
}

// ---- The AI
// -------------------------------------------------------------------

VoiceBrowserActions::Result VoiceBrowserActions::AskAI(const VoiceStep& step,
                                                       int run) {
  Result result;
  pending_run_ = run;
  ai_answers_->Ask(
      step.text, delegate_->BrowserActionLanguage(),
      base::BindRepeating(
          [](base::WeakPtr<VoiceBrowserActions> self, const std::string& said) {
            if (self) {
              self->delegate_->BrowserActionSays(said);
            }
          },
          run_weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, std::string text,
             bool model) {
            if (!self || run != self->pending_run_) {
              return;
            }
            if (!text.empty()) {
              if (model) {
                // Model output: read as page text, never a command.
                self->delegate_->BrowserActionReads(text);
              } else {
                self->delegate_->BrowserActionSays(text);
              }
            }
            self->Finish(run);
          },
          run_weak_factory_.GetWeakPtr(), run));
  result.outcome = Outcome::kPending;
  return result;
}

// "Rewrite this": the field's text through the on-device model
// (voice_rewrite.h). The rewrite comes back as the one item of a
// kRewriteText reply; PlanBrowserItems() reads it and asks before typing.
VoiceBrowserActions::Result VoiceBrowserActions::RewriteText(
    const VoiceStep& step,
    int run) {
  Result result;
  const int style =
      std::clamp(step.index, 0, static_cast<int>(RewriteStyle::kGrammar));
  pending_run_ = run;
  ai_answers_->Rewrite(
      step.text, static_cast<RewriteStyle>(style),
      delegate_->BrowserActionLanguage(),
      base::BindRepeating(
          [](base::WeakPtr<VoiceBrowserActions> self, const std::string& said) {
            if (self) {
              self->delegate_->BrowserActionSays(said);
            }
          },
          run_weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, VoiceStep step,
             std::string text, bool model) {
            if (!self || run != self->pending_run_) {
              return;
            }
            std::vector<BrowserItem> items;
            if (model) {
              BrowserItem item;
              item.title = std::move(text);
              items.push_back(std::move(item));
            } else if (!text.empty()) {
              // Why there is none (no model, too slow): the browser's words.
              self->delegate_->BrowserActionSays(text);
              step.flag = true;
            }
            self->Deliver(run, std::move(step), std::move(items));
          },
          run_weak_factory_.GetWeakPtr(), run, step));
  result.outcome = Outcome::kPending;
  return result;
}

// ---- Comparing tabs ---------------------------------------------------------

namespace {

// How long the tabs get to give their text; a tab that hasn't by then (a
// frozen background tab) is left out.
constexpr base::TimeDelta kTabTextWait = base::Seconds(3);

// The tabs' texts as they come back; sent on once, when the last one has
// come or the wait is over.
struct TabTexts {
  std::vector<TabText> tabs;
  std::vector<bool> read;
  size_t pending = 0;
  bool sent = false;
  base::OnceCallback<void(std::vector<TabText>)> done;

  void Send() {
    if (sent) {
      return;
    }
    sent = true;
    std::vector<TabText> got;
    for (size_t i = 0; i < tabs.size(); ++i) {
      if (read[i]) {
        got.push_back(std::move(tabs[i]));
      }
    }
    std::move(done).Run(std::move(got));
  }
};

}  // namespace

// ---- Tasks in the background ----------------------------------------------

VoiceBrowserActions::Result VoiceBrowserActions::StartBackgroundTask(
    const VoiceStep& step) {
  Result result;
  const Language language = delegate_->BrowserActionLanguage();
  Profile* profile = GetProfile();
  if (!profile || profile->IsOffTheRecord() || tor::IsMoltNetProfile(profile)) {
    delegate_->BrowserActionSays(Said(
        language, "I don't run background tasks from a private window.", {}));
    return result;
  }
  if (!background_) {
    background_ = std::make_unique<automation::VoiceBackgroundTask>();
  }
  // Null for off-the-record profiles (refused above).
  const VoiceLearning* learning = VoiceLearning::Get(profile);
  background_->SetPreferences(
      learning ? PreferencesForAgent(learning->preferences()) : std::string());
  content::WebContents* contents = delegate_->BrowserActionContents();
  const GURL start = contents ? contents->GetLastCommittedURL() : GURL();
  if (!background_->Start(
          profile, start, step.text,
          base::BindRepeating(&VoiceBrowserActions::OnBackgroundTaskReport,
                              weak_factory_.GetWeakPtr()))) {
    delegate_->BrowserActionSays(
        Said(language, "I couldn't start the background task.", {}));
    return result;
  }
  delegate_->BrowserActionSays(
      Said(language,
           "I'm doing that in the background and I'll tell you when it's "
           "done. Say show the background task to see it.",
           {}));
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::StopBackgroundTask() {
  Result result;
  const Language language = delegate_->BrowserActionLanguage();
  if (!background_ || !background_->exists()) {
    delegate_->BrowserActionSays(
        Said(language, "There's no background task.", {}));
    return result;
  }
  background_->Stop();
  delegate_->BrowserActionSays(Said(
      language, "I stopped the background task and closed its window.", {}));
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::ShowBackgroundTask() {
  Result result;
  const Language language = delegate_->BrowserActionLanguage();
  if (!background_ || !background_->exists() || !background_->Show()) {
    delegate_->BrowserActionSays(
        Said(language, "The background task's window is gone.", {}));
    return result;
  }
  if (background_->running()) {
    delegate_->BrowserActionSays(Said(
        language, "Here's the background task. It's still working, {0} so far.",
        {CountOf(static_cast<size_t>(background_->steps()),
                 Said(language, "step", {}), Said(language, "steps", {}))}));
  } else {
    delegate_->BrowserActionSays(
        Said(language, "Here's the background task's window.", {}));
  }
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::AnswerBackgroundTask(
    bool yes) {
  Result result;
  if (!background_ || !background_->Answer(yes)) {
    delegate_->BrowserActionSays(
        Said(delegate_->BrowserActionLanguage(),
             "The background task isn't waiting for anything now.", {}));
    return result;
  }
  delegate_->BrowserActionSays(Said(delegate_->BrowserActionLanguage(),
                                    "Okay, the background task goes on.", {}));
  return result;
}

void VoiceBrowserActions::OnBackgroundTaskReport(
    const automation::VoiceBackgroundTask::Report& report) {
  using Kind = automation::VoiceBackgroundTask::Report::Kind;
  const Language language = delegate_->BrowserActionLanguage();
  Profile* profile = GetProfile();
  std::string title;
  std::string body;
  switch (report.kind) {
    case Kind::kDone:
      delegate_->BrowserActionSays(
          Said(language, "Your background task is done.", {}));
      delegate_->BrowserActionReads(report.text);
      title = "Background task done";
      body = report.text;
      break;
    case Kind::kFailed:
      delegate_->BrowserActionSays(
          Said(language, "Your background task stopped.", {}));
      delegate_->BrowserActionReads(report.text);
      title = "Background task stopped";
      body = report.text;
      break;
    case Kind::kNeedsYou:
      delegate_->BrowserActionSays(
          Said(language,
               "Your background task is waiting for you. Say show the "
               "background task to answer.",
               {}));
      title = "Background task needs you";
      body = report.text;
      break;
    case Kind::kNoModel:
      delegate_->BrowserActionSays(
          NoBrowsingModelSpeech(language, report.text));
      title = "Background task didn't start";
      break;
    case Kind::kClosed:
      delegate_->BrowserActionSays(
          Said(language,
               "The background task's window was closed, so it stopped.", {}));
      title = "Background task stopped";
      break;
  }
  if (profile && !title.empty()) {
    automation::ShowAutomationNotification(
        profile, "voice-background-task", title,
        body.empty() ? (background_ ? background_->goal() : std::string())
                     : SpeechSafeText(body, 300));
  }
}

// "Compare these tabs": the visible text of the window's web tabs (the
// active one first, at most kMaxComparedTabs), read in an isolated world as
// the chat's questions across tabs read it. Never a private or MoltNet
// window's.
VoiceBrowserActions::Result VoiceBrowserActions::CompareTabs(
    const VoiceStep& step,
    int run) {
  Result result;
  TabStripModel* model = browser_->GetTabStripModel();
  Profile* profile = browser_->GetProfile();
  if (!model || !profile || profile->IsOffTheRecord() ||
      tor::IsMoltNetProfile(profile)) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  std::vector<content::WebContents*> tabs;
  const auto add = [&tabs](content::WebContents* contents) {
    if (contents && tabs.size() < kMaxComparedTabs &&
        contents->GetLastCommittedURL().SchemeIsHTTPOrHTTPS() &&
        contents->GetPrimaryMainFrame() &&
        contents->GetPrimaryMainFrame()->IsRenderFrameLive() &&
        std::find(tabs.begin(), tabs.end(), contents) == tabs.end()) {
      tabs.push_back(contents);
    }
  };
  add(model->GetActiveWebContents());
  for (int i = 0; i < model->count(); ++i) {
    add(model->GetWebContentsAt(i));
  }
  if (tabs.size() < kMinComparedTabs) {
    delegate_->BrowserActionSays(Said(
        delegate_->BrowserActionLanguage(),
        "Open at least two web pages in this window to compare them.", {}));
    return result;
  }
  pending_run_ = run;
  auto texts = std::make_shared<TabTexts>();
  texts->tabs.resize(tabs.size());
  texts->read.assign(tabs.size(), false);
  texts->pending = tabs.size();
  texts->done = base::BindOnce(
      [](base::WeakPtr<VoiceBrowserActions> self, int run, std::string topic,
         std::vector<TabText> got) {
        if (self) {
          self->CompareTabTexts(run, std::move(got), std::move(topic));
        }
      },
      run_weak_factory_.GetWeakPtr(), run, step.text);
  static constexpr char16_t kReadText[] =
      u"(document.body && document.body.innerText.slice(0, 65536)) || ''";
  for (size_t i = 0; i < tabs.size(); ++i) {
    content::WebContents* contents = tabs[i];
    texts->tabs[i].title = base::UTF16ToUTF8(contents->GetTitle());
    texts->tabs[i].host = std::string(contents->GetLastCommittedURL().host());
    contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
        kReadText,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(
                [](std::shared_ptr<TabTexts> texts, size_t i,
                   base::Value value) {
                  if (texts->sent) {
                    return;
                  }
                  if (value.is_string()) {
                    // Page text: untrusted, capped here and cleaned by
                    // CompareTabExcerpt().
                    texts->tabs[i].text =
                        value.GetString().substr(0, kMaxTabTextBytes);
                    texts->read[i] = true;
                  }
                  if (--texts->pending == 0) {
                    texts->Send();
                  }
                },
                texts, i),
            base::Value()),
        content::ISOLATED_WORLD_ID_CONTENT_END);
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce([](std::shared_ptr<TabTexts> texts) { texts->Send(); },
                     texts),
      kTabTextWait);
  result.outcome = Outcome::kPending;
  return result;
}

void VoiceBrowserActions::CompareTabTexts(int run,
                                          std::vector<TabText> tabs,
                                          std::string topic) {
  if (run != pending_run_) {
    return;
  }
  if (tabs.size() < kMinComparedTabs) {
    // The tabs didn't give their text in time (frozen in the background).
    delegate_->BrowserActionSays(
        Said(delegate_->BrowserActionLanguage(),
             "I couldn't read enough of your tabs to compare them. Switch to "
             "each one, then ask again.",
             {}));
    Finish(run);
    return;
  }
  ai_answers_->CompareTabs(
      std::move(tabs), topic, delegate_->BrowserActionLanguage(),
      base::BindRepeating(
          [](base::WeakPtr<VoiceBrowserActions> self, const std::string& said) {
            if (self) {
              self->delegate_->BrowserActionSays(said);
            }
          },
          run_weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, std::string text,
             bool model) {
            if (!self || run != self->pending_run_) {
              return;
            }
            if (!text.empty()) {
              if (model) {
                // Model output written from pages: read as page text, never
                // a command.
                self->delegate_->BrowserActionReads(text);
              } else {
                self->delegate_->BrowserActionSays(text);
              }
            }
            self->Finish(run);
          },
          run_weak_factory_.GetWeakPtr(), run));
}

// ---- Mail and calendar ------------------------------------------------------

namespace {

// How long a webmail opened for reading gets to show its messages, and how
// often the browser looks.
constexpr base::TimeDelta kMailPageWait = base::Seconds(20);
constexpr base::TimeDelta kMailPagePoll = base::Seconds(1);
// The newest history entries looked through for the site the user uses.
constexpr int kMailHistoryEntries = 300;

MailKind MailKindOf(const VoiceStep& step) {
  return step.flag ? MailKind::kCalendar : MailKind::kMail;
}

VisitedPage VisitedPageOf(const GURL& url) {
  return {std::string(url.host()), std::string(url.path())};
}

}  // namespace

// "Check my email", "open my calendar": a tab of the window already on the
// user's webmail or web calendar (the active one first), else the one they
// used last in the history (never a private window's: it has none).
VoiceBrowserActions::Result VoiceBrowserActions::Mail(const VoiceStep& step,
                                                      int run,
                                                      bool read) {
  Result result;
  TabStripModel* model = browser_->GetTabStripModel();
  if (!model) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  pending_run_ = run;
  result.outcome = Outcome::kPending;
  const MailKind kind = MailKindOf(step);
  std::vector<int> order;
  const int active = model->active_index();
  if (active >= 0) {
    order.push_back(active);
  }
  for (int i = 0; i < model->count(); ++i) {
    if (i != active) {
      order.push_back(i);
    }
  }
  for (int i : order) {
    content::WebContents* contents = model->GetWebContentsAt(i);
    if (!contents) {
      continue;
    }
    const GURL url = contents->GetLastCommittedURL();
    if (const MailSite* site =
            MailSiteFor(std::string(url.host()), url.path(), kind)) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&VoiceBrowserActions::OpenMailSite,
                                    run_weak_factory_.GetWeakPtr(), run, step,
                                    read, base::Unretained(site), i));
      return result;
    }
  }
  Profile* profile = GetProfile();
  history::HistoryService* history =
      profile && !profile->IsOffTheRecord()
          ? HistoryServiceFactory::GetForProfile(
                profile, ServiceAccessType::EXPLICIT_ACCESS)
          : nullptr;
  if (!history) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&VoiceBrowserActions::OnMailHistory,
                                  run_weak_factory_.GetWeakPtr(), run, step,
                                  read, std::vector<VisitedPage>()));
    return result;
  }
  history::QueryOptions options;
  options.max_count = kMailHistoryEntries;
  options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
  history->QueryHistory(
      std::u16string(), options,
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, VoiceStep step,
             bool read, history::QueryResults results) {
            if (!self) {
              return;
            }
            std::vector<VisitedPage> pages;
            for (const history::URLResult& entry : results) {
              if (entry.url().SchemeIsHTTPOrHTTPS()) {
                pages.push_back(VisitedPageOf(entry.url()));
              }
            }
            self->OnMailHistory(run, std::move(step), read, std::move(pages));
          },
          run_weak_factory_.GetWeakPtr(), run, step, read),
      &history_tracker_);
  return result;
}

void VoiceBrowserActions::OnMailHistory(int run,
                                        VoiceStep step,
                                        bool read,
                                        std::vector<VisitedPage> pages) {
  if (run != pending_run_) {
    return;
  }
  const MailSite* site = PickMailSite(pages, MailKindOf(step));
  OpenMailSite(run, std::move(step), read, site, /*tab_index=*/-1);
}

void VoiceBrowserActions::OpenMailSite(int run,
                                       VoiceStep step,
                                       bool read,
                                       const MailSite* site,
                                       int tab_index) {
  if (run != pending_run_) {
    return;
  }
  const Language language = delegate_->BrowserActionLanguage();
  const bool calendar = MailKindOf(step) == MailKind::kCalendar;
  if (!site) {
    delegate_->BrowserActionSays(
        calendar ? Said(language,
                        "I don't know which web calendar you use yet. Open it "
                        "once, then ask again.",
                        {})
                 : Said(language,
                        "I don't know which webmail you use yet. Open it once, "
                        "for example say open gmail dot com, then ask again.",
                        {}));
    Finish(run);
    return;
  }
  TabStripModel* model = browser_->GetTabStripModel();
  content::WebContents* contents = nullptr;
  if (model && tab_index >= 0 && tab_index < model->count()) {
    model->ActivateTabAt(tab_index,
                         TabStripUserGestureDetails(
                             TabStripUserGestureDetails::GestureType::kOther));
    contents = model->GetWebContentsAt(tab_index);
  } else if (model) {
    // Only the table's own https addresses are opened.
    browser_->OpenGURL(GURL(site->open_url),
                       WindowOpenDisposition::NEW_FOREGROUND_TAB);
    contents = model->GetActiveWebContents();
  }
  const std::string name(site->name);
  if (!read || !contents) {
    delegate_->BrowserActionSays(Said(language, "Here's {0}.", {name}));
    Finish(run);
    return;
  }
  ReadMailPage(run, contents->GetWeakPtr(), step.text, site,
               base::TimeTicks::Now() + kMailPageWait);
}

// The page's visible text, once it is the site's own page, loaded, and
// showing enough (a webmail draws its messages after it loads); never a
// sign-in page's.
void VoiceBrowserActions::ReadMailPage(
    int run,
    base::WeakPtr<content::WebContents> contents,
    std::string topic,
    const MailSite* site,
    base::TimeTicks until) {
  if (run != pending_run_) {
    return;
  }
  const Language language = delegate_->BrowserActionLanguage();
  const std::string name(site->name);
  if (!contents) {
    delegate_->BrowserActionSays(
        Said(language, "The {0} tab was closed.", {name}));
    Finish(run);
    return;
  }
  const GURL url = contents->GetLastCommittedURL();
  const std::string host(url.host());
  if (IsSignInPage(host, url.path())) {
    delegate_->BrowserActionSays(
        Said(language,
             "Sign in to {0} in this tab, then ask again. I don't type "
             "passwords.",
             {name}));
    Finish(run);
    return;
  }
  const MailSite* there = MailSiteFor(host, url.path(), site->kind);
  if (!there || there->id != site->id || contents->IsLoading() ||
      !contents->GetPrimaryMainFrame() ||
      !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    OnMailPageText(run, std::move(contents), std::move(topic), site, until,
                   std::string());
    return;
  }
  // The app's main region when it holds enough, else the whole page.
  static constexpr char16_t kReadMailText[] =
      u"(() => { const b = document.body; if (!b) return ''; "
      u"const m = document.querySelector('[role=main]'); "
      u"const t = (m && m.innerText) || ''; "
      u"return (t.length >= 200 ? t : b.innerText).slice(0, 65536); })()";
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      kReadMailText,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(
              [](base::WeakPtr<VoiceBrowserActions> self, int run,
                 base::WeakPtr<content::WebContents> contents,
                 std::string topic, const MailSite* site, base::TimeTicks until,
                 base::Value value) {
                if (self) {
                  // Page text (emails anyone wrote): untrusted, capped here
                  // and cleaned by BuildMailPrompt().
                  self->OnMailPageText(
                      run, std::move(contents), std::move(topic), site, until,
                      value.is_string()
                          ? value.GetString().substr(0, kMaxMailTextBytes)
                          : std::string());
                }
              },
              run_weak_factory_.GetWeakPtr(), run, contents, topic,
              base::Unretained(site), until),
          base::Value()),
      content::ISOLATED_WORLD_ID_CONTENT_END);
}

void VoiceBrowserActions::OnMailPageText(
    int run,
    base::WeakPtr<content::WebContents> contents,
    std::string topic,
    const MailSite* site,
    base::TimeTicks until,
    std::string text) {
  if (run != pending_run_) {
    return;
  }
  const Language language = delegate_->BrowserActionLanguage();
  if (text.size() < kMinMailTextBytes) {
    if (base::TimeTicks::Now() < until) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&VoiceBrowserActions::ReadMailPage,
                         run_weak_factory_.GetWeakPtr(), run,
                         std::move(contents), std::move(topic),
                         base::Unretained(site), until),
          kMailPagePoll);
      return;
    }
    if (text.empty()) {
      delegate_->BrowserActionSays(
          Said(language,
               "I couldn't read {0}. Check that you're signed in, then ask "
               "again.",
               {std::string(site->name)}));
      Finish(run);
      return;
    }
  }
  const std::string title =
      contents ? base::UTF16ToUTF8(contents->GetTitle()) : std::string();
  ai_answers_->ReadMail(
      *site, title, text, topic, language,
      base::BindRepeating(
          [](base::WeakPtr<VoiceBrowserActions> self, const std::string& said) {
            if (self) {
              self->delegate_->BrowserActionSays(said);
            }
          },
          run_weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, std::string text,
             bool model) {
            if (!self || run != self->pending_run_) {
              return;
            }
            if (!text.empty()) {
              if (model) {
                // Model output written from emails: read as page text,
                // never a command.
                self->delegate_->BrowserActionReads(text);
              } else {
                self->delegate_->BrowserActionSays(text);
              }
            }
            self->Finish(run);
          },
          run_weak_factory_.GetWeakPtr(), run));
}

// ---- Answers from the web --------------------------------------------------

// The results page shows its links within this; each source page loads
// within the second; polled meanwhile.
constexpr base::TimeDelta kWebResultsWait = base::Seconds(15);
constexpr base::TimeDelta kWebSourcesWait = base::Seconds(12);
constexpr base::TimeDelta kWebPoll = base::Milliseconds(500);

// The results page's links, in its order: [address, text, in a heading].
// Ads the page marks as ads are left out. Our own script, run in an
// isolated world; what it returns is the page's, and untrusted.
constexpr char16_t kReadResultLinks[] =
    u"(() => { const out = []; const seen = new Set(); "
    u"const ads = '#tads,#bottomads,[data-text-ad],[aria-label=Ads],"
    u"[aria-label=Sponsored],.b_ad,.ads-ad'; "
    u"for (const a of document.querySelectorAll('a[href]')) { "
    u"if (out.length >= 80) break; const href = a.href || ''; "
    u"if (!href.startsWith('http') || seen.has(href) || a.closest(ads)) "
    u"continue; "
    u"const h = a.querySelector('h1,h2,h3,h4') || a.closest('h1,h2,h3,h4'); "
    u"const t = ((h || a).innerText || '').trim().slice(0, 200); "
    u"seen.add(href); out.push([href.slice(0, 2048), t, !!h]); } "
    u"return out; })()";

// A source page's main text when it holds enough, else the whole page's.
constexpr char16_t kReadSourceText[] =
    u"(() => { const b = document.body; if (!b) return ''; "
    u"const m = document.querySelector('main,article,[role=main]'); "
    u"const t = (m && m.innerText) || ''; "
    u"return (t.length >= 500 ? t : b.innerText).slice(0, 65536); })()";

VoiceBrowserActions::Result VoiceBrowserActions::WebAnswer(
    const VoiceStep& step,
    int run) {
  Result result;
  Profile* profile = GetProfile();
  // Not a private window's (the planner says so when it knows).
  if (!profile || profile->IsOffTheRecord() || tor::IsMoltNetProfile(profile) ||
      step.text.empty()) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  const GURL url = DefaultSearchURLFor(profile, step.text);
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  EndWebAnswer();
  NavigateParams nav(browser_, url, ui::PAGE_TRANSITION_GENERATED);
  nav.disposition = WindowOpenDisposition::NEW_FOREGROUND_TAB;
  Navigate(&nav);
  content::WebContents* contents = nav.navigated_or_inserted_contents;
  if (!contents) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  pending_run_ = run;
  web_answer_ = std::make_unique<WebAnswerRun>();
  web_answer_->run = run;
  web_answer_->question = step.text;
  web_answer_->results = contents->GetWeakPtr();
  web_answer_->until = base::TimeTicks::Now() + kWebResultsWait;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&VoiceBrowserActions::ReadWebResults,
                     run_weak_factory_.GetWeakPtr(), run),
      kWebPoll);
  result.outcome = Outcome::kPending;
  return result;
}

void VoiceBrowserActions::ReadWebResults(int run) {
  if (run != pending_run_ || !web_answer_ || web_answer_->run != run) {
    return;
  }
  const Language language = delegate_->BrowserActionLanguage();
  content::WebContents* contents = web_answer_->results.get();
  if (!contents) {
    delegate_->BrowserActionSays(
        Said(language, "The search tab was closed.", {}));
    EndWebAnswer();
    Finish(run);
    return;
  }
  if (contents->IsLoading() || !contents->GetPrimaryMainFrame() ||
      !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    OnWebResults(run, base::Value());
    return;
  }
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      kReadResultLinks,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(&VoiceBrowserActions::OnWebResults,
                         run_weak_factory_.GetWeakPtr(), run),
          base::Value()),
      content::ISOLATED_WORLD_ID_CONTENT_END);
}

void VoiceBrowserActions::OnWebResults(int run, base::Value links) {
  if (run != pending_run_ || !web_answer_ || web_answer_->run != run) {
    return;
  }
  WebAnswerRun& web = *web_answer_;
  // The page's links (untrusted): only well-formed entries, bounded.
  std::vector<ResultLink> found;
  if (const base::ListValue* list = links.GetIfList()) {
    for (const base::Value& item : *list) {
      if (found.size() >= kMaxResultLinks) {
        break;
      }
      const base::ListValue* entry = item.GetIfList();
      if (!entry || entry->size() != 3 || !(*entry)[0].is_string() ||
          !(*entry)[1].is_string() || !(*entry)[2].is_bool()) {
        continue;
      }
      ResultLink link;
      link.url = (*entry)[0].GetString().substr(0, kMaxResultUrlBytes + 1);
      link.text = SpeechSafeText((*entry)[1].GetString(), kMaxTitleChars);
      link.heading = (*entry)[2].GetBool();
      found.push_back(std::move(link));
    }
  }
  content::WebContents* contents = web.results.get();
  const std::string results_host =
      contents ? std::string(contents->GetLastCommittedURL().host())
               : std::string();
  std::vector<WebSource> sources = ChooseWebSources(found, results_host);
  // Only addresses the agent could open itself.
  std::erase_if(sources, [](const WebSource& source) {
    return !agent_safety::IsAllowedNavigationURL(GURL(source.url));
  });
  if (sources.empty()) {
    if (base::TimeTicks::Now() < web.until) {
      // Still loading, or drawing its results.
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&VoiceBrowserActions::ReadWebResults,
                         run_weak_factory_.GetWeakPtr(), run),
          kWebPoll);
      return;
    }
    delegate_->BrowserActionSays(Said(
        delegate_->BrowserActionLanguage(),
        "I couldn't read the search results. They're open in this tab.", {}));
    EndWebAnswer();
    Finish(run);
    return;
  }
  // The sources open behind the results, which stay in front.
  web.sources = std::move(sources);
  for (const WebSource& source : web.sources) {
    NavigateParams nav(browser_, GURL(source.url), ui::PAGE_TRANSITION_LINK);
    nav.disposition = WindowOpenDisposition::NEW_BACKGROUND_TAB;
    Navigate(&nav);
    content::WebContents* tab = nav.navigated_or_inserted_contents;
    web.tabs.push_back(tab ? tab->GetWeakPtr()
                           : base::WeakPtr<content::WebContents>());
  }
  web.asked.assign(web.sources.size(), false);
  web.read.assign(web.sources.size(), false);
  web.texts.assign(web.sources.size(), std::string());
  web.until = base::TimeTicks::Now() + kWebSourcesWait;
  delegate_->BrowserActionSays(
      web.sources.size() == 1
          ? Said(delegate_->BrowserActionLanguage(), "Reading one result.", {})
          : Said(delegate_->BrowserActionLanguage(), "Reading {0} results.",
                 {std::to_string(web.sources.size())}));
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&VoiceBrowserActions::ReadWebSources,
                     run_weak_factory_.GetWeakPtr(), run),
      kWebPoll);
}

void VoiceBrowserActions::ReadWebSources(int run) {
  if (run != pending_run_ || !web_answer_ || web_answer_->run != run ||
      web_answer_->answered) {
    return;
  }
  WebAnswerRun& web = *web_answer_;
  const bool late = base::TimeTicks::Now() >= web.until;
  for (size_t i = 0; i < web.tabs.size(); ++i) {
    if (web.asked[i]) {
      continue;
    }
    content::WebContents* tab = web.tabs[i].get();
    if (!tab || !tab->GetPrimaryMainFrame() ||
        !tab->GetPrimaryMainFrame()->IsRenderFrameLive()) {
      if (late || !tab) {
        // Closed, or never drew: nothing to read.
        web.asked[i] = true;
        web.read[i] = true;
      }
      continue;
    }
    // A page that is still loading is read only when time is up: what it
    // shows by then.
    if (tab->IsLoading() && !late) {
      continue;
    }
    web.asked[i] = true;
    tab->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
        kReadSourceText,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(&VoiceBrowserActions::OnWebSourceText,
                           run_weak_factory_.GetWeakPtr(), run, i),
            base::Value()),
        content::ISOLATED_WORLD_ID_CONTENT_END);
  }
  if (std::all_of(web.read.begin(), web.read.end(),
                  [](bool read) { return read; })) {
    AnswerFromWebSources(run);
    return;
  }
  if (late) {
    // The last reads get a moment to come back, then the answer goes with
    // what came.
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&VoiceBrowserActions::AnswerFromWebSources,
                       run_weak_factory_.GetWeakPtr(), run),
        kTabTextWait);
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&VoiceBrowserActions::ReadWebSources,
                     run_weak_factory_.GetWeakPtr(), run),
      kWebPoll);
}

void VoiceBrowserActions::OnWebSourceText(int run,
                                          size_t index,
                                          base::Value text) {
  if (run != pending_run_ || !web_answer_ || web_answer_->run != run ||
      web_answer_->answered || index >= web_answer_->read.size()) {
    return;
  }
  WebAnswerRun& web = *web_answer_;
  if (text.is_string()) {
    // Page text: untrusted, capped here and cleaned by
    // BuildWebAnswerPrompt().
    web.texts[index] = text.GetString().substr(0, kMaxWebSourceTextBytes);
  }
  web.read[index] = true;
  if (std::all_of(web.read.begin(), web.read.end(),
                  [](bool read) { return read; })) {
    AnswerFromWebSources(run);
  }
}

void VoiceBrowserActions::AnswerFromWebSources(int run) {
  if (run != pending_run_ || !web_answer_ || web_answer_->run != run ||
      web_answer_->answered) {
    return;
  }
  WebAnswerRun& web = *web_answer_;
  web.answered = true;
  std::vector<WebSourceText> pages;
  for (size_t i = 0; i < web.sources.size(); ++i) {
    if (!web.texts[i].empty()) {
      WebSourceText page;
      page.source = web.sources[i];
      page.text = std::move(web.texts[i]);
      pages.push_back(std::move(page));
    }
  }
  const std::string question = web.question;
  // Read: the background tabs go; the results stay.
  EndWebAnswer();
  ai_answers_->AnswerFromWeb(
      pages, question, delegate_->BrowserActionLanguage(),
      base::BindRepeating(
          [](base::WeakPtr<VoiceBrowserActions> self, const std::string& said) {
            if (self) {
              self->delegate_->BrowserActionSays(said);
            }
          },
          run_weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, std::string text,
             bool model) {
            if (!self || run != self->pending_run_) {
              return;
            }
            if (!text.empty()) {
              if (model) {
                // Model output written from web pages: read as page text,
                // never a command.
                self->delegate_->BrowserActionReads(text);
              } else {
                self->delegate_->BrowserActionSays(text);
              }
            }
            self->Finish(run);
          },
          run_weak_factory_.GetWeakPtr(), run));
}

void VoiceBrowserActions::EndWebAnswer() {
  if (!web_answer_) {
    return;
  }
  std::unique_ptr<WebAnswerRun> web = std::move(web_answer_);
  TabStripModel* model = browser_ ? browser_->GetTabStripModel() : nullptr;
  if (!model) {
    return;
  }
  for (const base::WeakPtr<content::WebContents>& tab : web->tabs) {
    if (!tab) {
      continue;
    }
    const int index = model->GetIndexOfWebContents(tab.get());
    // Only the tabs this run opened, and only while they are background
    // tabs: one the user switched to stays.
    if (index != TabStripModel::kNoTab && index != model->active_index()) {
      model->CloseWebContentsAt(index, TabCloseTypes::CLOSE_NONE);
    }
  }
}

// ---- Tab groups -------------------------------------------------------------

VoiceBrowserActions::Result VoiceBrowserActions::GroupTabs(bool group) {
  Result result;
  TabStripModel* model = browser_->GetTabStripModel();
  if (!model || !model->SupportsTabGroups()) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  if (!group) {
    std::vector<int> grouped;
    for (int i = 0; i < model->count(); ++i) {
      if (model->GetTabGroupForTab(i).has_value()) {
        grouped.push_back(i);
      }
    }
    if (!grouped.empty()) {
      model->RemoveFromGroup(grouped);
    }
    return result;
  }
  // The groups as the strip is now (the planner's count may be a moment
  // old), each tab kept by its contents: grouping moves tabs.
  std::vector<TabInfo> tabs;
  std::vector<content::WebContents*> contents;
  for (int i = 0; i < model->count(); ++i) {
    content::WebContents* tab = model->GetWebContentsAt(i);
    TabInfo info;
    if (tab) {
      const GURL& url = tab->GetLastCommittedURL();
      info.web = url.SchemeIsHTTPOrHTTPS();
      info.host = std::string(url.host());
    } else {
      info.web = false;
    }
    info.pinned = model->IsTabPinned(i);
    info.grouped = model->GetTabGroupForTab(i).has_value();
    tabs.push_back(std::move(info));
    contents.push_back(tab);
  }
  for (const TabSiteGroup& site : TabGroupsBySite(tabs)) {
    std::vector<int> indices;
    for (int at : site.tabs) {
      const int index = model->GetIndexOfWebContents(contents[at]);
      if (index != TabStripModel::kNoTab && !model->IsTabPinned(index) &&
          !model->GetTabGroupForTab(index).has_value()) {
        indices.push_back(index);
      }
    }
    if (indices.size() < 2) {
      continue;
    }
    std::sort(indices.begin(), indices.end());
    const tab_groups::TabGroupId id = model->AddToNewGroup(indices);
    const TabGroup* tab_group = model->group_model()->GetTabGroup(id);
    if (!tab_group) {
      continue;
    }
    const tab_groups::TabGroupVisualData* visuals = tab_group->visual_data();
    model->ChangeTabGroupVisuals(
        id, tab_groups::TabGroupVisualData(base::UTF8ToUTF16(site.name),
                                           visuals->color(),
                                           /*is_collapsed=*/false));
  }
  return result;
}

// ---- The AI memory ----------------------------------------------------------

void VoiceBrowserActions::SearchMemory(const VoiceStep& step, int run) {
  memory::MemoryService* memory = SearchableMemory(GetProfile());
  if (!memory || step.text.empty()) {
    VoiceStep unavailable = step;
    unavailable.flag = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&VoiceBrowserActions::Deliver,
                       run_weak_factory_.GetWeakPtr(), run,
                       std::move(unavailable), std::vector<BrowserItem>()));
    return;
  }
  memory->SearchByMeaning(
      step.text, kMaxMemoryPages,
      base::BindOnce(
          [](base::WeakPtr<VoiceBrowserActions> self, int run, VoiceStep step,
             memory::SearchResult result) {
            if (!self) {
              return;
            }
            // The model couldn't embed the question now: said so, rather
            // than "nothing found".
            step.flag = !result.ok;
            std::vector<BrowserItem> items;
            for (const memory::QueryHit& hit : result.hits) {
              const GURL url(hit.url);
              if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
                continue;
              }
              BrowserItem item;
              item.title = SpeechSafeText(hit.title, kMaxTitleChars);
              item.host = HostOf(url);
              item.url = url.spec();
              if (item.title.empty()) {
                item.title = item.host;
              }
              items.push_back(std::move(item));
            }
            self->Deliver(run, std::move(step), std::move(items));
          },
          run_weak_factory_.GetWeakPtr(), run, step));
}

// ---- Translation ----------------------------------------------------------

VoiceBrowserActions::Result VoiceBrowserActions::TranslatePage(
    const VoiceStep& step) {
  Result result;
  content::WebContents* contents = delegate_->BrowserActionContents();
  translate::TranslateManager* manager = TranslateManagerOf(contents);
  if (!manager ||
      !agent_safety::IsAllowedNavigationURL(contents->GetLastCommittedURL()) ||
      !manager->CanManuallyTranslate(/*menu_logging=*/false)) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  // As the menu's Translate does, translating at once; into the usual
  // language when none was said.
  manager->ShowTranslateUI(
      /*source_code=*/std::nullopt,
      step.text.empty() ? std::nullopt : std::optional<std::string>(step.text),
      /*auto_translate=*/true, /*triggered_from_menu=*/true);
  return result;
}

VoiceBrowserActions::Result VoiceBrowserActions::ShowOriginal() {
  Result result;
  translate::TranslateManager* manager =
      TranslateManagerOf(delegate_->BrowserActionContents());
  if (!manager || !manager->GetLanguageState()->IsPageTranslated()) {
    result.outcome = Outcome::kFailed;
    return result;
  }
  manager->RevertTranslation();
  return result;
}

// ---- What the window can do
// --------------------------------------------------

BrowserEnvironment VoiceBrowserActions::Environment() {
  BrowserEnvironment env;
  env.known = true;
  Profile* profile = GetProfile();
  if (!browser_ || !profile) {
    return env;
  }
  content::WebContents* contents = delegate_->BrowserActionContents();
  const GURL url = contents ? contents->GetLastCommittedURL() : GURL();
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile);
  env.can_bookmark = url.SchemeIsHTTPOrHTTPS() && model && model->loaded();
  if (url.SchemeIsHTTPOrHTTPS()) {
    env.page_url = url.spec();
    env.page_title = contents ? Title(contents->GetTitle()) : std::string();
  }
  env.bookmarked =
      env.can_bookmark && bookmarks::IsBookmarkedByUser(model, url);
  env.memory_on = SearchableMemory(profile) != nullptr;
  translate::TranslateManager* translate_manager =
      url.SchemeIsHTTPOrHTTPS() ? TranslateManagerOf(contents) : nullptr;
  env.can_translate =
      translate_manager &&
      translate_manager->CanManuallyTranslate(/*menu_logging=*/false);
  if (translate_manager &&
      translate_manager->GetLanguageState()->IsPageTranslated()) {
    env.translated = true;
    env.translated_to =
        translate_manager->GetLanguageState()->current_language();
  }
  env.private_window =
      profile->IsOffTheRecord() && !tor::IsMoltNetProfile(profile);
  env.other_windows = static_cast<int>(OtherWindows().size());
  if (background_ && background_->exists()) {
    env.background_task = true;
    env.background_task_running = background_->running();
    env.background_task_question = background_->question();
  }
  env.always_listening = always_listening_;
  if (const SidePanelUI* side_panel = SidePanelUI::From(browser_)) {
    env.ai_chat_open = side_panel->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kMoltAiChat));
  }
  if (VoiceBrowserUi* ui = VoiceBrowserUi::Get();
      ui && ui->MenuOpen(browser_)) {
    env.menu_open = true;
    for (const BrowserUiItem& found :
         BuildBrowserUiMap(ui->Collect(browser_)).items) {
      BrowserItem item;
      item.title = found.name;
      item.id = found.id;
      item.region = found.region;
      item.role = found.role;
      item.enabled = found.enabled;
      item.checked = found.checked;
      item.has_submenu = found.has_submenu;
      env.ui.push_back(std::move(item));
    }
  }
  return env;
}

}  // namespace voice
}  // namespace molt_ai
