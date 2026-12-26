// Views/PlacementParts.cpp
//
// Where work runs, as a person sees and says it (ADR-094, ADR-095): why a call went where it did, the machine they
// prefer for an object, what they type in about a machine beside what was measured, and what counts when several may.
// Nothing here lets a machine run anything. That is a decision with its own button.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Views/PageParts.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::Views
{
namespace
{

using Encoding::EnergyState;
using Encoding::PlacementConstraint;
using Encoding::PlacementReason;
using Encoding::RankingWeights;

constexpr TextLook WARNING{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};
constexpr std::uint64_t MICROCENTS_PER_CENT = 1'000'000;
constexpr std::size_t COST_DECIMALS = 6;
constexpr std::size_t COST_DIGITS_MAX = 9; // before the point

/// What a weight is of, as the number of its button says it.
enum class Weighed : std::uint8_t
{
  Data,
  Latency,
  Cost,
  Energy
};

/// What a person starts from who sets the first weight: the data before the other three together.
constexpr RankingWeights FIRST_WEIGHTS{.data = 6, .latency = 1, .cost = 1, .energy = 1};

struct Amount
{
  std::uint16_t weight = 0;
  std::string_view words;
};
constexpr std::array AMOUNTS{Amount{0, "Not at all"}, Amount{1, "A little"}, Amount{3, "More"}, Amount{6, "Most"}};

[[nodiscard]] std::uint16_t WeightOf(const RankingWeights& _weights, Weighed _what) noexcept
{
  switch (_what)
  {
  case Weighed::Data:
    return _weights.data;
  case Weighed::Latency:
    return _weights.latency;
  case Weighed::Cost:
    return _weights.cost;
  case Weighed::Energy:
    break;
  }
  return _weights.energy;
}

[[nodiscard]] RankingWeights With(RankingWeights _weights, Weighed _what, std::uint16_t _weight) noexcept
{
  switch (_what)
  {
  case Weighed::Data:
    _weights.data = _weight;
    break;
  case Weighed::Latency:
    _weights.latency = _weight;
    break;
  case Weighed::Cost:
    _weights.cost = _weight;
    break;
  case Weighed::Energy:
    _weights.energy = _weight;
    break;
  }
  return _weights;
}

[[nodiscard]] std::string RegionWords(const Encoding::RegionName& _region) noexcept
{
  return {_region.begin(), _region.end()}; // letters, digits and hyphens alone
}

/// A number of millionths, without the zeros at its end.
[[nodiscard]] std::string MillionthsWords(std::uint64_t _value) noexcept
{
  std::string words = std::to_string(_value / MICROCENTS_PER_CENT);
  std::string rest = std::to_string(_value % MICROCENTS_PER_CENT);
  rest.insert(0, COST_DECIMALS - rest.size(), '0');
  rest.erase(rest.find_last_not_of('0') + 1);
  return rest.empty() ? words : words + "." + rest;
}

[[nodiscard]] std::string CostWords(std::uint64_t _microcents) noexcept
{
  return _microcents == 0 ? std::string("Costs nothing") : Filled("{} cents an hour", {MillionthsWords(_microcents)});
}

/// Cents for an hour, with a point or a comma and at most six digits after it.
[[nodiscard]] std::optional<std::uint64_t> ReadCost(std::string_view _text) noexcept
{
  const std::size_t point = std::min(_text.find_first_of(".,"), _text.size());
  const std::string_view whole = _text.substr(0, point);
  const std::string_view rest = point == _text.size() ? std::string_view() : _text.substr(point + 1);
  const bool hasPoint = point != _text.size();
  if (whole.empty() || whole.size() > COST_DIGITS_MAX || rest.size() > COST_DECIMALS || (hasPoint && rest.empty()))
  {
    return std::nullopt;
  }
  std::uint64_t value = 0;
  for (std::size_t index = 0; index < whole.size() + COST_DECIMALS; ++index)
  {
    const char digit = index < whole.size() ? whole[index] : index - whole.size() < rest.size() ? rest[index - whole.size()] : '0';
    if (digit < '0' || digit > '9')
    {
      return std::nullopt;
    }
    value = value * 10 + static_cast<std::uint64_t>(digit - '0');
  }
  return value;
}

[[nodiscard]] std::string LatencyWords(std::uint64_t _microseconds) noexcept
{
  return _microseconds < 1000 ? std::string("less than a millisecond") : Filled("{} ms", {std::to_string(_microseconds / 1000)});
}

[[nodiscard]] std::string_view EnergyWords(EnergyState _energy) noexcept
{
  switch (_energy)
  {
  case EnergyState::Mains:
    return "On mains";
  case EnergyState::Battery:
    return "On battery";
  case EnergyState::BatteryLow:
    break;
  }
  return "Battery low";
}

/// Why a machine stands before the next one, which `_next` names.
[[nodiscard]] std::string ReasonWords(PlacementReason _reason, std::string_view _next) noexcept
{
  switch (_reason)
  {
  case PlacementReason::NothingAfter:
    return "no other may run it";
  case PlacementReason::Chosen:
    return "you prefer it";
  case PlacementReason::Reachable:
    return Filled("{} was not reachable", {_next});
  case PlacementReason::Data:
    return Filled("what it needs is there already, and not known to be on {}", {_next});
  case PlacementReason::Latency:
    return Filled("it is nearer than {}", {_next});
  case PlacementReason::Cost:
    return Filled("it costs less than {}", {_next});
  case PlacementReason::Energy:
    return Filled("its power is better than that of {}", {_next});
  case PlacementReason::ThisDevice:
    return Filled("nothing else tells it from {}, and it is this device", {_next});
  case PlacementReason::HostingOrder:
    break;
  }
  return Filled("nothing else tells it from {}, which comes after it in the list", {_next});
}

[[nodiscard]] std::string_view ConstraintWords(PlacementConstraint _constraint) noexcept
{
  switch (_constraint)
  {
  case PlacementConstraint::Sensitivity:
    return "the work is sensitive and may not go there";
  case PlacementConstraint::Region:
    return "it is not known to be in a region that is allowed";
  case PlacementConstraint::Reach:
    return "it is not known to reach what the work needs";
  case PlacementConstraint::Clearance:
    return "not all that the work needs was placed there";
  case PlacementConstraint::Hardware:
    return "it is not known to have the hardware or the memory";
  case PlacementConstraint::Capabilities:
    break;
  }
  return "it has no right to what the work needs";
}

[[nodiscard]] std::string PowerWords(const ShownDescription& _description) noexcept
{
  return _description.written.energies.size() == 1 ? std::string(EnergyWords(_description.written.energies.front())) : std::string();
}

} // namespace

std::string DescriptionWords(const ShownDescription& _description) noexcept
{
  std::vector<std::string> parts;
  if (_description.written.regions.size() == 1)
  {
    parts.push_back(RegionWords(_description.written.regions.front()));
  }
  if (_description.written.costsMicrocentsPerHour.size() == 1)
  {
    parts.push_back(CostWords(_description.written.costsMicrocentsPerHour.front()));
  }
  if (std::string power = PowerWords(_description); !power.empty())
  {
    parts.push_back(std::move(power));
  }
  if (_description.latencyMicroseconds)
  {
    parts.push_back(Filled("{} there and back", {LatencyWords(*_description.latencyMicroseconds)}));
  }
  std::string words;
  for (const std::string& part : parts)
  {
    words += words.empty() ? part : " · " + part;
  }
  return words;
}

std::int32_t WorkspaceView::DrawPlacement(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownObject& _object, std::int32_t _y,
                                          std::int32_t _inside) noexcept
{
  std::int32_t y = _y;
  const auto say = [&](std::string_view _words, const TextLook& _look)
  { y += _maker.Paragraph(_words, CARD_PADDING, y, _inside, _look) + 6; };
  if (!_object.isActive)
  {
    return y;
  }
  if (_object.placement)
  {
    const std::vector<Encoding::RankedHost>& hosts = _object.placement->ranked.hosts;
    if (hosts.empty())
    {
      say("The last call from this device went nowhere: no machine fits.", WARNING);
    }
    else
    {
      const std::string next = hosts.size() > 1 ? DeviceWords(_workspace, hosts[1].device) : std::string();
      say(Filled("The last call from this device was for {} first: {}.",
                 {DeviceWords(_workspace, hosts.front().device), ReasonWords(hosts.front().reason, next)}),
          QUIET);
    }
    for (const Encoding::LeftOutHost& left : _object.placement->ranked.leftOut)
    {
      std::string why;
      for (const PlacementConstraint constraint : left.constraints)
      {
        why += why.empty() ? "" : ", and ";
        why += ConstraintWords(constraint);
      }
      say(Filled("Not {}: {}.", {DeviceWords(_workspace, left.device), why}), QUIET);
    }
    if (!_object.placement->isDescriptionWhole)
    {
      say("A part of what your devices say of your machines is not here, so none of it counted.", QUIET);
    }
    if (!_object.placement->areNeedsKnown)
    {
      say("What its app needs of a machine was not known, so that left none out.", QUIET);
    }
  }

  const auto mayRun = [&](const Crypto::Hash256& _device) { return std::ranges::contains(_object.hostings, _device, &ShownHosting::host); };
  if (_object.preferred.size() > 1)
  {
    std::string machines;
    for (const Crypto::Hash256& machine : _object.preferred)
    {
      machines += (machines.empty() ? "" : ", ") + DeviceWords(_workspace, machine);
    }
    say(Filled("Your devices prefer different machines for it, so none of them counts: {}. Choose one.", {machines}), WARNING);
  }
  else if (_object.preferred.size() == 1)
  {
    say(Filled("You prefer {}{}.", {DeviceWords(_workspace, _object.preferred.front()),
                                    mayRun(_object.preferred.front()) ? "" : ", which may not run it now, so others do"}),
        TEXT);
  }
  if (_object.ownedBy || (_object.hostings.size() < 2 && _object.preferred.empty()))
  {
    return y; // there is nothing to choose
  }
  ButtonRow row(_maker, CARD_PADDING, y, _inside);
  for (const ShownHosting& hosting : _object.hostings)
  {
    if (_object.preferred != std::vector{hosting.host})
    {
      row.Add({.control = Control::Prefer, .first = _object.object, .second = hosting.host},
              Filled("Prefer {}", {DeviceWords(_workspace, hosting.host)}));
    }
  }
  if (!_object.preferred.empty())
  {
    row.Add({.control = Control::PreferNone, .first = _object.object}, "Prefer none");
  }
  return row.Below();
}

std::int32_t WorkspaceView::DrawDescription(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownDevice& _device,
                                            std::int32_t _width) noexcept
{
  std::int32_t y =
    MARGIN + _maker.Paragraph(Filled("What is known of {}", {DeviceWords(_workspace, _device.device)}), MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const auto head = [&](std::string_view _words)
  {
    y += 8;
    _maker.Line(_words, MARGIN, y, _width, SECTION);
    y += 24;
  };
  // A field and its button beside each other.
  const auto type = [&](Control _field, std::string_view _hint, Control _save)
  {
    constexpr std::string_view SAVE = "Save";
    const std::int32_t saveWidth = WidthAtMost(SAVE, 14, 700) + 24;
    const Target target{.control = _field, .first = _device.device};
    _maker.Field(target, m_fields[target], _hint, Units(MARGIN, y, _width - saveWidth - 8, FIELD_UNITS));
    _maker.Button({.control = _save, .first = _device.device}, SAVE, MARGIN + _width - saveWidth, y + 2, ButtonLook::Main);
    y += FIELD_UNITS + 8;
  };
  constexpr std::string_view APART = "Your devices say different things, so none of it counts. Keep one, or type another.";
  say("It counts when several of your machines may run something. It lets no machine run anything, and what is not known never speaks for "
      "a machine.",
      QUIET);

  const WorkspaceCore::WrittenOfMachine& written = _device.description.written;
  head("MEASURED");
  say(_device.isThisDevice ? std::string("This is the device you sit at, so nothing is in between.")
      : _device.description.latencyMicroseconds
        ? Filled("A message from this device takes {} there and back.", {LatencyWords(*_device.description.latencyMicroseconds)})
        : std::string("How far it is from this device has not been measured yet."),
      TEXT);

  head("ITS REGION, AS YOU TYPED IT");
  say(written.regions.empty()       ? std::string("Not known.")
      : written.regions.size() == 1 ? RegionWords(written.regions.front())
                                    : std::string(APART),
      written.regions.size() > 1 ? WARNING : TEXT);
  if (written.regions.size() > 1)
  {
    ButtonRow keep(_maker, MARGIN, y, _width);
    for (const Encoding::RegionName& region : written.regions)
    {
      const std::string words = RegionWords(region);
      keep.Add({.control = Control::KeepRegion, .first = _device.device, .number = NumberOfText(words)}, Filled("Keep {}", {words}));
    }
    y = keep.Below();
  }
  type(Control::RegionField, "Small letters, digits and hyphens, like eu-west", Control::SaveRegion);

  head("WHAT IT COSTS, AS YOU TYPED IT");
  say(written.costsMicrocentsPerHour.empty()       ? std::string("Not known.")
      : written.costsMicrocentsPerHour.size() == 1 ? CostWords(written.costsMicrocentsPerHour.front())
                                                   : std::string(APART),
      written.costsMicrocentsPerHour.size() > 1 ? WARNING : TEXT);
  if (written.costsMicrocentsPerHour.size() > 1)
  {
    ButtonRow keep(_maker, MARGIN, y, _width);
    for (const std::uint64_t cost : written.costsMicrocentsPerHour)
    {
      keep.Add({.control = Control::KeepCost, .first = _device.device, .number = NumberOfText(MillionthsWords(cost))},
               Filled("Keep: {}", {CostWords(cost)}));
    }
    y = keep.Below();
  }
  type(Control::CostField, "Cents an hour, like 3.5, or 0", Control::SaveCost);

  head("ITS POWER, AS YOU SAID IT");
  say(written.energies.empty()       ? std::string("Not known.")
      : written.energies.size() == 1 ? std::string(EnergyWords(written.energies.front()))
                                     : std::string("Your devices say different things, so none of it counts. Choose one."),
      written.energies.size() > 1 ? WARNING : TEXT);
  say("Nothing measures it, so it stays as you said it when the plug is pulled.", QUIET);
  ButtonRow power(_maker, MARGIN, y, _width);
  for (const EnergyState energy : {EnergyState::Mains, EnergyState::Battery, EnergyState::BatteryLow})
  {
    power.Add({.control = Control::SetEnergy, .first = _device.device, .number = std::to_underlying(energy)}, EnergyWords(energy),
              written.energies == std::vector{energy} ? ButtonLook::Main : ButtonLook::Plain);
  }
  y = power.Below() + 8;
  ButtonRow back(_maker, MARGIN, y, _width);
  // The number tells it from the button at the side, since no two things in a list are the same target.
  back.Add({.control = Control::OpenDevices, .number = 1}, "Back");
  return back.Below();
}

std::int32_t WorkspaceView::DrawWeights(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _y, std::int32_t _width) noexcept
{
  std::int32_t y = _y;
  _maker.Line("WHAT COUNTS WHERE SEVERAL MACHINES MAY RUN SOMETHING", MARGIN, y, _width, SECTION);
  y += 24;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const std::vector<RankingWeights>& yours = _workspace.weights;
  if (yours.size() > 1)
  {
    say("Your devices set this differently, so the usual counts. Set one of these again.", WARNING);
  }
  else
  {
    say(yours.empty() ? "You set nothing, so the usual counts: work goes to where its data is, and the rest decides between equals."
                      : "As you set it, on all your devices:",
        TEXT);
  }
  struct Row
  {
    Weighed what;
    std::string_view words;
  };
  for (const Row& row : {Row{Weighed::Data, "That the data is there"}, Row{Weighed::Latency, "How near it is"},
                         Row{Weighed::Cost, "What it costs"}, Row{Weighed::Energy, "Its power"}})
  {
    _maker.Line(row.words, MARGIN, y + 6, 200, TEXT);
    ButtonRow amounts(_maker, MARGIN + 208, y, _width - 208);
    for (const Amount& amount : AMOUNTS)
    {
      const bool isSet = yours.size() == 1 && WeightOf(yours.front(), row.what) == amount.weight;
      amounts.Add({.control = Control::SetWeight, .number = (std::uint32_t{std::to_underlying(row.what)} << 16U) | amount.weight},
                  amount.words, isSet ? ButtonLook::Main : ButtonLook::Plain);
    }
    y = amounts.Below();
  }
  if (!yours.empty())
  {
    ButtonRow usual(_maker, MARGIN, y, _width);
    usual.Add({.control = Control::UsualWeights}, "Go back to the usual");
    y = usual.Below();
  }
  return y;
}

bool WorkspaceView::ActOnPlacement(const Target& _target, const ShownWorkspace& _workspace) noexcept
{
  const auto describe =
    [&](std::optional<Encoding::RegionName> _region, std::optional<std::uint64_t> _cost, std::optional<EnergyState> _energy)
  {
    StopTyping();
    m_wish = DescribeWish{.machine = _target.first, .region = std::move(_region), .costMicrocentsPerHour = _cost, .energy = _energy};
  };
  const auto typed = [&](Control _field) { return Trimmed(m_fields[{.control = _field, .first = _target.first}].text); };
  switch (_target.control)
  {
  case Control::Prefer:
    m_wish = PreferWish{.object = _target.first, .machine = _target.second};
    return true;
  case Control::PreferNone:
    m_wish = PreferWish{.object = _target.first, .machine = std::nullopt};
    return true;
  case Control::OpenDescription:
    StopTyping();
    m_described = _target.first;
    m_page = Page::Description;
    m_main.at = 0;
    return true;
  case Control::SaveRegion:
  case Control::KeepRegion:
  {
    const std::string* const kept = _target.control == Control::KeepRegion ? TextOf(_target.number) : nullptr;
    const std::string words = kept != nullptr ? *kept : typed(Control::RegionField);
    Encoding::RegionName region(words.begin(), words.end());
    if (Encoding::IsRegionName(region))
    {
      m_fields.erase({.control = Control::RegionField, .first = _target.first});
      describe(std::move(region), std::nullopt, std::nullopt);
    }
    else
    {
      Say("A region is at most 32 small letters, digits and hyphens.", true);
    }
    return true;
  }
  case Control::SaveCost:
  case Control::KeepCost:
  {
    const std::string* const kept = _target.control == Control::KeepCost ? TextOf(_target.number) : nullptr;
    if (const auto cost = ReadCost(kept != nullptr ? *kept : typed(Control::CostField)))
    {
      m_fields.erase({.control = Control::CostField, .first = _target.first});
      describe(std::nullopt, cost, std::nullopt);
    }
    else
    {
      Say("Type the cents for an hour, like 3.5, or 0 where it costs you nothing.", true);
    }
    return true;
  }
  case Control::SetEnergy:
    describe(std::nullopt, std::nullopt, static_cast<EnergyState>(_target.number));
    return true;
  case Control::SetWeight:
  {
    const RankingWeights from = _workspace.weights.empty() ? FIRST_WEIGHTS : _workspace.weights.front();
    m_wish = SetWeightsWish{With(from, static_cast<Weighed>(_target.number >> 16U), static_cast<std::uint16_t>(_target.number & 0xFFFFU))};
    return true;
  }
  case Control::UsualWeights:
    m_wish = SetWeightsWish{std::nullopt};
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
