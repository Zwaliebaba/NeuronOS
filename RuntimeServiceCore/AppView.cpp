// RuntimeServiceCore/AppView.cpp
//
// What the runtime does for Apps/Nc/NcView.h: the view of an app, which a person opens, uses and closes (ADR-107).
#include "pch.h"
#include "Crypto/HashKind.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "RuntimeServiceCore/CallParts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The places of the operations in the interface, which are part of its hash.
constexpr std::uint32_t VIEW_SHOW = 0;
constexpr std::uint32_t VIEW_NEXT = 1;
/// What waits for a view that doesn't ask.
constexpr std::size_t VIEW_EVENTS_MAX = 256;

} // namespace

void RuntimeCore::OpenView(ViewToOpen _view, const Moment& _now) noexcept
{
  CloseView(_now);
  if (!m_keeping)
  {
    m_outputs.emplace_back(ViewEnded{.app = _view.app, .outcome = PCode::Outcome::Busy, .detail = 0});
    return;
  }
  // Another run each time, and never the one before taken up again: what the person did then is over. So it can't write
  // under the IDs the last one wrote under, as a program that is started again does. The two names together are longer than
  // what DeriveIntent hashes, and shorter than any record of a program.
  std::vector<std::uint8_t> names(_view.app.begin(), _view.app.end());
  names.insert(names.end(), _view.task.begin(), _view.task.end());
  const Crypto::Hash256 intent = Encoding::DeriveIntent(Crypto::HashOf(Crypto::HashKind::Intent, names), WallNanoseconds());
  // Which component it is, and what it is handed, is known once the app is read.
  Encoding::StartedProgram program{.component = {},
                                   .app = _view.app,
                                   .holder = {.kind = Encoding::PrincipalKind::Device, .name = _view.device},
                                   .arguments = {},
                                   .imports = {}};
  m_openView = m_lastServing + 1; // it may have ended before the next line
  if (Serving* const serving = ServingOf(StartProgram(0, intent, std::move(program))))
  {
    const ViewEvent room{.kind = ViewEventKind::Room, .across = _view.widthSteps, .down = _view.heightSteps};
    serving->view = std::move(_view);
    AddViewEvent(*serving, room);
  }
  Settle();
}

void RuntimeCore::HandToView(Serving& _serving) noexcept
{
  const LoadedApp* const app = _serving.app ? _serving.app->Loaded() : nullptr;
  if (app == nullptr || !_serving.program || !_serving.view)
  {
    return;
  }
  const auto plan = PlanView(app->manifest, _serving.binding.app, _serving.view->objects, _serving.view->chosen, m_settings.interfaces);
  auto imports = plan ? ImportsOfView(app->manifest, *plan, m_settings.interfaces) : std::nullopt;
  if (!imports)
  {
    FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::WrongInterface));
    return;
  }
  for (Encoding::ProgramImport& import : *imports)
  {
    auto* const object = std::get_if<Encoding::ActiveObjectImport>(&import);
    const auto granted =
      object == nullptr
        ? _serving.granted.end()
        : std::ranges::find_if(
            _serving.granted, [object](const Encoding::GrantedCapability& _granted)
            { return _granted.capability.object == object->capability.object && (_granted.rights & Encoding::RIGHT_INVOKE) != 0; });
    if (granted != _serving.granted.end())
    {
      object->capability = granted->capability;
    }
  }
  _serving.program->imports = *std::move(imports);
  _serving.isHanded = true;
  ListTargets(_serving, *app);
  ReadNextTarget(_serving);
}

void RuntimeCore::CloseView(const Moment& _now) noexcept
{
  m_now = _now;
  Serving* const serving = ServingOf(m_openView);
  m_openView = 0;
  if (serving == nullptr)
  {
    return;
  }
  // It may have a write under way, so it is told first. It gets no more than a moment for it.
  AddViewEvent(*serving, {.kind = ViewEventKind::Closed});
  serving->deadlineNanoseconds = std::min(serving->deadlineNanoseconds, After(m_now.monotonicNanoseconds, m_settings.viewEndNanoseconds));
  Settle();
}

void RuntimeCore::OnViewEvent(ViewEvent _event, const Moment& _now) noexcept
{
  m_now = _now;
  if (Serving* const serving = ServingOf(m_openView))
  {
    AddViewEvent(*serving, std::move(_event));
    Settle();
  }
}

void RuntimeCore::AddViewEvent(Serving& _serving, ViewEvent _event) noexcept
{
  const auto add = [](auto& _events, ViewEvent&& _new)
  {
    if (_events.size() >= VIEW_EVENTS_MAX)
    {
      // It doesn't keep up. What is lost may be the end of a press, so none of them counts, and it learns the last size.
      ViewEvent room;
      for (ViewEvent& event : _events)
      {
        room = event.kind == ViewEventKind::Room ? std::move(event) : std::move(room);
      }
      _events.clear();
      _events.push_back({.kind = ViewEventKind::PressesLost});
      if (room.kind == ViewEventKind::Room)
      {
        _events.push_back(std::move(room));
      }
    }
    _events.push_back(std::move(_new));
  };
  for (Binding& binding : _serving.handles)
  {
    if (auto* const view = std::get_if<ViewBinding>(&binding))
    {
      add(view->events, std::move(_event));
      TellView(_serving);
      return;
    }
  }
  add(_serving.eventsBefore, std::move(_event));
}

void RuntimeCore::ViewCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (_serving.callOut->deadlineNanoseconds == Ipc::NO_DEADLINE)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (request.operation == VIEW_NEXT && request.values.size() == 4)
  {
    TellView(_serving);
    return;
  }
  if (request.operation != VIEW_SHOW || request.values.size() < 4 || U32At(request.values, 0) != request.values.size() - 4)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (request.values.size() - 4 > Encoding::SHOWN_LIST_BYTES_MAX)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
    return;
  }
  // One that was closed shows nothing any more, and hears so from its next event.
  if (_serving.id == m_openView)
  {
    m_outputs.emplace_back(ViewShown{.app = _serving.binding.app, .list = {request.values.begin() + 4, request.values.end()}});
  }
  AnswerCallOut(_serving, PCode::Outcome::Done, 0);
}

void RuntimeCore::TellView(Serving& _serving) noexcept
{
  if (!_serving.callOut || _serving.callOut->request.operation != VIEW_NEXT)
  {
    return;
  }
  auto* const view = std::get_if<ViewBinding>(&_serving.handles[_serving.callOut->binding]);
  if (view == nullptr || view->events.empty())
  {
    return;
  }
  const ViewEvent& event = view->events.front();
  if (event.text.size() > U32At(_serving.callOut->request.values, 0))
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::ResultTooLarge));
    return;
  }
  std::vector<std::uint8_t> values;
  for (const std::uint32_t number :
       {static_cast<std::uint32_t>(event.kind), event.item, event.textOffset, event.button, event.key, event.modifiers,
        static_cast<std::uint32_t>(event.across), static_cast<std::uint32_t>(event.down), static_cast<std::uint32_t>(event.text.size())})
  {
    AppendU32(values, number);
  }
  values.insert(values.end(), event.text.begin(), event.text.end());
  view->events.erase(view->events.begin());
  AnswerCallOut(_serving, PCode::Outcome::Done, 0, std::move(values));
}

} // namespace Neuron::RuntimeServiceCore
