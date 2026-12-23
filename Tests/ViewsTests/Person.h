// Tests/ViewsTests/Person.h: someone who reads a list and presses what they read, with no screen in between.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/Hash256.h"
#include "Drawing/DrawList.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Platform/Input.h"
#include "Views/ShownWorkspace.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::ViewsTests
{

/// What an optional holds. A test that finds nothing there fails.
template <class Optional> [[nodiscard]] auto& Held(Optional&& _optional)
{
  if (!_optional.has_value())
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"there is nothing here");
  }
  return *_optional;
}

[[nodiscard]] inline Crypto::Hash256 Named(std::uint8_t _number)
{
  Crypto::Hash256 name{};
  name.fill(_number);
  return name;
}

[[nodiscard]] inline std::vector<Drawing::Command> CommandsOf(std::span<const std::uint8_t> _list)
{
  const auto list = Drawing::DrawList::Read(_list);
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(list.has_value(), L"a view made a list that breaks a rule");
  return {list->Commands().begin(), list->Commands().end()};
}

/// Every text of a list, one a line, in the order it is drawn. A break of a line inside one is a space.
[[nodiscard]] inline std::string TextIn(std::span<const std::uint8_t> _list)
{
  std::string all;
  for (const Drawing::Command& command : CommandsOf(_list))
  {
    if (const auto* text = std::get_if<Drawing::TextBlock>(&command))
    {
      for (const auto& run : text->runs)
      {
        all += run.text;
      }
      all += '\n';
    }
  }
  return all;
}

/// The text inside the item with this name and whatever is in it.
[[nodiscard]] inline std::string TextInItem(std::span<const std::uint8_t> _list, std::string_view _name)
{
  std::string all;
  std::size_t depth = 0;
  for (const Drawing::Command& command : CommandsOf(_list))
  {
    if (const auto* item = std::get_if<Drawing::BeginItem>(&command))
    {
      depth += depth != 0 || item->description.name == _name ? 1 : 0;
    }
    else if (std::holds_alternative<Drawing::EndItem>(command))
    {
      depth -= depth != 0 ? 1 : 0;
    }
    else if (const auto* text = std::get_if<Drawing::TextBlock>(&command); text != nullptr && depth != 0)
    {
      for (const auto& run : text->runs)
      {
        all += run.text;
      }
      all += '\n';
    }
  }
  return all;
}

/// The items one can press that have this name.
[[nodiscard]] inline std::vector<std::uint32_t> ButtonsIn(std::span<const std::uint8_t> _list, std::string_view _name)
{
  std::vector<std::uint32_t> buttons;
  for (const Drawing::Command& command : CommandsOf(_list))
  {
    if (const auto* item = std::get_if<Drawing::BeginItem>(&command);
        item != nullptr && item->description.name == _name && (item->states & Drawing::ItemState::ACTIONABLE) != 0)
    {
      buttons.push_back(item->id);
    }
  }
  return buttons;
}

[[nodiscard]] inline Encoding::KeyPressed Pressed(Platform::Key _key)
{
  return {.key = static_cast<std::uint8_t>(_key)};
}

[[nodiscard]] inline Views::ShownObject ObjectOf(std::uint8_t _number)
{
  Views::ShownObject object;
  object.object = Named(_number);
  object.objectType = 100;
  return object;
}

/// This laptop, a desktop and a node; a task on this laptop and one on the desktop.
[[nodiscard]] inline Views::ShownWorkspace SmallWorkspace()
{
  Views::ShownWorkspace workspace;
  workspace.isLoaded = true;
  workspace.devices.resize(3);
  for (std::uint8_t index = 0; index < 3; ++index)
  {
    workspace.devices[index].device = Named(static_cast<std::uint8_t>(index + 1));
    workspace.devices[index].isInteractive = index < 2;
  }
  workspace.devices[0].isThisDevice = true;
  workspace.devices[2].role = Encoding::DeviceRole::Node;
  workspace.names = {
    {.name = "Desk", .targets = {Named(2)}}, {.name = "Edge", .targets = {Named(3)}}, {.name = "Laptop", .targets = {Named(1)}}};
  workspace.rootKeys = {Named(90), Named(91)};
  Views::ShownTask trip;
  trip.task = Named(10);
  trip.goals = {"Book a trip"};
  trip.isDecidedHere = true;
  trip.decidedBy = Named(1);
  trip.objects = {ObjectOf(20), ObjectOf(21)};
  trip.objects.front().isActive = true;
  Views::ShownTask fence;
  fence.task = Named(11);
  fence.goals = {"Paint the fence"};
  fence.decidedBy = Named(2);
  workspace.tasks = {trip, fence};
  return workspace;
}

} // namespace Neuron::ViewsTests
