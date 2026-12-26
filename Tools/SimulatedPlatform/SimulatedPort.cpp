// Tools/SimulatedPlatform/SimulatedPort.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/SimulatedPort.h"

#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <cstdlib>
#include <new>
#include <utility>

namespace Neuron::SimulatedPlatform
{

namespace
{

// What the end of a line adds to it while it waits, as on Windows.
constexpr std::size_t CONSOLE_LINE_END_BYTES = 2;
// No two processes' monotonic clocks agree, not even on one machine: each starts at up to this, and not at zero.
constexpr std::uint64_t MONOTONIC_START_NANOSECONDS_MAX = 1'000'000'000'000'000;

/// 1 to _bytesMax ASCII letters and digits.
bool IsName(std::string_view _name, std::size_t _bytesMax) noexcept
{
  return !_name.empty() && _name.size() <= _bytesMax &&
         std::ranges::all_of(_name,
                             [](char _character)
                             {
                               return (_character >= 'A' && _character <= 'Z') || (_character >= 'a' && _character <= 'z') ||
                                      (_character >= '0' && _character <= '9');
                             });
}

/// How many bytes the UTF-8 character at the front of _text is, or 0 if there is none that is well formed (The Unicode
/// Standard, table 3-7).
std::size_t CharacterBytes(std::string_view _text) noexcept
{
  const auto byteAt = [&](std::size_t _index) noexcept { return static_cast<std::uint8_t>(_text[_index]); };
  const std::uint8_t first = byteAt(0);
  if (first < 0x80)
    return 1;
  const std::size_t length = first >= 0xC2 && first <= 0xDF ? 2 : (first & 0xF0u) == 0xE0 ? 3 : first >= 0xF0 && first <= 0xF4 ? 4 : 0;
  if (length == 0 || _text.size() < length)
    return 0;
  // Only the second byte has a range of its own: it is what rules out surrogates, overlong forms and what is past U+10FFFF.
  const std::uint8_t lowest = first == 0xE0 ? 0xA0 : first == 0xF0 ? 0x90 : 0x80;
  const std::uint8_t highest = first == 0xED ? 0x9F : first == 0xF4 ? 0x8F : 0xBF;
  if (byteAt(1) < lowest || byteAt(1) > highest)
    return 0;
  for (std::size_t index = 2; index < length; ++index)
    if ((byteAt(index) & 0xC0u) != 0x80)
      return 0;
  return length;
}

/// A line a person can be shown: valid UTF-8, with no control character in it.
bool IsLine(std::string_view _text) noexcept
{
  while (!_text.empty())
  {
    const auto first = static_cast<std::uint8_t>(_text.front());
    const std::size_t length = CharacterBytes(_text);
    if (first < 0x20 || first == 0x7F || length == 0)
      return false;
    _text.remove_prefix(length);
  }
  return true;
}

/// Something held by its number, or none.
template <typename T> typename T::mapped_type* Find(T& _held, std::uint32_t _number) noexcept
{
  const auto found = _held.find(_number);
  return found == _held.end() ? nullptr : &found->second;
}

} // namespace

SimulatedPort::SimulatedPort(Simulation& _simulation, ProcessNumber _number, MachineNumber _machine, std::string_view _program) noexcept
  : m_simulation(_simulation),
    m_number(_number),
    m_machine(_machine),
    m_programName(_program),
    m_monotonicStartNanoseconds(_simulation.m_starts.Next() % MONOTONIC_START_NANOSECONDS_MAX),
    m_random(_simulation.m_starts.Next())
{
}

SimulatedPort::~SimulatedPort() = default;

// ── Waiting ──

Platform::Event SimulatedPort::Wait(std::uint64_t _deadlineNanoseconds) noexcept
{
  // A program that waits inside its turn would stop every other process, and its own events could never come.
  if (!m_byHand || m_simulation.m_current != nullptr)
    std::abort();
  BeginWait(_deadlineNanoseconds);
  m_handEvent = Platform::TimedOut{};
  while (m_waiting && m_simulation.Step())
  {
  }
  m_waiting = false;
  return m_handEvent;
}

void SimulatedPort::BeginWait(std::uint64_t _deadlineNanoseconds) noexcept
{
  // What the last event carried is gone from here on, freed so that AddressSanitizer reports whoever still reads it.
  m_heldBytes = std::vector<std::uint8_t>();
  m_waiting = true;
  m_deadlineNanoseconds = _deadlineNanoseconds;
  // Every wait takes time, however little, so that one that polls does not stop the simulation where it is.
  m_readyNanoseconds = m_simulation.NowNanoseconds() + 1;
  for (const std::uint32_t number : std::exchange(m_freshChannels, {}))
    if (const ChannelEnd* const end = Find(m_channels, number); end != nullptr)
      end->channel->Listen(end->side);
  std::erase_if(m_closingChannels, [](const ChannelEnd& _end) { return !_end.channel->HasUnarrived(_end.side); });
}

std::optional<Platform::Event> SimulatedPort::TakeEvent() noexcept
{
  while (!m_arrivals.empty())
  {
    const Arrival arrival = std::move(m_arrivals.front());
    m_arrivals.pop_front();
    if (auto event = arrival())
      return event;
  }
  if (MonotonicNanoseconds() >= m_deadlineNanoseconds)
    return Platform::TimedOut{};
  return std::nullopt;
}

std::uint64_t SimulatedPort::TurnNanoseconds() const noexcept
{
  if (!m_byHand && m_exitStatus)
    return NEVER;
  if (!m_waiting)
    return m_byHand ? NEVER : m_readyNanoseconds;
  const std::uint64_t ready = std::max(m_readyNanoseconds, m_simulation.NowNanoseconds());
  if (!m_arrivals.empty())
    return ready;
  if (m_deadlineNanoseconds == Platform::WAIT_FOREVER)
    return NEVER;
  if (m_deadlineNanoseconds <= m_monotonicStartNanoseconds)
    return ready;
  const SimulatedClock& clock = m_simulation.MachineOf(m_machine).clock;
  return std::max(ready, clock.TrueNanoseconds(m_deadlineNanoseconds - m_monotonicStartNanoseconds));
}

void SimulatedPort::Arrive(Arrival _arrival) noexcept
{
  if (!m_exitStatus)
    m_arrivals.push_back(std::move(_arrival));
}

std::span<const std::uint8_t> SimulatedPort::Hold(std::vector<std::uint8_t> _bytes) noexcept
{
  m_heldBytes = std::move(_bytes);
  return m_heldBytes;
}

// ── Time ──

std::uint64_t SimulatedPort::MonotonicNanoseconds() const noexcept
{
  return m_monotonicStartNanoseconds + m_simulation.MachineOf(m_machine).clock.CountedNanoseconds(m_simulation.NowNanoseconds());
}

std::int64_t SimulatedPort::WallClockNanoseconds() const noexcept
{
  return m_simulation.MachineOf(m_machine).clock.WallClockNanoseconds(m_simulation.NowNanoseconds());
}

// ── Randomness ──

std::expected<void, Platform::PortFault> SimulatedPort::FillRandom(std::span<std::uint8_t> _bytes) noexcept
{
  for (std::uint8_t& byte : _bytes)
    byte = static_cast<std::uint8_t>(m_random.Next());
  return {};
}

// ── Memory ──

std::expected<Platform::RegionId, Platform::PortFault> SimulatedPort::ReserveRegion(std::uint64_t _sizeBytes) noexcept
{
  if (_sizeBytes == 0)
    return std::unexpected(Platform::PortFault::Invalid);
  if (m_exitStatus || _sizeBytes > m_simulation.m_settings.regionBytesMax - m_regionBytes)
    return std::unexpected(Platform::PortFault::Exhausted);
  std::unique_ptr<std::uint8_t[]> bytes(new (std::nothrow) std::uint8_t[static_cast<std::size_t>(_sizeBytes)]{});
  if (bytes == nullptr)
    return std::unexpected(Platform::PortFault::Exhausted);
  m_regionBytes += _sizeBytes;
  m_regions.emplace(++m_lastRegion, Region{std::move(bytes), _sizeBytes});
  return Platform::RegionId{m_lastRegion};
}

std::span<std::uint8_t> SimulatedPort::RegionBytes(Platform::RegionId _region) noexcept
{
  const Region* const region = Find(m_regions, static_cast<std::uint32_t>(_region));
  if (region == nullptr)
    return {};
  return {region->bytes.get(), static_cast<std::size_t>(region->sizeBytes)};
}

void SimulatedPort::ReleaseRegion(Platform::RegionId _region) noexcept
{
  const auto found = m_regions.find(static_cast<std::uint32_t>(_region));
  if (found == m_regions.end())
    return;
  m_regionBytes -= found->second.sizeBytes;
  m_regions.erase(found);
}

// ── Start-up ──

std::span<const std::uint8_t> SimulatedPort::StartupBytes() const noexcept
{
  return m_startupBytes;
}

std::span<const Platform::ChannelId> SimulatedPort::StartupChannels() const noexcept
{
  return m_startupChannels;
}

// ── IPC ──

Platform::ChannelId SimulatedPort::AddEnd(const ChannelEnd& _end) noexcept
{
  const Platform::ChannelId id{++m_lastChannel};
  _end.channel->Give(_end.side, *this, id);
  m_channels.emplace(m_lastChannel, _end);
  m_freshChannels.push_back(m_lastChannel);
  return id;
}

std::expected<Platform::ChannelPair, Platform::PortFault> SimulatedPort::CreateChannelPair() noexcept
{
  if (m_exitStatus)
    return std::unexpected(Platform::PortFault::Closed);
  const auto channel = std::make_shared<SimulatedChannel>(m_simulation.m_schedule, m_simulation.m_settings.channel);
  const Platform::ChannelId first = AddEnd({channel, ChannelSide::First});
  const Platform::ChannelId second = AddEnd({channel, ChannelSide::Second});
  return Platform::ChannelPair{first, second};
}

std::expected<void, Platform::PortFault> SimulatedPort::Send(Platform::ChannelId _channel, std::span<const std::uint8_t> _bytes) noexcept
{
  const ChannelEnd* const end = Find(m_channels, static_cast<std::uint32_t>(_channel));
  if (end == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  return end->channel->Send(end->side, _bytes);
}

void SimulatedPort::CloseChannel(Platform::ChannelId _channel) noexcept
{
  const auto found = m_channels.find(static_cast<std::uint32_t>(_channel));
  if (found == m_channels.end())
    return;
  const ChannelEnd end = found->second;
  m_channels.erase(found);
  if (end.channel->HasUnarrived(end.side))
    m_closingChannels.push_back(end);
  end.channel->Close(end.side);
}

std::expected<void, Platform::PortFault> SimulatedPort::HandChannel(Platform::ChannelId _channel, Platform::ProcessId _process,
                                                                    std::uint64_t _label) noexcept
{
  const ChannelEnd* const end = Find(m_channels, static_cast<std::uint32_t>(_channel));
  SimulatedPort* const* const child = Find(m_children, static_cast<std::uint32_t>(_process));
  if (end == nullptr || child == nullptr || !(*child)->m_grants.receivesChannels || end->channel->Used(end->side))
    return std::unexpected(Platform::PortFault::Invalid);
  SimulatedPort& to = **child;
  if (to.m_exitStatus)
    return std::unexpected(Platform::PortFault::Closed);
  // On Windows they are announced on a pipe of their own, with a channel's ceiling.
  if (to.m_handed.size() >= Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX)
    return std::unexpected(Platform::PortFault::Exhausted);
  to.m_handed.push_back({*end, _label});
  m_channels.erase(static_cast<std::uint32_t>(_channel));
  Schedule& schedule = m_simulation.m_schedule;
  to.m_lastHandedNanoseconds = schedule.Later(m_simulation.m_settings.channel, to.m_lastHandedNanoseconds);
  schedule.At(to.m_lastHandedNanoseconds,
              [&to]() noexcept
              {
                to.Arrive(
                  [&to]() noexcept -> std::optional<Platform::Event>
                  {
                    const HandedEnd handed = to.m_handed.front();
                    to.m_handed.pop_front();
                    return Platform::ChannelHandedIn{to.AddEnd(handed.end), handed.label};
                  });
              });
  return {};
}

// ── Processes ──

std::expected<void, Platform::PortFault> SimulatedPort::OpenInstallation(std::span<const std::uint8_t> _installation) noexcept
{
  if (m_confined)
    return std::unexpected(Platform::PortFault::Denied);
  auto& installations = m_simulation.MachineOf(m_machine).installations;
  const auto found = installations.find(std::string(_installation.begin(), _installation.end()));
  if (m_exitStatus || m_installation != nullptr || found == installations.end())
    return std::unexpected(Platform::PortFault::Invalid);
  m_installation = &found->second;
  return {};
}

std::expected<Platform::ProcessId, Platform::PortFault> SimulatedPort::StartProcess(const Platform::ProcessStart& _start) noexcept
{
  if (m_confined)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus || m_installation == nullptr || !IsName(_start.program, Platform::PROGRAM_NAME_BYTES_MAX) ||
      _start.channels.size() > Platform::STARTUP_CHANNEL_COUNT_MAX || _start.startupBytes.size() > Platform::STARTUP_BYTES_MAX ||
      _start.place > Platform::PROCESS_PLACE_MAX)
    return std::unexpected(Platform::PortFault::Invalid);
  // Every channel handed over is an end of this process that it has not used, named once.
  for (auto channel = _start.channels.begin(); channel != _start.channels.end(); ++channel)
  {
    const ChannelEnd* const end = Find(m_channels, static_cast<std::uint32_t>(*channel));
    if (end == nullptr || end->channel->Used(end->side) || std::find(_start.channels.begin(), channel, *channel) != channel)
      return std::unexpected(Platform::PortFault::Invalid);
  }
  const Platform::ProcessGrants& grants = _start.grants;
  if (grants.securityKeys != _start.askingAt.has_value() ||
      (_start.askingAt && Find(m_children, static_cast<std::uint32_t>(*_start.askingAt)) == nullptr) ||
      (grants.securityKeys && (grants.network || grants.storage || grants.receivesChannels || grants.display)))
    return std::unexpected(Platform::PortFault::Invalid);
  // A child stays among these until its launcher has been told of its end.
  if (_start.place != 0 &&
      std::ranges::any_of(m_children, [&_start](const auto& _child)
                          { return _child.second->m_place == _start.place && _child.second->m_programName == _start.program; }))
    return std::unexpected(Platform::PortFault::Invalid);
  SimulatedPort* const child = m_simulation.Create(m_machine, _start.program);
  if (child == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);

  const Platform::ProcessId id{++m_lastProcess};
  m_children.emplace(m_lastProcess, child);
  child->m_launcher = this;
  child->m_idAtLauncher = id;
  child->m_confined = true;
  child->m_grants = _start.grants;
  child->m_place = _start.place;
  child->m_installation = m_installation;
  child->m_startupBytes.assign(_start.startupBytes.begin(), _start.startupBytes.end());
  for (const Platform::ChannelId channel : _start.channels)
  {
    const auto found = m_channels.find(static_cast<std::uint32_t>(channel));
    child->m_startupChannels.push_back(child->AddEnd(found->second));
    m_channels.erase(found);
  }
  return id;
}

void SimulatedPort::StopProcess(Platform::ProcessId _process) noexcept
{
  if (SimulatedPort* const* const child = Find(m_children, static_cast<std::uint32_t>(_process)); child != nullptr)
    m_simulation.End(**child, STOPPED_EXIT_STATUS, false);
}

// ── The door ──

std::expected<Platform::ChannelId, Platform::PortFault> SimulatedPort::OpenDoor() noexcept
{
  if (m_confined)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus || m_installation == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  // A pipe's name is taken until both of its ends are gone.
  if (const auto last = m_installation->door.lock();
      last != nullptr &&
      (!last->IsClosed(ChannelSide::First) || (last->HasHolder(ChannelSide::Second) && !last->IsClosed(ChannelSide::Second))))
    return std::unexpected(Platform::PortFault::Denied);
  const auto channel = std::make_shared<SimulatedChannel>(m_simulation.m_schedule, m_simulation.m_settings.channel);
  m_installation->door = channel;
  return AddEnd({channel, ChannelSide::First});
}

std::expected<Platform::ChannelId, Platform::PortFault> SimulatedPort::EnterDoor() noexcept
{
  if (m_confined)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus || m_installation == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  const auto door = m_installation->door.lock();
  if (door == nullptr || door->IsClosed(ChannelSide::First) || door->HasHolder(ChannelSide::Second))
    return std::unexpected(Platform::PortFault::Closed);
  return AddEnd({door, ChannelSide::Second});
}

// ── Network ──

std::expected<Platform::SocketId, Platform::PortFault> SimulatedPort::OpenUdp(const Platform::UdpAddress& _bind) noexcept
{
  if (m_confined && !m_grants.network)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus)
    return std::unexpected(Platform::PortFault::Failed);
  auto socket = m_simulation.m_network.Open(*this, Platform::SocketId{m_lastSocket + 1}, m_machine, _bind);
  if (!socket)
    return std::unexpected(socket.error());
  m_sockets.emplace(++m_lastSocket, std::move(*socket));
  return Platform::SocketId{m_lastSocket};
}

std::expected<void, Platform::PortFault> SimulatedPort::SendDatagram(Platform::SocketId _socket, const Platform::UdpAddress& _to,
                                                                     std::span<const std::uint8_t> _bytes) noexcept
{
  const std::shared_ptr<SimulatedSocket>* const socket = Find(m_sockets, static_cast<std::uint32_t>(_socket));
  if (socket == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  return m_simulation.m_network.Send(*socket, _to, _bytes);
}

std::expected<void, Platform::PortFault> SimulatedPort::SendToLocalNetwork(Platform::SocketId _socket, std::uint16_t _portNumber,
                                                                           std::span<const std::uint8_t> _bytes) noexcept
{
  const std::shared_ptr<SimulatedSocket>* const socket = Find(m_sockets, static_cast<std::uint32_t>(_socket));
  if (socket == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  return m_simulation.m_network.SendToLocalNetwork(*socket, _portNumber, _bytes);
}

void SimulatedPort::CloseSocket(Platform::SocketId _socket) noexcept
{
  const auto found = m_sockets.find(static_cast<std::uint32_t>(_socket));
  if (found == m_sockets.end())
    return;
  m_simulation.m_network.Close(*found->second);
  m_sockets.erase(found);
}

// ── Storage ──

std::expected<Platform::StoreId, Platform::PortFault> SimulatedPort::OpenStore(std::string_view _name) noexcept
{
  const auto id = TakeStore(_name);
  if (id)
    Find(m_stores, static_cast<std::uint32_t>(*id))->store->Open();
  return id;
}

std::expected<Platform::StoreId, Platform::PortFault> SimulatedPort::RemoveStore(std::string_view _name) noexcept
{
  const auto id = TakeStore(_name);
  if (id)
    Find(m_stores, static_cast<std::uint32_t>(*id))->store->Remove();
  return id;
}

/// Gives a store that is to be opened or removed its number.
std::expected<Platform::StoreId, Platform::PortFault> SimulatedPort::TakeStore(std::string_view _name) noexcept
{
  if (m_confined && !m_grants.storage)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus || m_installation == nullptr || !IsName(_name, Platform::STORE_NAME_BYTES_MAX) ||
      std::ranges::any_of(m_stores, [&](const auto& _opened) { return _opened.second.name == _name; }))
    return std::unexpected(Platform::PortFault::Invalid);
  if (m_stores.size() >= Platform::STORE_COUNT_MAX)
    return std::unexpected(Platform::PortFault::Exhausted);
  const Platform::StoreId id{++m_lastStore};
  std::string name(_name);
  SimulatedStoreContents& contents = m_installation->stores[name];
  const auto store = std::make_shared<SimulatedStore>(m_simulation.m_schedule, m_simulation.m_settings.store, contents, *this, id);
  m_stores.emplace(m_lastStore, OpenedStore{std::move(name), store});
  return id;
}

std::expected<Platform::RecordPlace, Platform::PortFault> SimulatedPort::Append(Platform::StoreId _store,
                                                                                std::span<const std::uint8_t> _bytes) noexcept
{
  const OpenedStore* const opened = Find(m_stores, static_cast<std::uint32_t>(_store));
  if (opened == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  return opened->store->Append(_bytes);
}

std::expected<void, Platform::PortFault> SimulatedPort::ReadRecord(Platform::StoreId _store, Platform::RecordPlace _place) noexcept
{
  const OpenedStore* const opened = Find(m_stores, static_cast<std::uint32_t>(_store));
  if (opened == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  return opened->store->ReadRecord(_place);
}

std::expected<void, Platform::PortFault> SimulatedPort::Flush(Platform::StoreId _store) noexcept
{
  const OpenedStore* const opened = Find(m_stores, static_cast<std::uint32_t>(_store));
  if (opened == nullptr)
    return std::unexpected(Platform::PortFault::Invalid);
  return opened->store->Flush();
}

void SimulatedPort::CloseStore(Platform::StoreId _store) noexcept
{
  const auto found = m_stores.find(static_cast<std::uint32_t>(_store));
  if (found == m_stores.end())
    return;
  found->second.store->Close();
  m_stores.erase(found);
}

void SimulatedPort::ForgetStore(Platform::StoreId _store) noexcept
{
  m_stores.erase(static_cast<std::uint32_t>(_store));
}

// ── Display and input ──

std::expected<Platform::WindowId, Platform::PortFault> SimulatedPort::OpenWindow(std::string_view _title) noexcept
{
  if (m_confined && !m_grants.display)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus)
    return std::unexpected(Platform::PortFault::Failed);
  if (_title.empty() || _title.size() > Platform::WINDOW_TITLE_BYTES_MAX || !IsLine(_title))
    return std::unexpected(Platform::PortFault::Invalid);
  if (m_window != nullptr)
    return std::unexpected(Platform::PortFault::Exhausted);
  const Platform::WindowId id{++m_lastWindow};
  m_window = std::make_shared<SimulatedWindow>(m_simulation.m_schedule, m_simulation.m_settings.window, *this, id, _title);
  m_window->Open();
  return id;
}

std::expected<void, Platform::PortFault> SimulatedPort::ShowFrame(Platform::WindowId _window, const Platform::Frame& _frame,
                                                                  const Platform::PixelRectangle& _changed) noexcept
{
  if (m_window == nullptr || m_window->Id() != _window)
    return std::unexpected(Platform::PortFault::Invalid);
  return m_window->ShowFrame(_frame, _changed);
}

void SimulatedPort::CloseWindow(Platform::WindowId _window) noexcept
{
  if (m_window == nullptr || m_window->Id() != _window)
    return;
  m_window->Close();
  m_window.reset();
}

// ── Security keys ──

std::expected<void, Platform::PortFault> SimulatedPort::AskSecurityKey(const Platform::SecurityKeyQuestion& _question) noexcept
{
  if (!m_grants.securityKeys)
    return std::unexpected(Platform::PortFault::Denied);
  if (m_exitStatus)
    return std::unexpected(Platform::PortFault::Failed);
  if (!Platform::IsSecurityKeyQuestion(_question))
    return std::unexpected(Platform::PortFault::Invalid);
  if (m_securityKey)
    return std::unexpected(Platform::PortFault::Exhausted);
  AskedSecurityKey asked{.task = _question.task,
                         .name = std::string(_question.name),
                         .title = std::string(_question.title),
                         .clientData = {_question.clientData.begin(), _question.clientData.end()},
                         .credentials = {},
                         .number = {_question.number.begin(), _question.number.end()},
                         .isPinRequired = _question.isPinRequired,
                         .isDiscoverable = _question.isDiscoverable};
  for (const std::span<const std::uint8_t> id : _question.credentials)
    asked.credentials.emplace_back(id.begin(), id.end());
  m_securityKey = std::move(asked);
  m_isSecurityKeyReplied = false;
  return {};
}

void SimulatedPort::GiveUpSecurityKey() noexcept
{
  if (!m_securityKey || m_securityKey->isGivenUp)
    return;
  m_securityKey->isGivenUp = true;
  ReplySecurityKey({.outcome = Platform::SecurityKeyOutcome::GivenUp}, m_simulation.m_settings.securityKeyGiveUp);
}

void SimulatedPort::ReplySecurityKey(SecurityKeyReply _reply, DelayRange _delay) noexcept
{
  // The first to end it does, as with a person who touches the key while the question is being given up.
  if (!m_securityKey || std::exchange(m_isSecurityKeyReplied, true))
    return;
  m_simulation.m_schedule.At(m_simulation.m_schedule.Later(_delay),
                             [this, reply = std::move(_reply)]() noexcept
                             {
                               Arrive(
                                 [this, reply]() noexcept -> std::optional<Platform::Event>
                                 {
                                   m_securityKey.reset();
                                   // One run of bytes, as they are all the process's until its next wait.
                                   std::vector<std::uint8_t> all = reply.credential;
                                   for (const auto* part : {&reply.authenticatorData, &reply.signature, &reply.secret})
                                     all.insert(all.end(), part->begin(), part->end());
                                   std::span<const std::uint8_t> rest = Hold(std::move(all));
                                   const auto take = [&rest](const std::vector<std::uint8_t>& _part) noexcept
                                   {
                                     const auto taken = rest.first(_part.size());
                                     rest = rest.subspan(_part.size());
                                     return taken;
                                   };
                                   Platform::SecurityKeyAnswered answered{.outcome = reply.outcome};
                                   answered.credential = take(reply.credential);
                                   answered.authenticatorData = take(reply.authenticatorData);
                                   answered.signature = take(reply.signature);
                                   answered.secret = take(reply.secret);
                                   return answered;
                                 });
                             });
}

// ── Console ──

std::expected<void, Platform::PortFault> SimulatedPort::WriteLine(std::string_view _text) noexcept
{
  if (_text.size() > Platform::CONSOLE_LINE_BYTES_MAX || !IsLine(_text))
    return std::unexpected(Platform::PortFault::Invalid);
  if (m_exitStatus || m_simulation.MachineOf(m_machine).console == ConsoleState::Gone)
    return std::unexpected(Platform::PortFault::Closed);
  if (m_consoleBytes + _text.size() + CONSOLE_LINE_END_BYTES > Platform::CONSOLE_BYTES_IN_FLIGHT_MAX)
  {
    m_consoleToldFull = true;
    return std::unexpected(Platform::PortFault::Full);
  }
  m_consoleLines.emplace_back(_text);
  m_consoleBytes += _text.size() + CONSOLE_LINE_END_BYTES;
  WriteNextLine();
  return {};
}

void SimulatedPort::WriteNextLine() noexcept
{
  if (m_consoleWriting || m_consoleLines.empty() || m_simulation.MachineOf(m_machine).console != ConsoleState::Working)
    return;
  m_consoleWriting = true;
  Schedule& schedule = m_simulation.m_schedule;
  schedule.At(schedule.Later(m_simulation.m_settings.consoleLine),
              [this]() noexcept
              {
                m_consoleWriting = false;
                // The console may have stalled or gone, and the process may have ended, while this was on its way.
                if (m_consoleLines.empty() || m_simulation.MachineOf(m_machine).console != ConsoleState::Working)
                  return;
                m_consoleBytes -= m_consoleLines.front().size() + CONSOLE_LINE_END_BYTES;
                m_simulation.m_consoleLines.push_back(
                  {m_simulation.NowNanoseconds(), m_machine, m_number, std::move(m_consoleLines.front())});
                m_consoleLines.pop_front();
                if (m_consoleToldFull &&
                    m_consoleBytes + Platform::CONSOLE_LINE_BYTES_MAX + CONSOLE_LINE_END_BYTES <= Platform::CONSOLE_BYTES_IN_FLIGHT_MAX)
                {
                  m_consoleToldFull = false;
                  Arrive([]() noexcept -> std::optional<Platform::Event> { return Platform::ConsoleWritable{}; });
                }
                WriteNextLine();
              });
}

// ── The end ──

void SimulatedPort::LetGo(bool _byItself) noexcept
{
  m_arrivals.clear();
  for (const auto& [number, end] : m_channels)
  {
    end.channel->LoseUnarrived(end.side);
    end.channel->Close(end.side);
  }
  m_channels.clear();
  for (const ChannelEnd& end : m_closingChannels)
    end.channel->LoseUnarrived(end.side);
  m_closingChannels.clear();
  for (const HandedEnd& handed : m_handed)
    handed.end.channel->Close(handed.end.side);
  m_handed.clear();
  for (const auto& [number, socket] : m_sockets)
    m_simulation.m_network.Close(*socket);
  m_sockets.clear();
  for (const auto& [number, opened] : m_stores)
    opened.store->Close();
  m_stores.clear();
  if (m_window != nullptr)
    m_window->Close();
  m_window.reset();
  m_children.clear();
  // A process that ends by itself writes its last lines first, unless the console takes none; one that is ended does not.
  if (_byItself && m_simulation.MachineOf(m_machine).console == ConsoleState::Working)
    for (std::string& line : m_consoleLines)
      m_simulation.m_consoleLines.push_back({m_simulation.NowNanoseconds(), m_machine, m_number, std::move(line)});
  m_consoleLines.clear();
  m_consoleBytes = 0;
  m_program.reset();
  m_regions.clear();
  m_regionBytes = 0;
}

} // namespace Neuron::SimulatedPlatform
