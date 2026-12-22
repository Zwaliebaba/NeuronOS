// Tests/CryptoTests/StepRecorder.cpp
#include "pch.h"

#if defined(_M_X64)

#   include <windows.h>

#   include <intrin.h>

#   include "Tests/CryptoTests/StepRecorder.h"

#   include <atomic>

namespace Neuron::CryptoTests
{

namespace
{

constexpr std::uint64_t TRAP_FLAG = 0x100;

// The handler is called by the platform with nothing of ours, so what it needs is here. The log is null while nothing is
// recorded, and the thread is the one whose steps are ours.
std::atomic<StepLog*> g_log{nullptr};
std::atomic<DWORD> g_threadId{0};

LONG WINAPI TakeStep(EXCEPTION_POINTERS* _exception) noexcept
{
  if (_exception->ExceptionRecord->ExceptionCode != static_cast<DWORD>(EXCEPTION_SINGLE_STEP) || g_threadId.load() != GetCurrentThreadId())
  {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  CONTEXT& context = *_exception->ContextRecord;
  StepLog* log = g_log.load();
  if (log == nullptr)
  {
    // The one trap after the recording was ended. The flag stays down.
    context.EFlags &= ~static_cast<DWORD>(TRAP_FLAG);
    return EXCEPTION_CONTINUE_EXECUTION;
  }
  log->Add(
    ObserveStep({.instructionPointer = context.Rip,
                 .registers = {context.Rax, context.Rcx, context.Rdx, context.Rbx, context.Rsp, context.Rbp, context.Rsi, context.Rdi,
                               context.R8, context.R9, context.R10, context.R11, context.R12, context.R13, context.R14, context.R15}}));
  // The platform takes the flag down before it calls a handler, so it goes up again for the next instruction.
  context.EFlags |= static_cast<DWORD>(TRAP_FLAG);
  return EXCEPTION_CONTINUE_EXECUTION;
}

} // namespace

StepLog::StepLog(std::size_t _capacity)
  : m_steps(std::make_unique_for_overwrite<Step[]>(_capacity)),
    m_capacity(_capacity)
{
}

void StepLog::Clear() noexcept
{
  m_count = 0;
  m_isWhole = true;
}

void StepLog::Add(const Step& _step) noexcept
{
  if (m_count == m_capacity)
  {
    m_isWhole = false;
    return;
  }
  m_steps[m_count] = _step;
  ++m_count;
}

bool StepLog::IsWhole() const noexcept
{
  return m_isWhole;
}

std::span<const Step> StepLog::Steps() const noexcept
{
  return {m_steps.get(), m_count};
}

bool RecordSteps(void (*_function)(void*), void* _argument, StepLog& _outLog) noexcept
{
  _outLog.Clear();
  void* handler = AddVectoredExceptionHandler(1, TakeStep);
  if (handler == nullptr)
  {
    return false;
  }
  g_threadId.store(GetCurrentThreadId());
  g_log.store(&_outLog);
  __writeeflags(__readeflags() | TRAP_FLAG);
  _function(_argument);
  g_log.store(nullptr);
  RemoveVectoredExceptionHandler(handler);
  return true;
}

} // namespace Neuron::CryptoTests

#endif
