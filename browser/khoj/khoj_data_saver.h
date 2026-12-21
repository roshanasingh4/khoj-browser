// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_DATA_SAVER_H_
#define CHROME_BROWSER_KHOJ_KHOJ_DATA_SAVER_H_

#include <cstdint>
#include <map>
#include <set>
#include <string>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "content/public/browser/global_routing_id.h"
#include "net/base/network_change_notifier.h"

class GURL;

namespace blink::web_pref {
struct WebPreferences;
}

namespace content {
class WebContents;
}

// The data meter, data budget and data saver
// (docs/adr/0027-data-saver.md). khoj://data shows and changes them.
//
// Data meter: Chromium's network service reports the bytes of every
// request it finishes (ContentBrowserClient::OnNetworkServiceDataUseUpdate,
// hooked in by patches/khoj/0020). Khoj adds them up in memory per day and
// per site (registrable domain of the page the request belongs to), split
// into mobile data (a cellular connection, or a network the system marks
// as metered) and Wi-Fi or other, and writes them to
// <user data dir>/Khoj Guardian/data-usage.json every few minutes. 31 days
// are kept, so a whole monthly plan fits. Private windows count towards the
// totals but never by site. Requests that belong to no page (downloads,
// service workers, page starts, Khoj's own update and safety checks) count
// as "other". The file covers the whole device, as the phone's data plan
// does, so it is not split by student. Nothing leaves the device and
// nothing goes to a dashboard.
//
// Data budget: an allowance per day or per month (with the day the plan
// renews). At 80% and 100% a small pop-up says so on computers, once per day
// or plan period; khoj://data and the new tab page show it everywhere.
//
// Data saver: off, on while on mobile data (the default on Android), or
// always (the default on computers is off). While it is active, Khoj turns
// on Chromium's own data saver signal (data_saver::SetEnabledByKhoj(),
// patches/khoj/0019), so pages and subresources get the "Save-Data: on"
// request header, navigator.connection.saveData is true and Chromium does
// not preload pages; media needs a tap on each player to play with sound
// (autoplay policy kUserGestureRequired); and, with "Fewer images", images
// on http and https pages load only for the sites the user chose.
namespace khoj {

// chrome://data, shown as khoj://data.
inline constexpr char kDataHost[] = "data";

// At these shares of the budget a notice is shown.
inline constexpr int kDataNoticePercentFirst = 80;
inline constexpr int kDataNoticePercentFull = 100;

enum class DataSaverMode {
  kOff,
  kOnMobileData,
  kAlways,
};

enum class DataBudgetPeriod {
  kNone,
  kDaily,
  kMonthly,
};

struct DataSaverSettings {
  DataSaverSettings();
  DataSaverSettings(const DataSaverSettings&);
  DataSaverSettings& operator=(const DataSaverSettings&);
  ~DataSaverSettings();

  // On mobile data on Android, off on computers.
  DataSaverMode mode;
  bool fewer_images = false;
  // Registrable domains (example.com) that show images with "Fewer images".
  std::set<std::string> image_sites;
  DataBudgetPeriod budget = DataBudgetPeriod::kNone;
  // The allowance per day or per plan period, in megabytes (1 MB is
  // 1,000,000 bytes, as phone plans count).
  int budget_mb = 1500;
  // The day of the month a monthly plan renews (1 to 31; the last day of
  // shorter months).
  int renew_day = 1;
  // Counts Wi-Fi and other data towards the budget too, for computers on a
  // phone's hotspot that the system does not mark as metered.
  bool budget_counts_all = false;
};

// One per browser process (khoj_services.h). UI thread only.
class DataSaver : public net::NetworkChangeNotifier::NetworkChangeObserver,
                  public net::NetworkChangeNotifier::ConnectionCostObserver {
 public:
  DataSaver();
  DataSaver(const DataSaver&) = delete;
  DataSaver& operator=(const DataSaver&) = delete;
  ~DataSaver() override;

  // Reads data-usage.json, watches the network and turns on the network
  // service's byte counts.
  void Start();
  // Writes what changed (finishes before shutdown).
  void Flush();

  // True while data saver is active: "Always", or "On when on mobile data"
  // on mobile data.
  bool active() const { return active_; }
  bool on_mobile_data() const { return on_mobile_; }

  // From ChromeContentBrowserClient::OnNetworkServiceDataUseUpdate: the
  // bytes of one finished request, and the frame it belongs to (empty for
  // requests that belong to no page).
  void OnDataUse(content::GlobalRenderFrameHostId frame,
                 uint64_t received_bytes,
                 uint64_t sent_bytes);

  // True if "Fewer images" applies to the page at `url` now: data saver is
  // active, the page is http or https (or not loaded yet), its site does
  // not show images, and no exam is running (exam questions can be
  // pictures).
  bool ShouldHoldImages(const GURL& url) const;

  // Everything khoj://data shows (see GetUsage() in khoj_data_saver.cc).
  base::DictValue GetUsage();
  // The short state for the new tab page: "active", "reason" ("mobile",
  // "always", "off"), "notice" ("", "day80", "day100", "cycle80",
  // "cycle100") and "percent".
  base::DictValue GetStatus();

  // Replaces the settings with the ones in `dict` (as GetUsage()'s
  // "settings"). Returns false if a value is not valid.
  bool SetSettings(const base::DictValue& dict);
  // Shows or holds images on `site` (a host or registrable domain) with
  // "Fewer images". Returns false for something that is not a site.
  bool SetSiteImages(const std::string& site, bool show);
  // Deletes the whole meter (the settings stay).
  void ClearUsage();
  // Forgets which sites used data, keeping the totals (students switching
  // with "clear history", khoj_students.h).
  void ForgetSites();

 private:
  struct Bytes {
    int64_t mobile = 0;
    int64_t other = 0;
    int64_t total() const { return mobile + other; }
  };
  struct Day {
    Day();
    Day(const Day&);
    Day& operator=(const Day&);
    ~Day();
    Bytes total;
    // Private windows: in the totals, never by site.
    Bytes private_windows;
    // By registrable domain; "" for requests that belong to no page.
    std::map<std::string, Bytes> sites;
  };
  struct Notices {
    // The date or plan start a notice was last shown for.
    std::string day_first;
    std::string day_full;
    std::string cycle_first;
    std::string cycle_full;
  };

  // net::NetworkChangeNotifier::NetworkChangeObserver:
  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType type) override;
  // net::NetworkChangeNotifier::ConnectionCostObserver:
  void OnConnectionCostChanged(
      net::NetworkChangeNotifier::ConnectionCost cost) override;

  void OnFileRead(base::DictValue data);
  // Works out whether data saver is active and, if that changed, tells
  // Chromium and every page.
  void UpdateActive();
  // Sends new web preferences (autoplay, images, Save-Data) to every page.
  void RefreshPages();
  // Today's date, checked at most every 30 seconds.
  const std::string& Today();
  // Drops days older than the meter keeps.
  void Prune();
  // The first day of the current plan period (YYYY-MM-DD), for a monthly
  // budget.
  std::string CycleStart() const;
  std::string CycleEnd() const;
  int64_t BudgetBytes() const;
  // The bytes that count towards the budget today and this plan period.
  int64_t CountedToday();
  int64_t CountedCycle();
  int64_t Counted(const Bytes& bytes) const;
  // Shows a notice when a budget share is newly reached. `frame` picks the
  // profile for the pop-up.
  void CheckBudget(content::GlobalRenderFrameHostId frame);
  void ShowNotice(content::GlobalRenderFrameHostId frame,
                  bool full,
                  bool daily,
                  int64_t used,
                  int64_t budget);
  // The notice for GetStatus() and GetUsage(): "", "day80" and so on.
  std::string CurrentNotice();
  base::DictValue SettingsDict() const;
  // Sets the settings from `dict` if every value is valid.
  bool SetSettingsInternal(const base::DictValue& dict);
  base::DictValue Serialize() const;
  void MarkDirty();

  const base::FilePath file_;
  scoped_refptr<base::SequencedTaskRunner> file_runner_;
  base::RepeatingTimer save_timer_;

  bool loaded_ = false;
  bool dirty_ = false;
  int ticks_since_write_ = 0;
  DataSaverSettings settings_;
  Notices notices_;
  std::map<std::string, Day> days_;

  bool on_mobile_ = false;
  bool active_ = false;
  std::string today_;
  base::TimeTicks today_checked_;
  // The bytes counted towards a monthly budget in this plan period, or -1
  // until worked out again.
  int64_t cycle_counted_ = -1;
  base::WeakPtrFactory<DataSaver> weak_factory_{this};
};

// The default mode for this platform.
DataSaverMode DefaultDataSaverMode();

// Hooks in ChromeContentBrowserClient (patches/khoj/0020). They do nothing
// before StartServices() and after StopServices().
//
// The bytes of a finished request (OnNetworkServiceDataUseUpdate).
void OnNetworkDataUse(content::GlobalRenderFrameHostId frame,
                      uint64_t received_bytes,
                      uint64_t sent_bytes);
// Adjusts autoplay and images for data saver in `web_prefs` for
// `contents`.
// Returns true if a value changed. Called at the end of
// OverrideWebPreferences and OverrideWebPreferencesAfterNavigation.
bool UpdateWebPreferencesForDataSaver(
    content::WebContents* contents,
    blink::web_pref::WebPreferences* web_prefs);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_DATA_SAVER_H_
