// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_ui.h"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/memory/ref_counted_memory.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/search_engines/ui_thread_search_terms_data.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/khoj/khoj_webui_resources.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/webui/webui_util.h"
#include "url/gurl.h"

namespace khoj {

namespace {

using Files = std::map<std::string, std::string, std::less<>>;

constexpr char kFallbackSearchUrl[] =
    "https://www.google.com/search?q={searchTerms}";

bool UseHindi() {
  return base::StartsWith(base::i18n::GetConfiguredLocale(), "hi",
                          base::CompareCase::INSENSITIVE_ASCII);
}

// Returns the default search engine's results URL with a {searchTerms}
// placeholder, which the new-tab page fills in.
std::string SearchUrlTemplate(Profile* profile) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile);
  const TemplateURL* engine =
      service ? service->GetDefaultSearchProvider() : nullptr;
  if (!engine) {
    return kFallbackSearchUrl;
  }
  constexpr char kMarker[] = "KHOJSEARCHTERMSMARKER";
  std::string url = engine->url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"KHOJSEARCHTERMSMARKER"),
      UIThreadSearchTermsData());
  if (url.find(kMarker) == std::string::npos) {
    return kFallbackSearchUrl;
  }
  base::ReplaceFirstSubstringAfterOffset(&url, 0, kMarker, "{searchTerms}");
  return url;
}

// Builds the page's localized strings (English or Hindi).
std::map<std::string, std::string> LocalizedStrings(
    base::span<const LocalizedText> texts) {
  const bool hindi = UseHindi();
  std::map<std::string, std::string> strings;
  for (const LocalizedText& text : texts) {
    strings[std::string(text.key)] =
        std::string(hindi && !text.hi.empty() ? text.hi : text.en);
  }
  strings["language"] = hindi ? "hi" : "en";
  strings["textdirection"] = base::i18n::IsRTL() ? "rtl" : "ltr";
  return strings;
}

// Replaces $i18n{key} placeholders in HTML with escaped strings.
std::string ExpandHtml(std::string_view html,
                       const std::map<std::string, std::string>& strings) {
  std::string out(html);
  for (const auto& [key, value] : strings) {
    base::ReplaceSubstringsAfterOffset(&out, 0, "$i18n{" + key + "}",
                                       base::EscapeForHTML(value));
  }
  return out;
}

void SetUpSource(Profile* profile,
                 const std::string& host,
                 base::span<const Resource> resources,
                 base::span<const LocalizedText> texts,
                 const std::map<std::string, std::string>& extra_strings) {
  content::WebUIDataSource* source =
      content::WebUIDataSource::CreateAndAdd(profile, host);
  webui::SetJSModuleDefaults(source);
  webui::EnableTrustedTypesCSP(source);
  source->UseStringsJs();
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ImgSrc,
      "img-src 'self' chrome://favicon2 data:;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::StyleSrc,
      "style-src 'self' chrome://resources;");

  std::map<std::string, std::string> strings = LocalizedStrings(texts);
  strings.insert(extra_strings.begin(), extra_strings.end());
  for (const auto& [key, value] : strings) {
    source->AddString(key, value);
  }

  Files files;
  for (const Resource& resource : resources) {
    std::string content(resource.content);
    if (base::EndsWith(resource.path, ".html")) {
      content = ExpandHtml(content, strings);
      files[""] = content;  // The page itself is served at the root path.
    }
    files[std::string(resource.path)] = std::move(content);
  }

  source->SetRequestFilter(
      base::BindRepeating(
          [](const Files& files, const std::string& path) {
            return files.contains(path.substr(0, path.find('?')));
          },
          files),
      base::BindRepeating(
          [](const Files& files, const std::string& path,
             content::WebUIDataSource::GotDataCallback callback) {
            auto it = files.find(path.substr(0, path.find('?')));
            std::move(callback).Run(
                base::MakeRefCounted<base::RefCountedString>(it->second));
          },
          files));
}

}  // namespace

KhojUI::KhojUI(content::WebUI* web_ui, const std::string& host)
    : content::WebUIController(web_ui) {
  Profile* profile = Profile::FromWebUI(web_ui);
  if (host == kNewTabHost) {
    SetUpSource(profile, host, kNewTabResources, kNewTabStrings,
                {{"searchUrl", SearchUrlTemplate(profile)},
                 {"defaultShortcuts", std::string(kDefaultShortcutsJson)},
                 {"faviconBase", "chrome://favicon2/"}});
    content::URLDataSource::Add(
        profile, std::make_unique<FaviconSource>(
                     profile, chrome::FaviconUrlFormat::kFavicon2));
  } else {
    SetUpSource(profile, host, kPrivacyResources, kPrivacyStrings, {});
  }
}

KhojUI::~KhojUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(KhojUI)

KhojNewTabUIConfig::KhojNewTabUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kNewTabHost) {}

bool KhojNewTabUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // Incognito and guest windows keep Chromium's own new tab page.
  return !Profile::FromBrowserContext(browser_context)->IsOffTheRecord();
}

std::unique_ptr<content::WebUIController>
KhojNewTabUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                          const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kNewTabHost);
}

KhojPrivacyUIConfig::KhojPrivacyUIConfig()
    : WebUIConfig(content::kChromeUIScheme, kPrivacyHost) {}

std::unique_ptr<content::WebUIController>
KhojPrivacyUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                           const GURL& url) {
  return std::make_unique<KhojUI>(web_ui, kPrivacyHost);
}

}  // namespace khoj
