// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_toolbar.h"

#include <iterator>
#include <map>
#include <string>
#include <type_traits>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/khoj/khoj_reading.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace khoj {

namespace {

// The logo's compass (branding/logo/khoj-logo.svg) on a 20 dip canvas: a
// ring and the needle turned 35 degrees, filled with the even-odd rule.
constexpr gfx::PathElement kKhojLogoPath[] = {
    gfx::CANVAS_DIMENSIONS, 20,
    // Ring: outer radius 8.5, inner radius 7.
    gfx::CIRCLE, 10, 10, 8.5f,
    gfx::CIRCLE, 10, 10, 7,
    // Needle: north tip, east side, south tip, west side.
    gfx::MOVE_TO, 13.21f, 5.41f,
    gfx::LINE_TO, 11.47f, 11.03f,
    gfx::LINE_TO, 6.79f, 14.59f,
    gfx::LINE_TO, 8.53f, 8.97f,
    gfx::CLOSE,
};
constexpr gfx::VectorIconRep kKhojLogoRepList[] = {{kKhojLogoPath}};

enum Command {
  kLearning = 1,
  kGuardian,
  kPrivacy,
  kSwitchStudent,
  kReading,
};

GURL CommandUrl(int command_id) {
  switch (command_id) {
    case kLearning:
      return GURL("chrome://learning/");
    case kGuardian:
      return GURL("chrome://guardian/");
    case kPrivacy:
      return GURL("chrome://privacy/");
    case kSwitchStudent:
      return GURL(kStudentsURL);
    case kReading:
      return GURL(kReadingURL);
  }
  return GURL();
}

std::u16string Text(const std::map<std::string, std::string>& strings,
                    const char* key) {
  return base::UTF8ToUTF16(strings.at(key));
}

// `text` with its "$1" replaced by `value`.
std::string ReplaceFirst(std::string text, const std::string& value) {
  base::ReplaceFirstSubstringAfterOffset(&text, 0, "$1", value);
  return text;
}

// The open menu. One at a time: opening it again replaces the old one.
class ToolbarMenu : public ui::SimpleMenuModel::Delegate {
 public:
  explicit ToolbarMenu(BrowserWindowInterface* browser)
      : browser_(browser), model_(this) {
    const std::map<std::string, std::string> strings =
        LocalizedStrings(kBrowserStrings);
    // On a device shared by students (khoj_students.h): who is using Khoj,
    // and "Switch student", first.
    Students* students = GetStudents();
    if (students->loaded() && !students->list().empty()) {
      const Student* student = students->active_student();
      model_.AddItem(
          kSwitchStudent,
          student ? base::UTF8ToUTF16(ReplaceFirst(
                        strings.at("menuSwitchStudentNamed"), student->name))
                  : Text(strings, "menuSwitchStudent"));
      model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
    model_.AddItem(kLearning, Text(strings, "menuLearning"));
    model_.AddItem(kReading, Text(strings, "menuReading"));
    model_.AddItem(kGuardian, Text(strings, "menuGuardian"));
    model_.AddItem(kPrivacy, Text(strings, "menuPrivacy"));
  }
  ToolbarMenu(const ToolbarMenu&) = delete;
  ToolbarMenu& operator=(const ToolbarMenu&) = delete;
  ~ToolbarMenu() override = default;

  void Show(views::View* anchor) {
    runner_ = std::make_unique<views::MenuRunner>(
        &model_, views::MenuRunner::HAS_MNEMONICS);
    runner_->RunMenuAt(anchor->GetWidget(), /*button_controller=*/nullptr,
                       anchor->GetBoundsInScreen(),
                       views::MenuAnchorPosition::kTopRight,
                       ui::mojom::MenuSourceType::kNone);
  }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override {
    const GURL url = CommandUrl(command_id);
    if (browser_ && url.is_valid()) {
      browser_->OpenGURL(url,
                         ui::mojom::WindowOpenDisposition::kSingletonTab);
    }
  }

  // Called after ExecuteCommand(). The menu is released from a fresh task,
  // never from inside the menu's own callbacks.
  void MenuClosed(ui::SimpleMenuModel* source) override;

 private:
  // The window the menu belongs to. The menu closes with its window, before
  // the window is destroyed.
  raw_ptr<BrowserWindowInterface> browser_;
  ui::SimpleMenuModel model_;
  std::unique_ptr<views::MenuRunner> runner_;
  base::WeakPtrFactory<ToolbarMenu> weak_factory_{this};
};

std::unique_ptr<ToolbarMenu>& CurrentMenu() {
  static base::NoDestructor<std::unique_ptr<ToolbarMenu>> menu;
  return *menu;
}

void ToolbarMenu::MenuClosed(ui::SimpleMenuModel* source) {
  browser_ = nullptr;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<ToolbarMenu> menu) {
                       if (menu && CurrentMenu().get() == menu.get()) {
                         CurrentMenu().reset();
                       }
                     },
                     weak_factory_.GetWeakPtr()));
}

}  // namespace

constexpr gfx::VectorIcon kKhojLogoIcon = {
    kKhojLogoRepList, std::size(kKhojLogoRepList), "khoj::kKhojLogoIcon"};

std::unique_ptr<actions::ActionItem> CreateToolbarAction(
    actions::ActionId id,
    actions::ActionItem::InvokeActionCallback callback) {
  const std::map<std::string, std::string> strings =
      LocalizedStrings(kBrowserStrings);
  return actions::ActionItem::Builder(std::move(callback))
      .SetActionId(id)
      .SetText(Text(strings, "toolbarButton"))
      .SetTooltipText(Text(strings, "toolbarTooltip"))
      .SetImage(ui::ImageModel::FromVectorIcon(kKhojLogoIcon, ui::kColorIcon))
      .SetProperty(actions::kActionItemPinnableKey,
                   std::underlying_type_t<actions::ActionPinnableState>(
                       actions::ActionPinnableState::kPinnable))
      .Build();
}

void ShowToolbarMenu(BrowserWindowInterface* browser, views::View* anchor) {
  if (!browser) {
    return;
  }
  if (!anchor || !anchor->GetWidget()) {
    browser->OpenGURL(CommandUrl(kLearning),
                      ui::mojom::WindowOpenDisposition::kSingletonTab);
    return;
  }
  // Replacing the old menu closes it first.
  CurrentMenu().reset();
  CurrentMenu() = std::make_unique<ToolbarMenu>(browser);
  CurrentMenu()->Show(anchor);
}

}  // namespace khoj
