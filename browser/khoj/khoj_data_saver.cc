// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_data_saver.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/data_saver/data_saver.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_iterator.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "ui/base/models/image_model.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#endif

namespace khoj {

namespace {

constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 1024 * 1024;
constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("data-usage.json");

// 31 days, so a whole monthly plan period fits; khoj://data shows 30.
constexpr int kKeepDays = 31;
constexpr int kShownDays = 30;
// Sites kept per day; the rest are added up as "other sites".
constexpr size_t kMaxSitesPerDay = 40;
// Sites shown on khoj://data.
constexpr size_t kTopSites = 20;
constexpr size_t kMaxImageSites = 200;
constexpr int kMaxBudgetMb = 10 * 1000 * 1000;  // 10 TB.

// The network service is reminded every minute to send its byte counts
// (Chromium's task manager turns them off when it closes, and a restarted
// network service starts without them). Changes are written every 3 minutes.
constexpr base::TimeDelta kTimerInterval = base::Minutes(1);
constexpr int kWriteEveryTicks = 3;

// Keys of data-usage.json for requests that belong to no page and for the
// sites beyond kMaxSitesPerDay.
constexpr char kNoPage[] = "";
constexpr char kOtherSites[] = "*";

#if !BUILDFLAG(IS_ANDROID)
constexpr char kNoticeId[] = "khoj.data_saver.budget";
#endif

const char* ModeName(DataSaverMode mode) {
  switch (mode) {
    case DataSaverMode::kOff:
      return "off";
    case DataSaverMode::kOnMobileData:
      return "mobile";
    case DataSaverMode::kAlways:
      return "always";
  }
  return "off";
}

std::optional<DataSaverMode> ModeFromName(std::string_view name) {
  if (name == "off") {
    return DataSaverMode::kOff;
  }
  if (name == "mobile") {
    return DataSaverMode::kOnMobileData;
  }
  if (name == "always") {
    return DataSaverMode::kAlways;
  }
  return std::nullopt;
}

const char* PeriodName(DataBudgetPeriod period) {
  switch (period) {
    case DataBudgetPeriod::kNone:
      return "none";
    case DataBudgetPeriod::kDaily:
      return "daily";
    case DataBudgetPeriod::kMonthly:
      return "monthly";
  }
  return "none";
}

std::optional<DataBudgetPeriod> PeriodFromName(std::string_view name) {
  if (name == "none") {
    return DataBudgetPeriod::kNone;
  }
  if (name == "daily") {
    return DataBudgetPeriod::kDaily;
  }
  if (name == "monthly") {
    return DataBudgetPeriod::kMonthly;
  }
  return std::nullopt;
}

// The registrable domain of an http or https page (example.com for
// www.example.com), or its host for addresses without one (an IP address,
// localhost). Empty for other pages.
std::string SiteOf(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return std::string();
  }
  std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  return domain.empty() ? std::string(url.host()) : domain;
}

// A site typed on khoj://data: a host, a registrable domain or an address.
std::string SiteFromInput(const std::string& input) {
  std::string text(base::TrimWhitespaceASCII(input, base::TRIM_ALL));
  if (text.empty() || text.size() > 253) {
    return std::string();
  }
  GURL url(text.find("://") == std::string::npos ? "https://" + text : text);
  return SiteOf(url);
}

int DaysInMonth(int year, int month) {
  static constexpr std::array<int, 12> kDays = {31, 28, 31, 30, 31, 30,
                                                31, 31, 30, 31, 30, 31};
  if (month == 2) {
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return leap ? 29 : 28;
  }
  return kDays[month - 1];
}

struct PlanDate {
  int year = 0;
  int month = 0;
  int day = 0;
};

// The first day of the plan period that includes today, for a plan that
// renews on `renew_day` of each month (the last day of shorter months).
PlanDate PlanStart(int renew_day) {
  base::Time::Exploded now;
  base::Time::Now().LocalExplode(&now);
  PlanDate start{now.year, now.month,
                 std::min(renew_day, DaysInMonth(now.year, now.month))};
  if (now.day_of_month < start.day) {
    // The plan renewed last month.
    if (--start.month == 0) {
      start.month = 12;
      --start.year;
    }
    start.day = std::min(renew_day, DaysInMonth(start.year, start.month));
  }
  return start;
}

std::string DateString(int year, int month, int day) {
  return base::StringPrintf("%04d-%02d-%02d", year, month, day);
}

base::Value BytesValue(int64_t bytes) {
  // Doubles hold whole numbers exactly up to 2^53 bytes.
  return base::Value(static_cast<double>(bytes));
}

int64_t BytesFrom(const base::Value* value) {
  if (!value) {
    return 0;
  }
  std::optional<double> number = value->GetIfDouble();
  if (!number || *number < 0) {
    return 0;
  }
  return static_cast<int64_t>(std::min(*number, 9.0e15));
}

// File functions: run on the file sequence only.

base::DictValue ReadFile(base::FilePath file) {
  std::string json;
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return base::DictValue();
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return base::DictValue();
  }
  return std::move(*dict);
}

void WriteFile(base::FilePath file, base::DictValue data) {
  if (file.empty()) {
    return;
  }
  std::optional<std::string> json = base::WriteJson(data);
  if (json && base::CreateDirectory(file.DirName())) {
    base::ImportantFileWriter::WriteFileAtomically(file, *json);
  }
}

#if !BUILDFLAG(IS_ANDROID)
// "412 MB" or "1.2 GB", counted as phone plans count (1 GB is 1000 MB).
std::u16string FormatData(int64_t bytes) {
  const double mb = static_cast<double>(bytes) / 1e6;
  if (mb < 1000) {
    return base::UTF8ToUTF16(base::StringPrintf("%.0f MB", mb));
  }
  return base::UTF8ToUTF16(base::StringPrintf("%.1f GB", mb / 1000));
}
#endif

void EnableNetworkDataUse() {
  content::GetNetworkService()->EnableDataUseUpdates(true);
}

}  // namespace

DataSaverMode DefaultDataSaverMode() {
#if BUILDFLAG(IS_ANDROID)
  return DataSaverMode::kOnMobileData;
#else
  return DataSaverMode::kOff;
#endif
}

DataSaverSettings::DataSaverSettings() : mode(DefaultDataSaverMode()) {}
DataSaverSettings::DataSaverSettings(const DataSaverSettings&) = default;
DataSaverSettings& DataSaverSettings::operator=(const DataSaverSettings&) =
    default;
DataSaverSettings::~DataSaverSettings() = default;

DataSaver::Day::Day() = default;
DataSaver::Day::Day(const Day&) = default;
DataSaver::Day& DataSaver::Day::operator=(const Day&) = default;
DataSaver::Day::~Day() = default;

DataSaver::DataSaver()
    : file_(GuardianDir().empty() ? base::FilePath()
                                  : GuardianDir().Append(kFileName)),
      file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

DataSaver::~DataSaver() {
  net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
  net::NetworkChangeNotifier::RemoveConnectionCostObserver(this);
}

void DataSaver::Start() {
  net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
  net::NetworkChangeNotifier::AddConnectionCostObserver(this);
  // The platform's default mode applies until the file is read.
  UpdateActive();
  EnableNetworkDataUse();
  save_timer_.Start(FROM_HERE, kTimerInterval,
                    base::BindRepeating(
                        [](DataSaver* saver) {
                          EnableNetworkDataUse();
                          if (saver->dirty_ &&
                              ++saver->ticks_since_write_ >= kWriteEveryTicks) {
                            saver->Flush();
                          }
                        },
                        base::Unretained(this)));
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadFile, file_),
      base::BindOnce(&DataSaver::OnFileRead, weak_factory_.GetWeakPtr()));
}

void DataSaver::OnFileRead(base::DictValue data) {
  if (const base::DictValue* settings = data.FindDict("settings")) {
    // Values that are not valid keep their defaults.
    base::DictValue valid = SettingsDict();
    valid.Merge(settings->Clone());
    if (!SetSettingsInternal(valid)) {
      SetSettingsInternal(SettingsDict());
    }
    if (const base::ListValue* sites = settings->FindList("imageSites")) {
      for (const base::Value& site : *sites) {
        if (site.is_string() && settings_.image_sites.size() < kMaxImageSites) {
          const std::string clean = SiteFromInput(site.GetString());
          if (!clean.empty()) {
            settings_.image_sites.insert(clean);
          }
        }
      }
    }
  }
  if (const base::DictValue* notices = data.FindDict("notices")) {
    auto read = [notices](const char* key) {
      const std::string* value = notices->FindString(key);
      return value ? *value : std::string();
    };
    notices_.day_first = read("day80");
    notices_.day_full = read("day100");
    notices_.cycle_first = read("cycle80");
    notices_.cycle_full = read("cycle100");
  }
  // Bytes counted before the file was read are added to the file's.
  if (const base::DictValue* days = data.FindDict("days")) {
    for (const auto [date, value] : *days) {
      const base::DictValue* dict = value.GetIfDict();
      if (!dict || date.size() != 10) {
        continue;
      }
      Day& day = days_[date];
      day.total.mobile += BytesFrom(dict->Find("m"));
      day.total.other += BytesFrom(dict->Find("o"));
      day.private_windows.mobile += BytesFrom(dict->Find("pm"));
      day.private_windows.other += BytesFrom(dict->Find("po"));
      if (const base::DictValue* sites = dict->FindDict("sites")) {
        for (const auto [site, pair] : *sites) {
          const base::ListValue* list = pair.GetIfList();
          if (!list || list->size() != 2) {
            continue;
          }
          Bytes& bytes = day.sites[site];
          bytes.mobile += BytesFrom(&(*list)[0]);
          bytes.other += BytesFrom(&(*list)[1]);
        }
      }
    }
  }
  loaded_ = true;
  cycle_counted_ = -1;
  Prune();
  UpdateActive();
  RefreshPages();
}

void DataSaver::Flush() {
  if (!dirty_ || !loaded_) {
    return;
  }
  dirty_ = false;
  ticks_since_write_ = 0;
  file_runner_->PostTask(FROM_HERE,
                         base::BindOnce(&WriteFile, file_, Serialize()));
}

void DataSaver::MarkDirty() {
  dirty_ = true;
}

void DataSaver::OnNetworkChanged(
    net::NetworkChangeNotifier::ConnectionType type) {
  UpdateActive();
}

void DataSaver::OnConnectionCostChanged(
    net::NetworkChangeNotifier::ConnectionCost cost) {
  UpdateActive();
}

void DataSaver::UpdateActive() {
  // Mobile data: a cellular connection, or one the system marks as metered
  // (Android and Windows know this, for example for a phone's hotspot;
  // macOS and Linux only report cellular connections, which computers
  // rarely have).
  on_mobile_ =
      net::NetworkChangeNotifier::GetConnectionCost() ==
          net::NetworkChangeNotifier::CONNECTION_COST_METERED ||
      net::NetworkChangeNotifier::IsConnectionCellular(
          net::NetworkChangeNotifier::GetConnectionType());
  const bool active =
      settings_.mode == DataSaverMode::kAlways ||
      (settings_.mode == DataSaverMode::kOnMobileData && on_mobile_);
  if (active == active_) {
    return;
  }
  active_ = active;
  // Save-Data, navigator.connection.saveData and no preloading, through
  // Chromium's own data saver signal (patches/khoj/0019).
  data_saver::SetEnabledByKhoj(active_);
  RefreshPages();
}

void DataSaver::RefreshPages() {
  // Every page's web preferences are worked out again, through
  // UpdateWebPreferencesForDataSaver() and Chromium's data saver signal.
  std::set<content::WebContents*> seen;
  std::unique_ptr<content::RenderWidgetHostIterator> widgets =
      content::RenderWidgetHost::GetRenderWidgetHosts();
  while (content::RenderWidgetHost* widget = widgets->GetNextHost()) {
    content::RenderViewHost* view = content::RenderViewHost::From(widget);
    content::WebContents* contents =
        view ? content::WebContents::FromRenderViewHost(view) : nullptr;
    if (contents && seen.insert(contents).second) {
      contents->OnWebPreferencesChanged();
    }
  }
}

const std::string& DataSaver::Today() {
  const base::TimeTicks now = base::TimeTicks::Now();
  if (today_.empty() || now - today_checked_ > base::Seconds(30)) {
    today_checked_ = now;
    std::string today = LocalDateString(base::Time::Now());
    if (today != today_) {
      today_ = std::move(today);
      cycle_counted_ = -1;
      Prune();
    }
  }
  return today_;
}

void DataSaver::Prune() {
  const std::string oldest =
      LocalDateString(base::Time::Now() - base::Days(kKeepDays - 1));
  std::erase_if(days_, [&oldest](const auto& entry) {
    return entry.first < oldest;
  });
}

void DataSaver::OnDataUse(content::GlobalRenderFrameHostId frame,
                          uint64_t received_bytes,
                          uint64_t sent_bytes) {
  const int64_t bytes = static_cast<int64_t>(
      std::min<uint64_t>(received_bytes + sent_bytes, 1ull << 40));
  if (bytes <= 0) {
    return;
  }
  Day& day = days_[Today()];
  auto add = [this, bytes](Bytes& to) {
    (on_mobile_ ? to.mobile : to.other) += bytes;
  };
  add(day.total);
  content::RenderFrameHost* host =
      frame ? content::RenderFrameHost::FromID(frame) : nullptr;
  if (host && host->GetBrowserContext()->IsOffTheRecord()) {
    // Private windows count, but which sites they used is never kept.
    add(day.private_windows);
  } else {
    // The page the request belongs to, also for its frames and pictures
    // from other sites. Requests that belong to no page count as such.
    add(day.sites[host ? SiteOf(host->GetOutermostMainFrame()
                                    ->GetLastCommittedURL())
                       : std::string(kNoPage)]);
  }
  MarkDirty();
  if (cycle_counted_ >= 0 && (on_mobile_ || settings_.budget_counts_all)) {
    cycle_counted_ += bytes;
  }
  if (loaded_ && settings_.budget != DataBudgetPeriod::kNone) {
    CheckBudget(frame);
  }
}

bool DataSaver::ShouldHoldImages(const GURL& url) const {
  if (!active_ || !settings_.fewer_images) {
    return false;
  }
  // Exam questions can be pictures; data saver itself stays on.
  if (GetExamMode()->active()) {
    return false;
  }
  // Khoj's own pages and other internal pages always show images. A page
  // that is not loaded yet is treated as a web page.
  if (!url.is_empty() && !url.SchemeIsHTTPOrHTTPS() && !url.IsAboutBlank()) {
    return false;
  }
  const std::string site = SiteOf(url);
  return site.empty() || !settings_.image_sites.contains(site);
}

std::string DataSaver::CycleStart() const {
  const PlanDate start = PlanStart(settings_.renew_day);
  return DateString(start.year, start.month, start.day);
}

std::string DataSaver::CycleEnd() const {
  // The day before the next renewal.
  PlanDate start = PlanStart(settings_.renew_day);
  int year = start.year;
  int month = start.month + 1;
  if (month == 13) {
    month = 1;
    ++year;
  }
  const int next = std::min(settings_.renew_day, DaysInMonth(year, month));
  if (next > 1) {
    return DateString(year, month, next - 1);
  }
  // Renews on the 1st: the period ends on the last day of its own month.
  return DateString(start.year, start.month,
                    DaysInMonth(start.year, start.month));
}

int64_t DataSaver::BudgetBytes() const {
  return static_cast<int64_t>(settings_.budget_mb) * 1000 * 1000;
}

int64_t DataSaver::Counted(const Bytes& bytes) const {
  return settings_.budget_counts_all ? bytes.total() : bytes.mobile;
}

int64_t DataSaver::CountedToday() {
  auto it = days_.find(Today());
  return it == days_.end() ? 0 : Counted(it->second.total);
}

int64_t DataSaver::CountedCycle() {
  Today();  // Starts a new day's period if the date changed.
  if (cycle_counted_ < 0) {
    const std::string start = CycleStart();
    cycle_counted_ = 0;
    for (const auto& [date, day] : days_) {
      if (date >= start) {
        cycle_counted_ += Counted(day.total);
      }
    }
  }
  return cycle_counted_;
}

std::string DataSaver::CurrentNotice() {
  const int64_t budget = BudgetBytes();
  if (budget <= 0) {
    return std::string();
  }
  switch (settings_.budget) {
    case DataBudgetPeriod::kNone:
      return std::string();
    case DataBudgetPeriod::kDaily: {
      const int64_t used = CountedToday();
      return used >= budget                                ? "day100"
             : used * 100 >= budget * kDataNoticePercentFirst ? "day80"
                                                            : "";
    }
    case DataBudgetPeriod::kMonthly: {
      const int64_t used = CountedCycle();
      return used >= budget                                ? "cycle100"
             : used * 100 >= budget * kDataNoticePercentFirst ? "cycle80"
                                                            : "";
    }
  }
  return std::string();
}

void DataSaver::CheckBudget(content::GlobalRenderFrameHostId frame) {
  const std::string notice = CurrentNotice();
  if (notice.empty()) {
    return;
  }
  const bool daily = settings_.budget == DataBudgetPeriod::kDaily;
  const bool full = notice.ends_with("100");
  const std::string key = daily ? Today() : CycleStart();
  std::string& shown = daily ? (full ? notices_.day_full : notices_.day_first)
                             : (full ? notices_.cycle_full
                                     : notices_.cycle_first);
  if (shown == key) {
    return;
  }
  // The pop-up needs the profile of a page; requests that belong to no
  // page wait for the next one that does.
  content::RenderFrameHost* host =
      frame ? content::RenderFrameHost::FromID(frame) : nullptr;
  if (!host) {
    return;
  }
  shown = key;
  // Reaching 100% first also covers 80%.
  if (full) {
    (daily ? notices_.day_first : notices_.cycle_first) = key;
  }
  MarkDirty();
  ShowNotice(frame, full, daily, daily ? CountedToday() : CountedCycle(),
             BudgetBytes());
}

void DataSaver::ShowNotice(content::GlobalRenderFrameHostId frame,
                           bool full,
                           bool daily,
                           int64_t used,
                           int64_t budget) {
#if BUILDFLAG(IS_ANDROID)
  // Android shows Chromium's transient notifications nowhere, and its
  // Messages UI would need a patch (as for the time limit, ADR 0022); the
  // notice is on khoj://data.
  return;
#else
  content::RenderFrameHost* host = content::RenderFrameHost::FromID(frame);
  Profile* profile =
      host ? Profile::FromBrowserContext(host->GetBrowserContext()) : nullptr;
  NotificationDisplayService* service =
      profile ? NotificationDisplayServiceFactory::GetForProfile(
                    profile->GetOriginalProfile())
              : nullptr;
  if (!service) {
    return;
  }
  // The same small Chromium pop-up as the time limit's heads-up: it needs no
  // permission, does not cover the page and closes by itself.
  const std::map<std::string, std::string> strings =
      LocalizedStrings(kBrowserStrings);
  const char* title = daily ? (full ? "dataNoticeDayFullTitle"
                                    : "dataNoticeDayTitle")
                            : (full ? "dataNoticeCycleFullTitle"
                                    : "dataNoticeCycleTitle");
  const std::u16string text = base::ReplaceStringPlaceholders(
      base::UTF8ToUTF16(strings.at("dataNoticeText")),
      std::vector<std::u16string>{FormatData(used), FormatData(budget)},
      nullptr);
  message_center::RichNotificationData data;
  data.silent = true;
  message_center::Notification notification(
      message_center::NOTIFICATION_TYPE_SIMPLE, kNoticeId,
      base::UTF8ToUTF16(strings.at(title)), text, ui::ImageModel(),
      base::UTF8ToUTF16(strings.at("toolbarButton")), GURL(),
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 kNoticeId),
      data,
      base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
          base::RepeatingClosure(base::DoNothing())));
  service->Display(NotificationHandler::Type::TRANSIENT, notification,
                   /*metadata=*/nullptr);
#endif
}

base::DictValue DataSaver::SettingsDict() const {
  base::DictValue dict;
  dict.Set("mode", ModeName(settings_.mode));
  dict.Set("fewerImages", settings_.fewer_images);
  dict.Set("budget", PeriodName(settings_.budget));
  dict.Set("budgetMB", settings_.budget_mb);
  dict.Set("renewDay", settings_.renew_day);
  dict.Set("countAll", settings_.budget_counts_all);
  return dict;
}

bool DataSaver::SetSettingsInternal(const base::DictValue& dict) {
  const std::string* mode_name = dict.FindString("mode");
  const std::string* period_name = dict.FindString("budget");
  const std::optional<DataSaverMode> mode =
      mode_name ? ModeFromName(*mode_name) : std::nullopt;
  const std::optional<DataBudgetPeriod> period =
      period_name ? PeriodFromName(*period_name) : std::nullopt;
  const std::optional<bool> fewer_images = dict.FindBool("fewerImages");
  const std::optional<int> budget_mb = dict.FindInt("budgetMB");
  const std::optional<int> renew_day = dict.FindInt("renewDay");
  const std::optional<bool> count_all = dict.FindBool("countAll");
  if (!mode || !period || !fewer_images || !budget_mb || *budget_mb < 1 ||
      *budget_mb > kMaxBudgetMb || !renew_day || *renew_day < 1 ||
      *renew_day > 31 || !count_all) {
    return false;
  }
  settings_.mode = *mode;
  settings_.budget = *period;
  settings_.fewer_images = *fewer_images;
  settings_.budget_mb = *budget_mb;
  settings_.renew_day = *renew_day;
  settings_.budget_counts_all = *count_all;
  cycle_counted_ = -1;
  return true;
}

bool DataSaver::SetSettings(const base::DictValue& dict) {
  const bool images_before = settings_.fewer_images;
  if (!SetSettingsInternal(dict)) {
    return false;
  }
  MarkDirty();
  Flush();
  const bool was_active = active_;
  UpdateActive();
  // UpdateActive() refreshes the pages when data saver starts or stops;
  // "Fewer images" needs it too.
  if (was_active == active_ && images_before != settings_.fewer_images) {
    RefreshPages();
  }
  return true;
}

bool DataSaver::SetSiteImages(const std::string& site, bool show) {
  const std::string clean = SiteFromInput(site);
  if (clean.empty()) {
    return false;
  }
  if (show) {
    if (settings_.image_sites.size() >= kMaxImageSites) {
      return false;
    }
    settings_.image_sites.insert(clean);
  } else {
    settings_.image_sites.erase(clean);
  }
  MarkDirty();
  Flush();
  RefreshPages();
  return true;
}

void DataSaver::ClearUsage() {
  days_.clear();
  notices_ = Notices();
  cycle_counted_ = -1;
  MarkDirty();
  Flush();
}

void DataSaver::ForgetSites() {
  for (auto& [date, day] : days_) {
    day.sites.clear();
  }
  MarkDirty();
  Flush();
}

base::DictValue DataSaver::Serialize() const {
  base::DictValue settings = SettingsDict();
  base::ListValue image_sites;
  for (const std::string& site : settings_.image_sites) {
    image_sites.Append(site);
  }
  settings.Set("imageSites", std::move(image_sites));

  base::DictValue notices;
  notices.Set("day80", notices_.day_first);
  notices.Set("day100", notices_.day_full);
  notices.Set("cycle80", notices_.cycle_first);
  notices.Set("cycle100", notices_.cycle_full);

  base::DictValue days;
  for (const auto& [date, day] : days_) {
    base::DictValue dict;
    dict.Set("m", BytesValue(day.total.mobile));
    dict.Set("o", BytesValue(day.total.other));
    dict.Set("pm", BytesValue(day.private_windows.mobile));
    dict.Set("po", BytesValue(day.private_windows.other));
    // The sites that used the most; the rest are added up.
    std::vector<std::pair<std::string, Bytes>> sites(day.sites.begin(),
                                                     day.sites.end());
    std::sort(sites.begin(), sites.end(), [](const auto& a, const auto& b) {
      return a.second.total() > b.second.total();
    });
    base::DictValue site_dict;
    Bytes rest;
    for (size_t i = 0; i < sites.size(); ++i) {
      const auto& [site, bytes] = sites[i];
      if (i < kMaxSitesPerDay || site == kNoPage) {
        base::ListValue pair;
        pair.Append(BytesValue(bytes.mobile));
        pair.Append(BytesValue(bytes.other));
        site_dict.Set(site, std::move(pair));
      } else {
        rest.mobile += bytes.mobile;
        rest.other += bytes.other;
      }
    }
    if (rest.total() > 0) {
      const base::ListValue* earlier = site_dict.FindList(kOtherSites);
      base::ListValue pair;
      pair.Append(BytesValue(rest.mobile +
                             (earlier ? BytesFrom(&(*earlier)[0]) : 0)));
      pair.Append(BytesValue(rest.other +
                             (earlier ? BytesFrom(&(*earlier)[1]) : 0)));
      site_dict.Set(kOtherSites, std::move(pair));
    }
    dict.Set("sites", std::move(site_dict));
    days.Set(date, std::move(dict));
  }

  base::DictValue data;
  data.Set("version", kFormatVersion);
  data.Set("settings", std::move(settings));
  data.Set("notices", std::move(notices));
  data.Set("days", std::move(days));
  return data;
}

base::DictValue DataSaver::GetStatus() {
  base::DictValue status;
  status.Set("active", active_);
  status.Set("reason", !active_ ? "off"
                       : settings_.mode == DataSaverMode::kAlways ? "always"
                                                                  : "mobile");
  const std::string notice = loaded_ ? CurrentNotice() : std::string();
  status.Set("notice", notice);
  int percent = 0;
  if (!notice.empty() && BudgetBytes() > 0) {
    const int64_t used = settings_.budget == DataBudgetPeriod::kDaily
                             ? CountedToday()
                             : CountedCycle();
    percent = static_cast<int>(std::min<int64_t>(used * 100 / BudgetBytes(),
                                                 999));
  }
  status.Set("percent", percent);
  return status;
}

// For khoj://data:
//   loaded, active, onMobile, connection ("mobile", "metered", "wifi",
//   "ethernet", "offline", "other"), meteredKnown (the system tells Khoj
//   about metered networks), examRunning, settings (as SettingsDict() plus
//   imageSites), today {mobile, other}, budget {period, bytes, used,
//   percent, cycleStart, cycleEnd}, notice, days [{date, mobile, other}]
//   (the last 30 days, oldest first), sites [{site, mobile, other,
//   images}] (the most used in those days), noPage {mobile, other} (no
//   page, and sites beyond those kept), privateWindows {mobile, other}.
// Bytes are numbers (doubles).
base::DictValue DataSaver::GetUsage() {
  base::DictValue usage;
  usage.Set("loaded", loaded_);
  usage.Set("active", active_);
  usage.Set("onMobile", on_mobile_);
  const net::NetworkChangeNotifier::ConnectionType type =
      net::NetworkChangeNotifier::GetConnectionType();
  const char* connection = "other";
  if (type == net::NetworkChangeNotifier::CONNECTION_NONE) {
    connection = "offline";
  } else if (net::NetworkChangeNotifier::IsConnectionCellular(type)) {
    connection = "mobile";
  } else if (on_mobile_) {
    connection = "metered";
  } else if (type == net::NetworkChangeNotifier::CONNECTION_WIFI) {
    connection = "wifi";
  } else if (type == net::NetworkChangeNotifier::CONNECTION_ETHERNET) {
    connection = "ethernet";
  }
  usage.Set("connection", connection);
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
  usage.Set("meteredKnown", true);
#else
  usage.Set("meteredKnown", false);
#endif
  usage.Set("examRunning", GetExamMode()->active());

  base::DictValue settings = SettingsDict();
  base::ListValue image_sites;
  for (const std::string& site : settings_.image_sites) {
    image_sites.Append(site);
  }
  settings.Set("imageSites", std::move(image_sites));
  usage.Set("settings", std::move(settings));

  const std::string today = Today();
  Bytes today_bytes;
  if (auto it = days_.find(today); it != days_.end()) {
    today_bytes = it->second.total;
  }
  base::DictValue today_dict;
  today_dict.Set("mobile", BytesValue(today_bytes.mobile));
  today_dict.Set("other", BytesValue(today_bytes.other));
  usage.Set("today", std::move(today_dict));

  base::DictValue budget;
  budget.Set("period", PeriodName(settings_.budget));
  budget.Set("bytes", BytesValue(BudgetBytes()));
  const int64_t used = settings_.budget == DataBudgetPeriod::kMonthly
                           ? CountedCycle()
                           : CountedToday();
  budget.Set("used", BytesValue(used));
  budget.Set("percent",
             BudgetBytes() > 0
                 ? static_cast<int>(
                       std::min<int64_t>(used * 100 / BudgetBytes(), 999))
                 : 0);
  budget.Set("cycleStart", CycleStart());
  budget.Set("cycleEnd", CycleEnd());
  usage.Set("budget", std::move(budget));
  usage.Set("notice", loaded_ ? CurrentNotice() : std::string());

  // The last 30 days, oldest first, with days without data as zero.
  base::ListValue daily;
  std::map<std::string, Bytes> sites;
  Bytes no_page;
  Bytes private_windows;
  const base::Time now = base::Time::Now();
  for (int i = kShownDays - 1; i >= 0; --i) {
    const std::string date = LocalDateString(now - base::Days(i));
    Bytes total;
    if (auto it = days_.find(date); it != days_.end()) {
      total = it->second.total;
      private_windows.mobile += it->second.private_windows.mobile;
      private_windows.other += it->second.private_windows.other;
      for (const auto& [site, bytes] : it->second.sites) {
        Bytes& to = (site == kNoPage || site == kOtherSites) ? no_page
                                                             : sites[site];
        to.mobile += bytes.mobile;
        to.other += bytes.other;
      }
    }
    base::DictValue day;
    day.Set("date", date);
    day.Set("mobile", BytesValue(total.mobile));
    day.Set("other", BytesValue(total.other));
    daily.Append(std::move(day));
  }
  usage.Set("days", std::move(daily));

  std::vector<std::pair<std::string, Bytes>> top(sites.begin(), sites.end());
  std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) {
    return a.second.total() > b.second.total();
  });
  base::ListValue site_list;
  for (size_t i = 0; i < top.size(); ++i) {
    const auto& [site, bytes] = top[i];
    if (i >= kTopSites) {
      no_page.mobile += bytes.mobile;
      no_page.other += bytes.other;
      continue;
    }
    base::DictValue entry;
    entry.Set("site", site);
    entry.Set("mobile", BytesValue(bytes.mobile));
    entry.Set("other", BytesValue(bytes.other));
    entry.Set("images", settings_.image_sites.contains(site));
    site_list.Append(std::move(entry));
  }
  usage.Set("sites", std::move(site_list));
  auto pair = [](const Bytes& bytes) {
    base::DictValue dict;
    dict.Set("mobile", BytesValue(bytes.mobile));
    dict.Set("other", BytesValue(bytes.other));
    return dict;
  };
  usage.Set("noPage", pair(no_page));
  usage.Set("privateWindows", pair(private_windows));
  return usage;
}

void OnNetworkDataUse(content::GlobalRenderFrameHostId frame,
                      uint64_t received_bytes,
                      uint64_t sent_bytes) {
  if (DataSaver* saver = GetDataSaver()) {
    saver->OnDataUse(frame, received_bytes, sent_bytes);
  }
}

bool UpdateWebPreferencesForDataSaver(
    content::WebContents* contents,
    blink::web_pref::WebPreferences* web_prefs) {
  DataSaver* saver = GetDataSaver();
  if (!contents || !web_prefs || !saver) {
    return false;
  }
  bool changed = false;
  // Media waits for a tap on its own player before it plays with sound,
  // even after the page was used. Muted videos may still start (Chromium
  // has no policy against that). A page that a policy or a call allows to
  // play keeps kNoUserGestureRequired.
  if (saver->active() &&
      web_prefs->autoplay_policy ==
          blink::mojom::AutoplayPolicy::kDocumentUserActivationRequired) {
    web_prefs->autoplay_policy =
        blink::mojom::AutoplayPolicy::kUserGestureRequired;
    changed = true;
  }

  // "Fewer images": images wait until the user lets the site show them.
  // Chromium's own setting for loading images stays the base.
  GURL url = contents->GetPrimaryMainFrame()->GetLastCommittedURL();
  if (url.is_empty()) {
    url = contents->GetVisibleURL();
  }
  bool images = true;
  if (Profile* profile =
          Profile::FromBrowserContext(contents->GetBrowserContext())) {
    const PrefService* profile_prefs = profile->GetPrefs();
    if (profile_prefs &&
        profile_prefs->FindPreference(prefs::kWebKitLoadsImagesAutomatically)) {
      images =
          profile_prefs->GetBoolean(prefs::kWebKitLoadsImagesAutomatically);
    }
  }
  images = images && !saver->ShouldHoldImages(url);
  if (web_prefs->loads_images_automatically != images) {
    web_prefs->loads_images_automatically = images;
    changed = true;
  }
  return changed;
}

}  // namespace khoj
