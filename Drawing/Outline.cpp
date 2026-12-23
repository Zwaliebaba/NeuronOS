// Drawing/Outline.cpp
#include "pch.h"
#include "Drawing/Outline.h"
#include "Drawing/Utf8.h"

#include <algorithm>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace Neuron::Drawing
{
namespace
{

/// Whether the text inside an item of this role is what it is called.
[[nodiscard]] bool IsNamedByItsText(Role _role) noexcept
{
  switch (_role)
  {
  case Role::Heading:
  case Role::Text:
  case Role::Button:
  case Role::Link:
  case Role::CheckBox:
  case Role::RadioButton:
  case Role::Switch:
  case Role::ListItem:
  case Role::TableCell:
  case Role::ColumnHeader:
  case Role::RowHeader:
  case Role::TreeItem:
  case Role::Tab:
  case Role::MenuItem:
  case Role::Status:
  case Role::Alert:
    return true;
  default:
    return false;
  }
}

/// Adds text to a name, with a space between, up to DERIVED_NAME_BYTES_MAX.
void Append(std::string& _name, std::string_view _text) noexcept
{
  if (_text.empty())
  {
    return;
  }
  if (!_name.empty() && _name.size() < DERIVED_NAME_BYTES_MAX)
  {
    _name.push_back(' ');
  }
  std::size_t room = std::min(DERIVED_NAME_BYTES_MAX - _name.size(), _text.size());
  while (!IsCodePointBoundary(_text, room))
  {
    --room;
  }
  _name.append(_text.substr(0, room));
}

/// The text inside the item that begins at `_begin`, up to its end. An item inside it that has a name of its own is
/// called by that, and a decoration says nothing.
[[nodiscard]] std::string TextInside(std::span<const Command> _commands, std::size_t _begin) noexcept
{
  std::string name;
  std::size_t depth = 1;
  std::size_t silentDepth = 0; // the depth of the item that what comes now is left out for, or 0
  for (std::size_t index = _begin + 1; depth != 0 && name.size() < DERIVED_NAME_BYTES_MAX; ++index)
  {
    const Command& command = _commands[index];
    if (const auto* item = std::get_if<BeginItem>(&command))
    {
      ++depth;
      const bool isNamed = !item->description.name.empty();
      const bool isSilent = item->role == Role::Decoration || (item->states & ItemState::SECRET) != 0;
      if (silentDepth == 0 && (isNamed || isSilent))
      {
        silentDepth = depth;
        Append(name, isSilent ? std::string_view{} : std::string_view(item->description.name));
      }
    }
    else if (std::holds_alternative<EndItem>(command))
    {
      silentDepth = silentDepth == depth ? 0 : silentDepth;
      --depth;
    }
    else if (const auto* text = std::get_if<TextBlock>(&command); text != nullptr && silentDepth == 0)
    {
      std::string whole;
      for (const TextRun& run : text->runs)
      {
        if (whole.size() < DERIVED_NAME_BYTES_MAX)
        {
          whole += run.text;
        }
      }
      Append(name, whole);
    }
  }
  return name;
}

/// For each item, whether what is typed in it is secret: its own state or that of an item around it.
[[nodiscard]] std::vector<bool> SecretItemsOf(const Scene& _scene) noexcept
{
  const std::span<const SceneItem> items = _scene.Items();
  std::vector<bool> secrets;
  secrets.reserve(items.size());
  for (const SceneItem& item : items)
  {
    const bool isInSecret = item.parent != SceneItem::NO_PARENT && secrets[item.parent];
    secrets.push_back(isInSecret || (_scene.ItemCommand(item).states & ItemState::SECRET) != 0);
  }
  return secrets;
}

/// The name an item has by itself, without the one that labels it.
[[nodiscard]] std::string OwnName(const Scene& _scene, const SceneItem& _item, bool _isSecret) noexcept
{
  const BeginItem& command = _scene.ItemCommand(_item);
  if (!command.description.name.empty())
  {
    return command.description.name;
  }
  return IsNamedByItsText(command.role) && !_isSecret ? TextInside(_scene.Commands(), _item.command) : std::string();
}

/// What the items are called that label others. Each label is read once, however many items it is the label of.
class Labels
{
public:
  Labels(const Scene& _scene, const std::vector<bool>& _secrets) noexcept
    : m_scene(_scene)
  {
    const std::span<const SceneItem> items = _scene.Items();
    m_labels.reserve(items.size());
    for (std::size_t index = 0; index < items.size(); ++index)
    {
      const SceneItem& item = items[index];
      m_labels.push_back({.id = _scene.ItemCommand(item).id, .command = item.command, .isSecret = _secrets[index], .name = std::nullopt});
    }
    std::ranges::sort(m_labels, {}, &Label::id);
  }

  /// The label's name, or the text inside it whatever its role is. `_id` is an item of the list, as DrawList requires.
  [[nodiscard]] std::string NameOf(std::uint32_t _id) noexcept
  {
    const auto label = std::ranges::lower_bound(m_labels, _id, {}, &Label::id);
    if (!label->name)
    {
      const auto* item = std::get_if<BeginItem>(&m_scene.Commands()[label->command]);
      std::string name;
      Append(name, item->description.name);
      label->name = name.empty() && !label->isSecret ? TextInside(m_scene.Commands(), label->command) : name;
    }
    return *label->name;
  }

private:
  struct Label
  {
    std::uint32_t id = 0;
    std::size_t command = 0;
    bool isSecret = false;
    std::optional<std::string> name;
  };

  const Scene& m_scene;
  std::vector<Label> m_labels;
};

} // namespace

bool NeedsName(Role _role) noexcept
{
  switch (_role)
  {
  case Role::Window:
  case Role::Dialog:
  case Role::Heading:
  case Role::Image:
  case Role::Button:
  case Role::Link:
  case Role::CheckBox:
  case Role::RadioButton:
  case Role::Switch:
  case Role::TextField:
  case Role::Slider:
  case Role::ProgressBar:
  case Role::Tab:
  case Role::MenuItem:
    return true;
  default:
    return false;
  }
}

std::vector<OutlineEntry> MakeOutline(const Scene& _scene) noexcept
{
  const std::span<const SceneItem> items = _scene.Items();
  const std::vector<bool> secrets = SecretItemsOf(_scene);
  Labels labels(_scene, secrets);
  // For each item, the entry that what is inside it belongs to, and whether that is told at all.
  struct Inside
  {
    std::size_t entry = OutlineEntry::NO_PARENT;
    bool isSilent = false;
  };
  std::vector<Inside> insides;
  insides.reserve(items.size());
  std::vector<OutlineEntry> outline;
  for (std::size_t index = 0; index < items.size(); ++index)
  {
    const SceneItem& item = items[index];
    const BeginItem& command = _scene.ItemCommand(item);
    Inside inside = item.parent == SceneItem::NO_PARENT ? Inside{} : insides[item.parent];
    inside.isSilent = inside.isSilent || command.role == Role::Decoration;
    if (!inside.isSilent && command.role != Role::None)
    {
      std::string name = OwnName(_scene, item, secrets[index]);
      if (command.description.name.empty() && command.description.labeledBy != 0)
      {
        // A label that is called nothing does not take away what the item is called by itself.
        std::string label = labels.NameOf(command.description.labeledBy);
        if (!label.empty())
        {
          name = std::move(label);
        }
      }
      outline.push_back({.id = command.id,
                         .role = command.role,
                         .states = command.states | (secrets[index] ? ItemState::SECRET : 0u),
                         .name = std::move(name),
                         .parent = inside.entry,
                         .box = item.box,
                         .visible = item.visible,
                         .item = index});
      inside.entry = outline.size() - 1;
    }
    insides.push_back(inside);
  }
  return outline;
}

std::vector<std::uint32_t> ItemsWithoutName(const std::vector<OutlineEntry>& _outline) noexcept
{
  std::vector<std::uint32_t> ids;
  for (const OutlineEntry& entry : _outline)
  {
    if (entry.name.empty() && NeedsName(entry.role))
    {
      ids.push_back(entry.id);
    }
  }
  return ids;
}

} // namespace Neuron::Drawing
