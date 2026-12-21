// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_READING_H_
#define CHROME_BROWSER_KHOJ_KHOJ_READING_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"

namespace content {
class BrowserContext;
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

// Reading and accessibility settings (docs/adr/0028-reading-and-
// accessibility.md, khoj://reading).
//
// Each student chooses, for themselves and without a PIN, how web pages
// look while they use Khoj: more space between letters, words and lines,
// larger text, a soft colour tint, more contrast, a reading ruler and a
// clear focus ring. The settings apply to normal browsing, on every site,
// not in a separate mode. They keep applying during exams and class
// sessions: they are accommodations.
//
// Kept in <user data dir>/Khoj Guardian/reading.json, one entry per
// student (khoj_students.h), or one for the device when there are no
// students. As with learning time, the first student takes over the
// device's entry. While nobody has picked their name, or the guardian uses
// Khoj, pages are shown as normal. The settings can reveal a disability, so
// they are never synced, never sent to a dashboard and never shown to
// guardians in summaries; they are deleted with the student.
//
// How they reach web pages (ReadingTabHelper below):
//  - text size: the default page zoom of the tab's browser context
//    (content::HostZoomMap), set in memory only, so the user's own zoom
//    settings are not overwritten and come back when the student chooses
//    "Default";
//  - everything else: webui/reading/reading_page_script.js, run in an
//    isolated world of each http, https and file frame when its document
//    has loaded (WebContentsObserver::DOMContentLoaded) and when the
//    settings change. It adds one constructed style sheet and, in the top
//    frame, one layer for the tint and the ruler. Page scripts cannot see
//    it, and it does not depend on the page's Content Security Policy.
// Khoj's own pages read the spacing and focus settings when they open
// (khoj_ui.cc, webui/shared/khoj_settings.js).
namespace khoj {

// chrome://reading, shown as khoj://reading.
inline constexpr char kReadingHost[] = "reading";
inline constexpr char kReadingURL[] = "chrome://reading/";

enum class TextSpacing { kNormal, kMore, kMost };
enum class TextSize { kDefault, kLarger, kLargest };
enum class ColorTint { kNone, kCream, kBlue, kGreen, kYellow };

struct ReadingSettings {
  TextSpacing spacing = TextSpacing::kNormal;
  TextSize size = TextSize::kDefault;
  ColorTint tint = ColorTint::kNone;
  // A contrast filter on web pages.
  bool high_contrast = false;
  // A band that follows the pointer or keyboard focus and shades the rest.
  bool ruler = false;
  // A large two-colour focus ring.
  bool focus_ring = false;

  bool IsDefault() const;
  // True if any part needs the page script.
  bool NeedsPageScript() const;
  friend bool operator==(const ReadingSettings&,
                         const ReadingSettings&) = default;
};

// {spacing: "normal"|"more"|"most", size: "default"|"larger"|"largest",
//  tint: "none"|"cream"|"blue"|"green"|"yellow", contrast, ruler, focus}.
// Unknown values read as the default.
base::DictValue ReadingSettingsToDict(const ReadingSettings& settings);
ReadingSettings ReadingSettingsFromDict(const base::DictValue& dict);

// The page zoom factor for a text size: 1.0, 1.25 or 1.5.
double ReadingZoomFactor(TextSize size);
// The class names Khoj's own pages put on their root element:
// "khoj-spacing-more", "khoj-spacing-most", "khoj-focus-ring".
std::string ReadingPageClasses(const ReadingSettings& settings);

// The key of a learner's entry in reading.json: "device" for the device
// and for the student who took over the device's data (legacy), else the
// student's id.
std::string ReadingKey(std::string_view student_id, bool legacy);

class ReadingTabHelper;

// One per browser process (GetReading()). UI thread only.
class Reading {
 public:
  Reading();
  Reading(const Reading&) = delete;
  Reading& operator=(const Reading&) = delete;
  ~Reading();

  // Reads reading.json.
  void Start();
  bool loaded() const { return loaded_; }
  void WhenLoaded(base::OnceClosure callback);

  // What applies to web pages now: the active learner's settings, or the
  // defaults while nobody (or the guardian) is using Khoj or before the
  // file is read.
  const ReadingSettings& current() const { return current_; }

  // A learner's settings, by ReadingKey().
  ReadingSettings Get(const std::string& key) const;
  void Set(const std::string& key, const ReadingSettings& settings);
  // Deletes a removed student's settings, by ReadingKey().
  void Forget(const std::string& key);
  // Called by Students when the active learner or the list changes.
  void OnStudentsChanged();

  void AddTab(ReadingTabHelper* tab);
  void RemoveTab(ReadingTabHelper* tab);

 private:
  void OnLoaded(std::map<std::string, ReadingSettings> entries);
  void Save();
  // Works out current() and passes it to every tab if it changed.
  void Apply();

  bool loaded_ = false;
  std::map<std::string, ReadingSettings> entries_;
  ReadingSettings current_;
  std::vector<base::OnceClosure> waiting_;
  base::flat_set<raw_ptr<ReadingTabHelper>> tabs_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::WeakPtrFactory<Reading> weak_factory_{this};
};

// Never null: created and loading on first use.
Reading* GetReading();

// Applies the reading settings to one tab's pages. Created for every
// WebContents with its first navigation (SafetyThrottle::MaybeCreateAndAdd
// calls MaybeAttach).
class ReadingTabHelper
    : public content::WebContentsObserver,
      public content::WebContentsUserData<ReadingTabHelper> {
 public:
  static void MaybeAttach(content::WebContents* web_contents);

  ReadingTabHelper(const ReadingTabHelper&) = delete;
  ReadingTabHelper& operator=(const ReadingTabHelper&) = delete;
  ~ReadingTabHelper() override;

  // Applies `settings` to every frame of the page on screen and to the
  // zoom of the tab's browser context.
  void Apply(const ReadingSettings& settings);

  // content::WebContentsObserver:
  void DOMContentLoaded(content::RenderFrameHost* render_frame_host) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void WebContentsDestroyed() override;

 private:
  friend class content::WebContentsUserData<ReadingTabHelper>;
  explicit ReadingTabHelper(content::WebContents* web_contents);

  // Runs the page script in `frame` if it shows a web page.
  void ApplyToFrame(content::RenderFrameHost* frame,
                    const ReadingSettings& settings);
  void ApplyToPage(const ReadingSettings& settings);

  // The page script has run in this WebContents, so later changes, back to
  // the defaults too, must reach its frames.
  bool script_used_ = false;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// Sets the default page zoom of `context` for `size`, or puts back the
// zoom it had before Khoj changed it for kDefault. In memory only.
void ApplyReadingZoom(content::BrowserContext* context, TextSize size);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_READING_H_
