// Platform/Windows/ExclusiveLock.h
//
// A slim lock held for as long as a scope lasts. The port's threads share what they share under one of these.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

namespace Neuron::Platform
{

class ExclusiveLock
{
public:
  explicit ExclusiveLock(SRWLOCK& _lock) noexcept
    : m_lock(_lock)
  {
    AcquireSRWLockExclusive(&m_lock);
  }
  ~ExclusiveLock()
  {
    ReleaseSRWLockExclusive(&m_lock);
  }
  ExclusiveLock(const ExclusiveLock&) = delete;
  ExclusiveLock& operator=(const ExclusiveLock&) = delete;
  ExclusiveLock(ExclusiveLock&&) = delete;
  ExclusiveLock& operator=(ExclusiveLock&&) = delete;

private:
  SRWLOCK& m_lock;
};

} // namespace Neuron::Platform
