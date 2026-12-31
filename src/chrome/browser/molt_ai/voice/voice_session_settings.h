// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Voice mode's settings (docs/VOICE_COMMANDS.md, "Turning voice mode on"),
// kept with MoltBrowser's other settings in ~/.moltbrowser/settings.json:
//
//   "voice_mode"              start listening with the browser (and the
//                             settings switch turns listening on and off
//                             now); default false
//   "voice_always_listening"  every utterance is a command, no wake phrase
//                             needed; default false
//   "voice_say_word_aloud"    say the voice gesture's confirmation word
//                             aloud even when another program could hear
//                             it (TOUCHLESS_BROWSING.md §7.3, "The word's
//                             channel"); default false: it is then said
//                             only where nothing else can hear it, and
//                             otherwise shown
//   "voice_control_other_apps" voice commands act in the app in front when
//                             it isn't the browser (DESKTOP_CONTROL.md):
//                             reading its window through the system's
//                             accessibility interface and pressing and
//                             typing in it; default false. macOS only so far
//
// molt://ai-settings ("Voice mode", behind chrome://flags/#molt-voice-mode)
// changes them; voice_session.h reads them.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_SESSION_SETTINGS_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_SESSION_SETTINGS_H_

namespace molt_ai {
namespace voice {

inline constexpr char kVoiceModeSettingsKey[] = "voice_mode";
inline constexpr char kVoiceAlwaysListeningSettingsKey[] =
    "voice_always_listening";
inline constexpr char kVoiceSayWordAloudSettingsKey[] = "voice_say_word_aloud";
inline constexpr char kVoiceControlOtherAppsSettingsKey[] =
    "voice_control_other_apps";

struct VoiceModeSettings {
  bool start_with_browser = false;
  bool always_listening = false;
  bool say_word_aloud = false;
  bool control_other_apps = false;

  friend bool operator==(const VoiceModeSettings&,
                         const VoiceModeSettings&) = default;
};

// Blocking (file I/O). The defaults when settings.json is missing or isn't
// a JSON object. Best on MoltSettingsFileTaskRunner()
// (common/molt_settings_file.h), which sees every change posted before.
VoiceModeSettings ReadVoiceModeSettings();

// Blocking (file I/O), on MoltSettingsFileTaskRunner() only. Sets the four
// keys and keeps every other one, atomically. False, and nothing written, if
// settings.json exists but isn't a JSON object (it is left for the user to
// fix), or if it can't be written.
bool WriteVoiceModeSettings(const VoiceModeSettings& settings);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_SESSION_SETTINGS_H_
