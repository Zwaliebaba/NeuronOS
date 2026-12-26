// Views/AppParts.cpp
//
// The apps of a task (ADR-097), and the one that is being brought into it (ADR-142): the door, what became of it, and
// the versions of an app that can be published once more. What an app says of itself is said to be its own word.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Views/NameWords.h"
#include "Views/PageParts.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Neuron::Views
{
namespace
{

constexpr TextLook BAD{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};

[[nodiscard]] std::string MakerWords(const std::optional<Encoding::AppPublisher>& _publisher) noexcept
{
  return _publisher ? Filled("By “{}”, key {}", {Readable(_publisher->name), ShortWords(_publisher->keys)})
                    : std::string("Nobody but you signed it");
}

[[nodiscard]] std::string AppWords(const ShownWorkspace& _workspace, const Crypto::Hash256& _app) noexcept
{
  const std::string names = NamesOf(_workspace, _app);
  return names.empty() ? Filled("App {}", {ShortWords(_app)}) : names;
}

/// Whether nothing is wrong with how it ended.
[[nodiscard]] bool IsQuietEnd(PackageEnd _end) noexcept
{
  return _end == PackageEnd::NobodyCame || _end == PackageEnd::AlreadyNewest || _end == PackageEnd::Expired || _end == PackageEnd::TooSoon;
}

[[nodiscard]] bool IsAtRest(const ShownPackage& _package) noexcept
{
  return _package.step == PackageStep::Shut || _package.step == PackageStep::Published;
}

} // namespace

const ShownApp* FindApp(const ShownWorkspace& _workspace, const Crypto::Hash256& _app) noexcept
{
  const auto found = std::ranges::find(_workspace.apps, _app, &ShownApp::app);
  return found != _workspace.apps.end() ? &*found : nullptr;
}

const ShownView* FindView(const ShownTask& _task, const Crypto::Hash256& _app) noexcept
{
  const auto found = std::ranges::find(_task.views, _app, &ShownView::app);
  return found != _task.views.end() ? &*found : nullptr;
}

bool CanBeOpened(const ShownView& _view) noexcept
{
  return _view.isFit && std::ranges::all_of(_view.needs, [](const ShownViewNeed& _need) { return _need.object.has_value(); });
}

bool MayPublishHere(const ShownWorkspace& _workspace) noexcept
{
  return std::ranges::any_of(_workspace.devices,
                             [](const ShownDevice& _device)
                             {
                               return _device.isThisDevice && _device.role == Encoding::DeviceRole::Home && _device.isInteractive &&
                                      !_device.isRemoved && !_device.isSuspended;
                             });
}

std::optional<std::string> ImportWords(const PackageImport& _import, const ShownWorkspace& _workspace) noexcept
{
  if (!_import.isNeuronCores)
  {
    const bool isWriting = std::ranges::contains(_import.shape.operations, PCode::OperationKind::Write);
    return Filled("To call another app’s object, which you choose later. It can {}. The kind of object:\n{}",
                  {isWriting ? "read and change things there" : "only read there", LongWords(_import.shape.hash)});
  }
  const auto known = std::ranges::find(_workspace.interfaces, _import.shape.hash, &KnownInterface::hash);
  if (known == _workspace.interfaces.end())
  {
    return std::nullopt;
  }
  switch (known->use)
  {
  case InterfaceUse::Console:
    return "To write text on the console of the machine it runs on";
  case InterfaceUse::Counter:
    return "To read the count in its own object, and to add to it";
  case InterfaceUse::Value:
    return "To read what is in its own object, and to replace it";
  case InterfaceUse::Keeper:
    return "To have a call that didn’t get through sent again later, without you";
  case InterfaceUse::Watch:
    return "To be told when an object that it was handed changes";
  case InterfaceUse::View:
    return "To draw in a frame in its task, and to get what you press and type there";
  }
  return std::nullopt;
}

std::string_view PackageEndWords(PackageEnd _end) noexcept
{
  switch (_end)
  {
  case PackageEnd::None:
    break;
  case PackageEnd::NotHere:
    return "Only a device that keeps all your work, and that someone sits at, can bring in an app.";
  case PackageEnd::TooSoon:
    return "The door was open a moment ago. Try again in ten seconds.";
  case PackageEnd::NameTaken:
    return "Another program on this PC has taken the door’s name, so the door was not opened. End that program first.";
  case PackageEnd::NotStarted:
    return "The door could not be opened. Try again.";
  case PackageEnd::NobodyCame:
    return "Nobody came in five minutes, and the door is shut again.";
  case PackageEnd::NothingWhole:
    return "A program used the door and brought no whole package. If HandIn told you that it found no door, another program of your "
           "account "
           "was there first.";
  case PackageEnd::TooLarge:
    return "The package is too large. 64 MiB is the most.";
  case PackageEnd::NotAPackage:
    return "What came is not the package of an app.";
  case PackageEnd::ForLaterVersion:
    return "This app is made for a later version of NeuronCore.";
  case PackageEnd::WrongSignature:
    return "The signature on the package is not of the publisher that it names. It was changed after it was signed, or never was theirs.";
  case PackageEnd::WrongComponent:
    return "A part of the app is not what the package says it is. It is damaged, or was changed.";
  case PackageEnd::WrongLinks:
    return "The parts of this app don’t fit together. Its maker has to mend that.";
  case PackageEnd::AsksTooMuch:
    return "This app asks for more different things than a question can show you, so it is not asked.";
  case PackageEnd::AlreadyNewest:
    return "You have this version already, and it is the newest.";
  case PackageEnd::Broken:
    return "What reads packages here said something that is not so. That is a fault of NeuronCore’s or an attack. Nothing was brought in.";
  case PackageEnd::ComponentRefused:
    return "After your yes, a part of the app turned out not to be what it was said to be. That is a fault of NeuronCore’s or an attack. "
           "Nothing was published.";
  case PackageEnd::NotInStore:
    return "That version can’t be read on this device.";
  case PackageEnd::Expired:
    return "The package waited for an hour and is gone. To bring it in, begin again.";
  }
  return {};
}

std::int32_t WorkspaceView::DrawApps(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task, std::int32_t _y,
                                     std::int32_t _width) noexcept
{
  const bool mayPublish = MayPublishHere(_workspace);
  const bool isHere = _workspace.package.task == _task.task && (_workspace.package.step != PackageStep::Shut || //
                                                                _workspace.package.end != PackageEnd::None);
  if (_task.apps.empty() && !mayPublish && !isHere)
  {
    return _y;
  }
  std::int32_t y = _y;
  _maker.Line("APPS", MARGIN, y, _width, SECTION);
  y += 24;
  for (const Crypto::Hash256& app : _task.apps)
  {
    const std::string words = AppWords(_workspace, app);
    const ShownView* const view = FindView(_task, app);
    if (view != nullptr && CanBeOpened(*view))
    {
      const bool isOpen = m_app == app;
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = isOpen ? Control::CloseApp : Control::OpenApp, .first = app, .second = _task.task},
              Filled("{} {}", {isOpen ? "Close" : "Open", words}));
      y = row.Below();
    }
    else
    {
      _maker.Line(words, MARGIN, y, _width, TEXT);
      y += 24;
    }
    if (view != nullptr)
    {
      y = DrawNeeds(_maker, _workspace, _task, *view, y, _width);
    }
    if (const ShownApp* known = FindApp(_workspace, app))
    {
      if (known->isByStranger)
      {
        y += _maker.Paragraph("The version of it that counts now is not known to be by the maker of this app. So it is not opened.", MARGIN,
                              y, _width, BAD) +
             8;
      }
      y = DrawVersions(_maker, _workspace, *known, y, _width);
    }
  }
  return DrawPackage(_maker, _workspace, _task.task, y, _width);
}

std::int32_t WorkspaceView::DrawNeeds(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task, const ShownView& _view,
                                      std::int32_t _y, std::int32_t _width) noexcept
{
  std::int32_t y = _y;
  const auto say = [&](std::string_view _words) { y += _maker.Paragraph(_words, MARGIN, y, _width, TEXT) + 8; };
  if (!_view.isFit)
  {
    say("It has something to show, but asks for what no view can have, so it can’t be opened. Its maker has to mend that.");
    return y;
  }
  for (const ShownViewNeed& need : _view.needs)
  {
    const bool isWriting = std::ranges::contains(need.shape.operations, PCode::OperationKind::Write);
    if (need.fitting.empty())
    {
      if (!need.isOwn)
      {
        say(Filled("To open it, it needs another app’s object, and this task has none of that kind:\n{}", {LongWords(need.shape.hash)}));
      }
      else if (need.isBeingMade)
      {
        say("The object that it needs is being made …");
      }
      else if (!need.canBeMade)
      {
        say(_task.isDecidedHere
              ? std::string("To open it, it needs an object of its own, and this task has none. One can’t be made by a press.")
              : Filled("To open it, it needs an object of its own, and this task has none. Make one at {}, which decides this task.",
                       {DeviceWords(_workspace, _task.decidedBy)}));
      }
      else
      {
        say("To open it, it needs an object of its own to keep things in, and this task has none. It will run on your devices, and on no "
            "node.");
        ButtonRow row(_maker, MARGIN, y, _width);
        row.Add({.control = Control::MakeForView, .first = need.shape.hash, .second = _view.app}, "Make one");
        y = row.Below() + 4;
      }
      continue;
    }
    if (need.isOwn && need.fitting.size() == 1)
    {
      continue; // there is nothing to choose
    }
    say(need.isOwn ? "This task has more than one of its objects. Choose the one it opens:"
                   : Filled("It asks for another app’s object. It can {}. Choose which:",
                            {isWriting ? "read and change things there" : "only read there"}));
    ButtonRow picks(_maker, MARGIN, y, _width);
    for (const auto& [object, app] : need.fitting)
    {
      const auto shown = std::ranges::find(_task.objects, object, &ShownObject::object);
      const std::string words = shown != _task.objects.end() ? ObjectWords(_workspace, *shown) : Filled("Object {}", {ShortWords(object)});
      picks.Add({.control = Control::PickForView, .first = object, .second = _view.app},
                need.isOwn ? words : Filled("{}, of {}", {words, AppWords(_workspace, app)}),
                need.object == object ? ButtonLook::Main : ButtonLook::Plain);
    }
    y = picks.Below() + 4;
  }
  return y;
}

std::int32_t WorkspaceView::DrawVersions(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownApp& _app, std::int32_t _y,
                                         std::int32_t _width) noexcept
{
  std::int32_t y = _y;
  // While another package is here, to offer this one would drop it.
  const bool mayOffer = MayPublishHere(_workspace) && IsAtRest(_workspace.package);
  const auto newestCount = std::ranges::count(_app.versions, true, &ShownAppVersion::isNewest);
  if (newestCount == 1)
  {
    const ShownAppVersion& newest = *std::ranges::find(_app.versions, true, &ShownAppVersion::isNewest);
    // Each on lines of its own, and whole: a long name must not push out of sight who made it.
    y += _maker.Paragraph(MakerWords(newest.publisher), MARGIN, y, _width, QUIET) + 4;
    y += _maker.Paragraph(Filled("Calls itself “{}”, version {}.", {Readable(newest.name), std::to_string(newest.version)}), MARGIN, y,
                          _width, QUIET) +
         8;
    ButtonRow row(_maker, MARGIN, y, _width);
    // In order, so the last of the others is the one before.
    const auto before =
      std::ranges::find_last_if(_app.versions, [](const ShownAppVersion& _version) { return !_version.isNewest && _version.isByMaker; });
    if (mayOffer && !before.empty())
    {
      row.Add({.control = Control::OfferVersion, .first = before.front().change, .second = _app.app},
              Filled("Go back to version {} …", {std::to_string(before.front().version)}));
    }
    return row.Below();
  }
  if (newestCount == 0)
  {
    return y;
  }
  y += _maker.Paragraph("Two devices published a version of this app while they were apart. Until you choose one, both count.", MARGIN, y,
                        _width, TEXT) +
       8;
  const std::int32_t inside = _width - 2 * CARD_PADDING;
  for (const ShownAppVersion& version : _app.versions)
  {
    if (!version.isNewest)
    {
      continue;
    }
    _maker.Begin({.control = Control::Card, .first = version.change, .second = _app.app}, Units(MARGIN, y, _width, 1),
                 Plain(Drawing::Role::Group, LongWords(version.number)));
    const std::size_t ground = _maker.Reserve();
    std::int32_t inner = CARD_PADDING;
    const auto say = [&](std::string_view _words, const TextLook& _look)
    { inner += _maker.Paragraph(_words, CARD_PADDING, inner, inside, _look) + 4; };
    say(MakerWords(version.publisher), BOLD);
    say(Filled("Version {} by its own count, calls itself “{}”", {std::to_string(version.version), Readable(version.name)}), TEXT);
    say(LongWords(version.number), QUIET);
    for (const PackageImport& import : version.imports)
    {
      if (import.isNew)
      {
        say(Filled("Asks for what the other doesn’t: {}", {ImportWords(import, _workspace).value_or(LongWords(import.shape.hash))}), TEXT);
      }
    }
    if (!version.isByMaker)
    {
      say("It is not by the maker of this app, so it can’t be chosen. The device that published it may be in other hands.", BAD);
    }
    inner += 4;
    ButtonRow row(_maker, CARD_PADDING, inner, inside);
    if (version.isByMaker && mayOffer)
    {
      row.Add({.control = Control::OfferVersion, .first = version.change, .second = _app.app}, "Go on with this one …");
    }
    inner = row.Below() + CARD_PADDING - 8;
    _maker.Resize(_width, inner);
    _maker.FillReserved(ground, Units(0, 0, _width, inner), 10, Palette::CARD);
    _maker.End();
    y += inner + GAP;
  }
  return y;
}

std::int32_t WorkspaceView::DrawPackage(ListMaker& _maker, const ShownWorkspace& _workspace, const Crypto::Hash256& _task, std::int32_t _y,
                                        std::int32_t _width) noexcept
{
  const ShownPackage& package = _workspace.package;
  std::int32_t y = _y;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  if (package.task != _task && !IsAtRest(package))
  {
    say("An app is being brought into another task. Finish that first.", QUIET);
    return y;
  }
  if (package.task == _task)
  {
    switch (package.step)
    {
    case PackageStep::Shut:
      if (const std::string_view words = PackageEndWords(package.end); !words.empty())
      {
        say(words, IsQuietEnd(package.end) ? TEXT : BAD);
      }
      break;
    case PackageStep::Opening:
      say("The door is being opened …", TEXT);
      break;
    case PackageStep::Open:
      say("The door is open for five minutes, and for one package.", BOLD);
      say("On this PC, run HandIn with the folder of this installation and the package’s file:", TEXT);
      say("HandIn --installation \"C:\\NeuronCore\\home\" \"C:\\Apps\\Board.package\"", BOLD);
      break;
    case PackageStep::Reading:
      say("A package is being read …", TEXT);
      break;
    case PackageStep::Arrived:
      say("An app is here and waits for you, for an hour at most. Nothing of it was started or stored.", BOLD);
      break;
    case PackageStep::Publishing:
      say("It is held against what it says of itself, and then published …", TEXT);
      break;
    case PackageStep::Published:
      say("It was brought in. Your other devices get it when they sync.", TEXT);
      break;
    }
  }
  ButtonRow row(_maker, MARGIN, y, _width);
  if (IsAtRest(package))
  {
    if (MayPublishHere(_workspace))
    {
      row.Add({.control = Control::BringInApp, .first = _task}, "Bring in an app");
    }
    return row.Below() + 4;
  }
  if (package.step == PackageStep::Publishing)
  {
    return y + 4;
  }
  if (package.step != PackageStep::Arrived || !package.facts)
  {
    row.Add({.control = Control::DropPackage}, package.step == PackageStep::Reading ? "Drop it" : "Shut the door");
    return row.Below() + 4;
  }

  const PackageFacts& facts = *package.facts;
  if (package.isAskedAgain)
  {
    say("Something that the question said is no longer so, so nothing was published. Look at it again.", BAD);
  }
  if (!_workspace.packageTrouble.empty())
  {
    say(Filled("It was not published. {}", {_workspace.packageTrouble}), BAD);
  }
  const bool isUnsigned = !facts.manifest.publisher;
  if (!facts.isFromStore && (isUnsigned ? !facts.candidates.empty() : facts.candidates.size() > 1))
  {
    say(isUnsigned ? "Nobody signed it, and you have apps like it that nobody signed either. Say which one it is a version of, if any:"
                   : "You have this app more than once. Say which one this version is for:",
        TEXT);
    ButtonRow picks(_maker, MARGIN, y, _width);
    if (isUnsigned)
    {
      picks.Add({.control = Control::PickNewApp}, "A new app", !facts.app ? ButtonLook::Main : ButtonLook::Plain);
    }
    for (const PackageApp& app : facts.candidates)
    {
      picks.Add({.control = Control::PickApp, .first = app.app},
                Filled("A version of app {}, “{}” {}", {ShortWords(app.app), Readable(app.name), std::to_string(app.version)}),
                facts.app == app.app ? ButtonLook::Main : ButtonLook::Plain);
    }
    y = picks.Below() + 4;
  }
  ButtonRow answers(_maker, MARGIN, y, _width);
  answers.Add({.control = Control::LookAtPackage}, "Look at it …", ButtonLook::Main);
  answers.Add({.control = Control::DropPackage}, "Drop it");
  return answers.Below() + 4;
}

bool WorkspaceView::ActOnPackage(const Target& _target) noexcept
{
  switch (_target.control)
  {
  case Control::BringInApp:
    m_wish = BringInAppWish{.task = _target.first};
    return true;
  case Control::DropPackage:
    m_wish = DropPackageWish{};
    return true;
  case Control::LookAtPackage:
    m_wish = LookAtPackageWish{};
    return true;
  case Control::PickApp:
    m_wish = PickAppWish{.app = _target.first};
    return true;
  case Control::PickNewApp:
    m_wish = PickAppWish{};
    return true;
  case Control::PickForView:
    if (m_task)
    {
      m_app.reset(); // it is another run from now on
      m_wish = PickForViewWish{.task = *m_task, .app = _target.second, .object = _target.first};
    }
    return true;
  case Control::MakeForView:
    if (m_task)
    {
      m_wish = MakeForViewWish{.task = *m_task, .app = _target.second, .interfaceHash = _target.first};
    }
    return true;
  case Control::OfferVersion:
    if (m_task)
    {
      m_wish = OfferVersionWish{.app = _target.second, .change = _target.first, .task = *m_task};
    }
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
