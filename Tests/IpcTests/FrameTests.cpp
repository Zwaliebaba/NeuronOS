// Tests/IpcTests/FrameTests.cpp
//
// Each frame against bytes written out by hand, and what the reader refuses (ADR-044).
#include "pch.h"
#include "Ipc/Frame.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::IpcTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

Bytes Written(const Ipc::Frame& _frame)
{
  Bytes bytes;
  Ipc::WriteFrame(_frame, bytes);
  return bytes;
}

/// The frame of the kind asked for that the bytes are, whose piece is a view of them.
template <typename T> T ReadAs(const Bytes& _bytes)
{
  const std::optional<Ipc::Frame> frame = Ipc::ReadFrame(_bytes);
  const T* read = frame ? std::get_if<T>(&*frame) : nullptr;
  Assert::IsNotNull(read, L"the bytes are not a frame of the kind expected");
  return *read;
}

/// Not of bytes that are gone when it returns.
template <typename T> T ReadAs(Bytes&& _bytes) = delete;

bool IsRefused(const Bytes& _bytes)
{
  return !Ipc::ReadFrame(_bytes).has_value();
}

Bytes Changed(Bytes _bytes, std::size_t _at, const Bytes& _new)
{
  std::ranges::copy(_new, _bytes.begin() + static_cast<std::ptrdiff_t>(_at));
  return _bytes;
}

Bytes OpenBytes()
{
  return {1, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0};
}

Bytes CallBytes()
{
  return {2, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0xE8, 3, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0x40, 0, 0, 0, 10, 11, 12};
}

Bytes AnswerBytes()
{
  return {4, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 20, 21};
}

Bytes CallMoreBytes()
{
  return {3, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 13};
}

Bytes AnswerMoreBytes()
{
  return {5, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 22};
}

Bytes NotStartedBytes()
{
  return {6, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0};
}

Bytes CancelBytes()
{
  return {7, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0};
}

} // namespace

TEST_CLASS(FrameTests)
{
public:
  TEST_METHOD(EachFrameIsWrittenAsItsBytes)
  {
    const Bytes callPiece{10, 11, 12};
    const Bytes answerPiece{20, 21};
    const Bytes callMore{13};
    const Bytes answerMore{22};
    Assert::IsTrue(Written(Ipc::OpenFrame{.window = {.callCountMax = 2, .callBytesMax = 256, .answerBytesMax = 65536}}) == OpenBytes());
    Assert::IsTrue(Written(Ipc::CallFirstFrame{
                     .callNumber = 7, .remainingNanoseconds = 1000, .recordBytes = 3, .answerBytesMax = 64, .piece = callPiece}) ==
                   CallBytes());
    Assert::IsTrue(Written(Ipc::AnswerFirstFrame{.callNumber = 7, .recordBytes = 2, .piece = answerPiece}) == AnswerBytes());
    Assert::IsTrue(Written(Ipc::CallMoreFrame{.callNumber = 7, .piece = callMore}) == CallMoreBytes());
    Assert::IsTrue(Written(Ipc::AnswerMoreFrame{.callNumber = 7, .piece = answerMore}) == AnswerMoreBytes());
    Assert::IsTrue(Written(Ipc::NotStartedFrame{.callNumber = 7}) == NotStartedBytes());
    Assert::IsTrue(Written(Ipc::CancelFrame{.callNumber = 7}) == CancelBytes());
  }

  TEST_METHOD(EachFrameIsReadFromItsBytes)
  {
    const Bytes openBytes = OpenBytes();
    const Bytes callBytes = CallBytes();
    const Bytes answerBytes = AnswerBytes();
    const Bytes callMoreBytes = CallMoreBytes();
    const Bytes answerMoreBytes = AnswerMoreBytes();
    const Bytes notStartedBytes = NotStartedBytes();
    const Bytes cancelBytes = CancelBytes();
    Assert::IsTrue(ReadAs<Ipc::OpenFrame>(openBytes).window ==
                   Ipc::Window{.callCountMax = 2, .callBytesMax = 256, .answerBytesMax = 65536});
    const auto call = ReadAs<Ipc::CallFirstFrame>(callBytes);
    Assert::AreEqual<std::uint64_t>(7, call.callNumber);
    Assert::AreEqual<std::uint64_t>(1000, call.remainingNanoseconds);
    Assert::AreEqual<std::uint32_t>(3, call.recordBytes);
    Assert::AreEqual<std::uint32_t>(64, call.answerBytesMax);
    Assert::IsTrue(std::ranges::equal(call.piece, Bytes{10, 11, 12}));
    const auto answer = ReadAs<Ipc::AnswerFirstFrame>(answerBytes);
    Assert::AreEqual<std::uint64_t>(7, answer.callNumber);
    Assert::AreEqual<std::uint32_t>(2, answer.recordBytes);
    Assert::IsTrue(std::ranges::equal(answer.piece, Bytes{20, 21}));
    Assert::IsTrue(std::ranges::equal(ReadAs<Ipc::CallMoreFrame>(callMoreBytes).piece, Bytes{13}));
    Assert::IsTrue(std::ranges::equal(ReadAs<Ipc::AnswerMoreFrame>(answerMoreBytes).piece, Bytes{22}));
    Assert::AreEqual<std::uint64_t>(7, ReadAs<Ipc::NotStartedFrame>(notStartedBytes).callNumber);
    Assert::AreEqual<std::uint64_t>(7, ReadAs<Ipc::CancelFrame>(cancelBytes).callNumber);
  }

  TEST_METHOD(AFrameCutShortOrRunningOnIsRefused)
  {
    for (const Bytes& whole :
         {OpenBytes(), CallBytes(), AnswerBytes(), CallMoreBytes(), AnswerMoreBytes(), NotStartedBytes(), CancelBytes()})
    {
      for (std::size_t length = 0; length < whole.size(); ++length)
        Assert::IsTrue(IsRefused({whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length)}));
    }
    // A later piece says nothing of its own length: the connection knows how long it must be.
    for (Bytes whole : {OpenBytes(), CallBytes(), AnswerBytes(), NotStartedBytes(), CancelBytes()})
    {
      whole.push_back(0);
      Assert::IsTrue(IsRefused(whole));
    }
  }

  TEST_METHOD(WhatNoFrameMaySayIsRefused)
  {
    Assert::IsTrue(IsRefused(Changed(CancelBytes(), 0, {0})), L"kind 0");
    Assert::IsTrue(IsRefused(Changed(CancelBytes(), 0, {8})), L"kind 8");
    Assert::IsTrue(IsRefused(Changed(CancelBytes(), 3, {1})), L"a kind above 32 bits' low byte");
    Assert::IsTrue(IsRefused(Changed(CancelBytes(), 4, {0})), L"call number 0");
    Assert::IsTrue(IsRefused(Changed(OpenBytes(), 4, {2})), L"another version");
    Assert::IsTrue(IsRefused(Changed(OpenBytes(), 8, {1, 4})), L"1,025 calls");
    Assert::IsFalse(IsRefused(Changed(OpenBytes(), 8, {0, 4})), L"1,024 calls");
    Assert::IsTrue(IsRefused(Changed(OpenBytes(), 12, {1, 0, 0, 4})), L"64 MiB of calls and a byte");
    Assert::IsFalse(IsRefused(Changed(OpenBytes(), 12, {0, 0, 0, 4})), L"64 MiB of calls");
    Assert::IsTrue(IsRefused(Changed(OpenBytes(), 20, {1, 0, 0, 4})), L"64 MiB of answers and a byte");
    Assert::IsTrue(IsRefused(Changed(CallBytes(), 24, {1, 0, 0, 1})), L"room for 16 MiB and a byte");
    Assert::IsFalse(IsRefused(Changed(CallBytes(), 24, {0, 0, 0, 1})), L"room for 16 MiB");
  }

  TEST_METHOD(AFirstPieceIsAsLongAsItMustBe)
  {
    Bytes call(Ipc::FRAME_BYTES_MAX, 0);
    call = Changed(std::move(call), 0, CallBytes());
    // A record of 16 MiB, whose first piece fills its frame.
    call = Changed(std::move(call), 20, {0, 0, 0, 1});
    Assert::IsFalse(IsRefused(call));
    Assert::IsTrue(IsRefused(Changed(call, 20, {1, 0, 0, 1})), L"a record above the ceiling");
    call.pop_back();
    Assert::IsTrue(IsRefused(call), L"a first piece that does not fill its frame");
    call.resize(Ipc::FRAME_BYTES_MAX + 1);
    Assert::IsTrue(IsRefused(call), L"a frame above the ceiling");

    Bytes more(Ipc::FRAME_BYTES_MAX, 0);
    more = Changed(std::move(more), 0, CallMoreBytes());
    Assert::IsFalse(IsRefused(more));
    more.push_back(0);
    Assert::IsTrue(IsRefused(more));
  }

  TEST_METHOD(ARecordMayBeEmpty)
  {
    const Bytes empty{4, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    Assert::IsTrue(ReadAs<Ipc::AnswerFirstFrame>(empty).piece.empty());
  }
};

} // namespace Neuron::IpcTests
