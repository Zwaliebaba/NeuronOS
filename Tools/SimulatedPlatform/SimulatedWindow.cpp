// Tools/SimulatedPlatform/SimulatedWindow.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/SimulatedWindow.h"

#include "Platform/Event.h"
#include "Tools/SimulatedPlatform/SimulatedPort.h"

#include <optional>
#include <utility>
#include <variant>

namespace Neuron::SimulatedPlatform
{

SimulatedWindow::SimulatedWindow(Schedule& _schedule, const WindowSettings& _settings, SimulatedPort& _holder, Platform::WindowId _id,
                                 std::string_view _title) noexcept
  : m_schedule(_schedule),
    m_settings(_settings),
    m_holder(_holder),
    m_id(_id),
    m_title(_title),
    m_queue(_id)
{
}

void SimulatedWindow::Open() noexcept
{
  Do(
    [this](Platform::InputQueue& _queue) noexcept
    {
      _queue.Show(true);
      _queue.Focus(true);
      _queue.Change(m_settings.widthPixels, m_settings.heightPixels, m_settings.dotsPerInch);
    });
}

std::expected<void, Platform::PortFault> SimulatedWindow::ShowFrame(const Platform::Frame& _frame,
                                                                    const Platform::PixelRectangle& _changed) noexcept
{
  if (!m_isOpen || !Platform::IsFrame(_frame, _changed))
    return std::unexpected(Platform::PortFault::Invalid);
  if (m_isFrameOut)
    return std::unexpected(Platform::PortFault::Full);
  const bool isSameSize = m_frameWidthPixels == _frame.widthPixels && m_frameHeightPixels == _frame.heightPixels;
  const Platform::PixelRectangle whole{.left = 0, .top = 0, .widthPixels = _frame.widthPixels, .heightPixels = _frame.heightPixels};
  m_isFrameOut = true;
  m_frameWidthPixels = _frame.widthPixels;
  m_frameHeightPixels = _frame.heightPixels;
  m_schedule.At(m_schedule.Later(m_settings.frame),
                [window = weak_from_this().lock(), part = Platform::CopyPart(_frame, isSameSize ? _changed : whole)]() noexcept
                {
                  if (window->m_isClosed)
                    return;
                  Platform::PutPart(window->m_shown, part);
                  window->Do([](Platform::InputQueue& _queue) noexcept { _queue.FinishFrame(); });
                });
  return {};
}

void SimulatedWindow::Close() noexcept
{
  m_isClosed = true;
}

Platform::WindowId SimulatedWindow::Id() const noexcept
{
  return m_id;
}

const std::string& SimulatedWindow::Title() const noexcept
{
  return m_title;
}

const Platform::KeptFrame& SimulatedWindow::Shown() const noexcept
{
  return m_shown;
}

/// Has one event on its way for as long as there is something to take, as the Windows port has one completion.
void SimulatedWindow::AnnounceIfNew() noexcept
{
  if (m_isClosed || m_announced || m_queue.IsEmpty())
    return;
  m_announced = true;
  m_schedule.At(m_schedule.Later(m_settings.input),
                [window = weak_from_this().lock()]() noexcept
                {
                  window->m_holder.Arrive(
                    [window]() noexcept -> std::optional<Platform::Event>
                    {
                      if (window->m_isClosed)
                        return std::nullopt;
                      window->m_announced = false;
                      const auto event = window->m_queue.Take();
                      window->AnnounceIfNew();
                      if (event && std::holds_alternative<Platform::WindowChanged>(*event))
                        window->m_isOpen = true;
                      if (event && std::holds_alternative<Platform::FrameShown>(*event))
                        window->m_isFrameOut = false;
                      return event;
                    });
                });
}

} // namespace Neuron::SimulatedPlatform
