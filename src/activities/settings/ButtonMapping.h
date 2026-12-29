#pragma once

#include <I18n.h>

#include <string>

#include "ButtonOptionsActivity.h"
#include "components/UITheme.h"

// The buttons as rows of Settings > Controls > Button mapping, under the device drawing. A row shows the button's number in
// the drawing and what it does now, and opens its options (ButtonOptionsActivity).
namespace button_mapping {
using Button = ButtonOptionsActivity::Kind;

// In the order of the numbers in the drawing.
constexpr Button BUTTONS[] = {Button::Shortcut, Button::Volume,    Button::Power,
                              Button::Home,     Button::FrontLeft, Button::FrontRight};

StrId label(Button button);
UIIcon number(Button button);
std::string value(Button button);
}  // namespace button_mapping
