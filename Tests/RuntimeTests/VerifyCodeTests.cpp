// Tests/RuntimeTests/VerifyCodeTests.cpp
//
// The verifier's rules about instructions, against components written out as encoded instructions. The first tests
// walk all 123 instructions with one table-driven component each; the rest are the instructions a row of the
// design's tables can't describe in full.
#include "pch.h"
#include "Crypto/HashKind.h"
#include "PCode/Instruction.h"
#include "PCode/Opcode.h"
#include "Runtime/Component.h"
#include "Tests/RuntimeTests/ComponentBytes.h"
#include "Tests/RuntimeTests/VerifyHelpers.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using PCode::Opcode;
using Runtime::VerifyFault;

constexpr std::uint32_t SLOT_COUNT = 8;
constexpr std::uint16_t LAST_SLOT = 7;

// The functions of the component every test here writes, after function 1, which is the one under test.
constexpr std::uint16_t TAKES_TWO_RETURNS = 2; // 2 parameters, returns a value
constexpr std::uint16_t EXPORTED = 3;          // 1 parameter, returns a value
constexpr std::uint16_t TAKES_NONE_RETURNS_NONE = 4;
constexpr std::uint16_t TAKES_NONE_RETURNS = 5;
constexpr std::uint16_t TAKES_TWO_RETURNS_NONE = 6;
constexpr std::uint16_t FUNCTION_COUNT = 6;

// Its interfaces, by their place in the list.
constexpr std::uint32_t FUSED = 0;      // imported; Poke passes 2 slots, Peek passes 2
constexpr std::uint32_t SPLITTABLE = 1; // imported; Send passes 6 slots and the time to wait
constexpr std::uint32_t SERVICE = 2;    // exported
constexpr std::uint32_t CHILD = 3;      // only named, by SPLITTABLE's second operation
constexpr std::uint32_t INTERFACE_COUNT = 4;

constexpr std::uint64_t END_0 = PCode::MakeFieldsWord(Opcode::End, 0, 0, 0);
constexpr std::uint64_t RET_S0 = PCode::MakeFieldsWord(Opcode::Ret, 0, 0, 0);
constexpr std::uint64_t RETV = PCode::MakeFieldsWord(Opcode::RetV, 0, 0, 0);

constexpr std::uint32_t OperationOf(std::uint32_t _interface, std::uint32_t _operation)
{
  return _interface * 65536u + _operation;
}

std::uint64_t Fields(Opcode _opcode, std::uint32_t _a, std::uint32_t _b, std::uint32_t _c)
{
  return PCode::MakeFieldsWord(_opcode, static_cast<std::uint16_t>(_a), static_cast<std::uint16_t>(_b), static_cast<std::uint16_t>(_c));
}

std::uint64_t Constant(Opcode _opcode, std::uint32_t _a, std::uint32_t _k)
{
  return PCode::MakeConstantWord(_opcode, static_cast<std::uint16_t>(_a), _k);
}

// A component whose function 1 has this code, a frame of `_slotCount` slots, and returns a value or not, and whose
// constants section holds these numbers. The code loads them, if it is to be accepted: an entry nothing loads is a
// fault of its own.
Bytes WithCode(const std::vector<std::uint64_t>& _code, std::uint32_t _slotCount = SLOT_COUNT, std::uint32_t _returnsValue = 0,
               const std::vector<std::uint64_t>& _constants = {})
{
  const Bytes child = Start(1, 1, 0, 0, "Child");
  const Crypto::Hash256 childHash = Crypto::HashOf(Crypto::HashKind::Interface, child);

  ComponentBytes parts;
  parts.interfaces.push_back(
    {1, Join({Start(1, 1, 2, 0, "Fused"), Operation("Poke", 1, 0), Allowed(), OneU32(), Operation("Peek", 0, 1), Allowed(), OneU32()})});
  parts.interfaces.push_back({1, Join({Start(2, 1, 2, 1, "Splittable"), Bytes(childHash.begin(), childHash.end()), Operation("Send", 1, 1),
                                       Allowed(), ArrayOfU8(), ArrayOfU8(), Operation("Hand", 1, 0), Allowed(), OneHandle(1)})});
  parts.interfaces.push_back({2, Join({Start(1, 1, 1, 0, "Service"), Operation("Do", 0, 0), Allowed()})});
  parts.interfaces.push_back({3, child});
  parts.exports = {EXPORTED};
  parts.functions.push_back({_slotCount, 0, _returnsValue, _code});
  parts.functions.push_back({4, 2, 1, {RET_S0}});
  parts.functions.push_back({1, 1, 1, {RET_S0}});
  parts.functions.push_back({1, 0, 0, {RETV}});
  parts.functions.push_back({2, 0, 1, {RET_S0}});
  parts.functions.push_back({2, 2, 0, {RETV}});
  parts.constants = _constants;
  return parts.Build();
}

struct FieldValues
{
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  std::uint32_t c = 0;
  std::uint32_t k = 0;
};

std::uint32_t ValidField(PCode::FieldUse _use)
{
  switch (_use)
  {
  case PCode::FieldUse::Unused:
    return 0;
  case PCode::FieldUse::Slot:
  case PCode::FieldUse::Number:
    return 1;
  case PCode::FieldUse::Function:
    return TAKES_TWO_RETURNS;
  }
  return 0;
}

// Fields with which the instruction is well-formed in a frame of SLOT_COUNT slots: every slot is slot 1, every
// number is 1, a call is of the function that takes two and returns, a jump goes to instruction 0, a constant is
// entry 0, and a call across an interface is the fused import's first operation.
FieldValues ValidFields(const PCode::InstructionInfo& _info)
{
  FieldValues fields;
  fields.a = ValidField(_info.a);
  if (_info.form == PCode::InstructionForm::Fields)
  {
    fields.b = ValidField(_info.b);
    fields.c = ValidField(_info.c);
  }
  else
  {
    fields.k = _info.k == PCode::ConstantUse::Number ? 7u : 0u;
  }
  return fields;
}

std::uint64_t Encode(std::uint32_t _opcode, const PCode::InstructionInfo& _info, const FieldValues& _fields)
{
  const Opcode opcode = static_cast<Opcode>(_opcode);
  return _info.form == PCode::InstructionForm::Fields ? Fields(opcode, _fields.a, _fields.b, _fields.c)
                                                      : Constant(opcode, _fields.a, _fields.k);
}

// A component whose function 1 is this instruction and then `end`. It returns a value only if the instruction is
// `ret`, which is allowed nowhere else, and has one constant only if the instruction is `constw`, which loads it.
Bytes WithInstruction(std::uint32_t _opcode, std::uint64_t _word)
{
  const Opcode opcode = static_cast<Opcode>(_opcode);
  return WithCode({_word, END_0}, SLOT_COUNT, opcode == Opcode::Ret ? 1u : 0u,
                  opcode == Opcode::ConstW ? std::vector<std::uint64_t>{1} : std::vector<std::uint64_t>{});
}

// True for a slot field after which the instruction reads further slots, so that the frame's last slot is not
// enough for it. Each has a test of its own below.
bool ReadsSlotsAfter(std::uint32_t _opcode, char _field)
{
  switch (static_cast<Opcode>(_opcode))
  {
  case Opcode::Call:
    return _field == 'b';
  case Opcode::CallP:
  case Opcode::CallPV:
  case Opcode::CallI:
  case Opcode::RetryI:
  case Opcode::LookUpI:
    return _field == 'a';
  case Opcode::Compare:
    return _field == 'b';
  default:
    return false;
  }
}

} // namespace

TEST_CLASS(VerifyCodeTests)
{
public:
  // ── All 123, by their rows ────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(EveryInstructionIsAcceptedWithFieldsItsRowAllows)
  {
    for (std::uint32_t opcode = PCode::OPCODE_FIRST; opcode <= PCode::OPCODE_LAST; ++opcode)
    {
      const PCode::InstructionInfo* info = PCode::FindInstruction(static_cast<std::uint16_t>(opcode));
      Assert::IsTrue(info != nullptr);
      ExpectAccepted(WithInstruction(opcode, Encode(opcode, *info, ValidFields(*info))));
    }
  }

  TEST_METHOD(AFieldAnInstructionDoesNotUseIsZero)
  {
    std::uint32_t unusedFieldCount = 0;
    for (std::uint32_t opcode = PCode::OPCODE_FIRST; opcode <= PCode::OPCODE_LAST; ++opcode)
    {
      const PCode::InstructionInfo& info = *PCode::FindInstruction(static_cast<std::uint16_t>(opcode));
      const bool hasFields = info.form == PCode::InstructionForm::Fields;
      if (info.a == PCode::FieldUse::Unused)
      {
        for (const std::uint32_t value : {1u, 0x8000u})
        {
          FieldValues fields = ValidFields(info);
          fields.a = value;
          ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithInstruction(opcode, Encode(opcode, info, fields)));
        }
        ++unusedFieldCount;
      }
      if (hasFields && info.b == PCode::FieldUse::Unused)
      {
        FieldValues fields = ValidFields(info);
        fields.b = 1;
        ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithInstruction(opcode, Encode(opcode, info, fields)));
        ++unusedFieldCount;
      }
      if (hasFields && info.c == PCode::FieldUse::Unused)
      {
        FieldValues fields = ValidFields(info);
        fields.c = 1;
        ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithInstruction(opcode, Encode(opcode, info, fields)));
        ++unusedFieldCount;
      }
    }
    // So that a table with no unused field in it could not make this test pass by checking nothing.
    Assert::IsTrue(unusedFieldCount > 40);
  }

  TEST_METHOD(ASlotIsInsideTheFrame)
  {
    std::uint32_t slotFieldCount = 0;
    for (std::uint32_t opcode = PCode::OPCODE_FIRST; opcode <= PCode::OPCODE_LAST; ++opcode)
    {
      const PCode::InstructionInfo& info = *PCode::FindInstruction(static_cast<std::uint16_t>(opcode));
      const bool hasFields = info.form == PCode::InstructionForm::Fields;
      const PCode::FieldUse uses[] = {info.a, hasFields ? info.b : PCode::FieldUse::Unused, hasFields ? info.c : PCode::FieldUse::Unused};
      const char names[] = {'a', 'b', 'c'};
      for (std::uint32_t field = 0; field < 3; ++field)
      {
        if (uses[field] != PCode::FieldUse::Slot)
        {
          continue;
        }
        ++slotFieldCount;
        for (const std::uint32_t slot : {static_cast<std::uint32_t>(LAST_SLOT), SLOT_COUNT, 0xFFFFu})
        {
          FieldValues fields = ValidFields(info);
          (field == 0 ? fields.a : field == 1 ? fields.b : fields.c) = slot;
          const Bytes file = WithInstruction(opcode, Encode(opcode, info, fields));
          if (slot != LAST_SLOT)
          {
            ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, file);
          }
          else if (!ReadsSlotsAfter(opcode, names[field]))
          {
            ExpectAccepted(file);
          }
        }
      }
    }
    Assert::IsTrue(slotFieldCount > 200);
  }

  TEST_METHOD(ANumberThatIsNotAnInstructionIsRefused)
  {
    for (const std::uint32_t opcode : {0u, 124u, 0x0100u, 0xFFFFu})
    {
      ExpectFaultAt(VerifyFault::UnknownInstruction, 1, 0, WithCode({Fields(static_cast<Opcode>(opcode), 0, 0, 0), END_0}));
    }
    // A word of zeros is not code, wherever it stands.
    ExpectFaultAt(VerifyFault::UnknownInstruction, 1, 1, WithCode({END_0, 0, END_0}));
  }

  TEST_METHOD(AFunctionsLastInstructionGoesSomewhereElse)
  {
    for (std::uint32_t opcode = PCode::OPCODE_FIRST; opcode <= PCode::OPCODE_LAST; ++opcode)
    {
      const PCode::InstructionInfo& info = *PCode::FindInstruction(static_cast<std::uint16_t>(opcode));
      const std::uint64_t word = Encode(opcode, info, ValidFields(info));
      const Opcode last = static_cast<Opcode>(opcode);
      const Bytes file = WithCode({END_0, word}, SLOT_COUNT, last == Opcode::Ret ? 1u : 0u,
                                  last == Opcode::ConstW ? std::vector<std::uint64_t>{1} : std::vector<std::uint64_t>{});
      if (last == Opcode::Jmp || last == Opcode::Ret || last == Opcode::RetV || last == Opcode::Stop || last == Opcode::End)
      {
        ExpectAccepted(file);
      }
      else
      {
        ExpectFaultAt(VerifyFault::FunctionDoesNotEnd, 1, 1, file);
      }
    }
  }

  // ── Jumps and constants ───────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(AJumpStaysInsideItsFunction)
  {
    for (const Opcode jump : {Opcode::Jmp, Opcode::Jz, Opcode::Jnz})
    {
      const std::uint32_t slot = jump == Opcode::Jmp ? 0u : 1u;
      ExpectAccepted(WithCode({Constant(jump, slot, 2), END_0, END_0}));
      ExpectFaultAt(VerifyFault::JumpOutsideFunction, 1, 0, WithCode({Constant(jump, slot, 3), END_0, END_0}));
      ExpectFaultAt(VerifyFault::JumpOutsideFunction, 1, 0, WithCode({Constant(jump, slot, 0xFFFFFFFFu), END_0, END_0}));
    }
    // The index is counted from the function's own first instruction: function 2 has one instruction, and can't
    // jump to instruction 1 although the code section has one.
    ComponentBytes parts;
    parts.functions.push_back({1, 0, 0, {END_0, END_0}});
    parts.functions.push_back({1, 0, 0, {Constant(Opcode::Jmp, 0, 1)}});
    ExpectFaultAt(VerifyFault::JumpOutsideFunction, 2, 0, parts.Build());
    parts.functions[1].code = {Constant(Opcode::Jmp, 0, 0)};
    ExpectAccepted(parts.Build());
  }

  TEST_METHOD(AConstantIsInTheConstantsSection)
  {
    const std::vector<std::uint64_t> two = {1, 2};
    ExpectAccepted(WithCode({Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 1), END_0}, SLOT_COUNT, 0, two));
    ExpectFaultAt(VerifyFault::NoSuchConstant, 1, 1,
                  WithCode({Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 2), END_0}, SLOT_COUNT, 0, two));
    ExpectFaultAt(VerifyFault::NoSuchConstant, 1, 0, WithCode({Constant(Opcode::ConstW, 1, 0xFFFFFFFFu), END_0}, SLOT_COUNT, 0, two));
    ExpectFaultAt(VerifyFault::NoSuchConstant, 1, 0, WithCode({Constant(Opcode::ConstW, 1, 0), END_0}));
  }

  // ── One spelling: the constants section ───────────────────────────────────────────────────────────────────────

  TEST_METHOD(ConstantsAreFirstLoadedInTheOrderTheyAreHeld)
  {
    const std::vector<std::uint64_t> two = {1, 2};
    ExpectFaultAt(VerifyFault::ConstantOutOfOrder, 1, 0,
                  WithCode({Constant(Opcode::ConstW, 1, 1), Constant(Opcode::ConstW, 1, 0), END_0}, SLOT_COUNT, 0, two));
    ExpectFaultAt(VerifyFault::ConstantOutOfOrder, 1, 2,
                  WithCode({Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 2), END_0},
                           SLOT_COUNT, 0, {1, 2, 3}));
    // Loaded again, an entry may be loaded in any order: only the first load of each is placed.
    ExpectAccepted(WithCode({Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 1), Constant(Opcode::ConstW, 1, 0),
                             Constant(Opcode::ConstW, 1, 1), END_0},
                            SLOT_COUNT, 0, two));
  }

  TEST_METHOD(TheOrderOfFirstLoadsRunsThroughTheFunctionsInTheirOrder)
  {
    ComponentBytes parts;
    parts.functions.push_back({1, 0, 0, {Constant(Opcode::ConstW, 0, 0), END_0}});
    parts.functions.push_back({1, 0, 0, {Constant(Opcode::ConstW, 0, 1), END_0}});
    parts.constants = {1, 2};
    ExpectAccepted(parts.Build());
    parts.functions[0].code = {Constant(Opcode::ConstW, 0, 1), END_0};
    parts.functions[1].code = {Constant(Opcode::ConstW, 0, 0), END_0};
    ExpectFaultAt(VerifyFault::ConstantOutOfOrder, 1, 0, parts.Build());
  }

  TEST_METHOD(EveryConstantIsLoaded)
  {
    ExpectConstantFault(VerifyFault::ConstantUnused, 0, WithCode({END_0}, SLOT_COUNT, 0, {1}));
    ExpectConstantFault(VerifyFault::ConstantUnused, 1, WithCode({Constant(Opcode::ConstW, 1, 0), END_0}, SLOT_COUNT, 0, {1, 2}));
    ExpectConstantFault(VerifyFault::ConstantUnused, 2,
                        WithCode({Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 1), END_0}, SLOT_COUNT, 0, {1, 2, 3}));
  }

  TEST_METHOD(NoTwoConstantsHoldTheSameNumber)
  {
    const std::vector<std::uint64_t> threeLoads = {Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 1),
                                                   Constant(Opcode::ConstW, 1, 2), END_0};
    ExpectConstantFault(VerifyFault::ConstantRepeated, 1, WithCode(threeLoads, SLOT_COUNT, 0, {7, 7, 8}));
    ExpectConstantFault(VerifyFault::ConstantRepeated, 2, WithCode(threeLoads, SLOT_COUNT, 0, {7, 8, 7}));
    ExpectConstantFault(VerifyFault::ConstantRepeated, 2, WithCode(threeLoads, SLOT_COUNT, 0, {8, 7, 7}));
    // The first repeat in the section is reported, whichever number repeats.
    const std::vector<std::uint64_t> fourLoads = {Constant(Opcode::ConstW, 1, 0), Constant(Opcode::ConstW, 1, 1),
                                                  Constant(Opcode::ConstW, 1, 2), Constant(Opcode::ConstW, 1, 3), END_0};
    ExpectConstantFault(VerifyFault::ConstantRepeated, 2, WithCode(fourLoads, SLOT_COUNT, 0, {9, 1, 9, 1}));
    ExpectConstantFault(VerifyFault::ConstantRepeated, 3, WithCode(fourLoads, SLOT_COUNT, 0, {9, 1, 2, 1}));
    ExpectAccepted(WithCode(fourLoads, SLOT_COUNT, 0, {0, 0xFFFFFFFFFFFFFFFFu, 1, 0x8000000000000000u}));
  }

  TEST_METHOD(ANumberInAnInstructionIsAnyNumber)
  {
    ExpectAccepted(
      WithCode({Constant(Opcode::Const32, 1, 0xFFFFFFFFu), Constant(Opcode::Const64, 1, 0x80000000u), Fields(Opcode::Ld8U, 1, 1, 0xFFFF),
                Fields(Opcode::St64, 1, 1, 0xFFFF), Constant(Opcode::Stop, 0, 0xFFFFFFFFu), END_0}));
  }

  // ── Calls ─────────────────────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(ACallNamesAFunctionOfTheTable)
  {
    ExpectAccepted(WithCode({Fields(Opcode::Call, FUNCTION_COUNT, 0, 0), END_0}));
    ExpectFaultAt(VerifyFault::NoSuchFunction, 1, 0, WithCode({Fields(Opcode::Call, 0, 0, 0), END_0}));
    ExpectFaultAt(VerifyFault::NoSuchFunction, 1, 0, WithCode({Fields(Opcode::Call, FUNCTION_COUNT + 1, 0, 0), END_0}));
    ExpectFaultAt(VerifyFault::NoSuchFunction, 1, 0, WithCode({Fields(Opcode::Call, 0xFFFF, 0, 0), END_0}));
    // A function may call itself.
    ExpectAccepted(WithCode({Fields(Opcode::Call, 1, 0, 0), END_0}));
  }

  TEST_METHOD(ACallsParametersAreARunOfSlotsInTheFrame)
  {
    // Two parameters, from slot b: the last run that fits starts two before the end.
    ExpectAccepted(WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS, SLOT_COUNT - 2, 0), END_0}));
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS, SLOT_COUNT - 1, 0), END_0}));
    ExpectAccepted(WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS_NONE, SLOT_COUNT - 2, 0), END_0}));
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS_NONE, SLOT_COUNT - 1, 0), END_0}));
    // In a frame of one slot there is no room for two.
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS, 0, 0), END_0}, 1));
  }

  TEST_METHOD(ACallsFieldsThatStandForNothingAreZero)
  {
    // No parameters: b stands for nothing.
    ExpectAccepted(WithCode({Fields(Opcode::Call, TAKES_NONE_RETURNS, 0, LAST_SLOT), END_0}));
    ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithCode({Fields(Opcode::Call, TAKES_NONE_RETURNS, 1, LAST_SLOT), END_0}));
    ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithCode({Fields(Opcode::Call, TAKES_NONE_RETURNS_NONE, 1, 0), END_0}));
    // No result: c stands for nothing.
    ExpectAccepted(WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS_NONE, 1, 0), END_0}));
    ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithCode({Fields(Opcode::Call, TAKES_TWO_RETURNS_NONE, 1, 1), END_0}));
    ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithCode({Fields(Opcode::Call, TAKES_NONE_RETURNS_NONE, 0, 1), END_0}));
    // A result goes to a slot of the frame.
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::Call, TAKES_NONE_RETURNS, 0, SLOT_COUNT), END_0}));
  }

  TEST_METHOD(ACallThroughAPointerHasItsParametersInTheFrame)
  {
    // b parameters in the slots after a. With a at slot 3 of 8, four fit and five do not.
    for (const Opcode call : {Opcode::CallP, Opcode::CallPV})
    {
      const std::uint32_t result = call == Opcode::CallP ? 1u : 0u;
      ExpectAccepted(WithCode({Fields(call, 3, 4, result), END_0}));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(call, 3, 5, result), END_0}));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(call, 3, 0xFFFF, result), END_0}));
      // With no parameters, the last slot will do.
      ExpectAccepted(WithCode({Fields(call, LAST_SLOT, 0, result), END_0}));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(call, LAST_SLOT, 1, result), END_0}));
    }
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::CallP, 1, 1, SLOT_COUNT), END_0}));
    ExpectFaultAt(VerifyFault::UnusedFieldNotZero, 1, 0, WithCode({Fields(Opcode::CallPV, 1, 1, 1), END_0}));
  }

  TEST_METHOD(CompareReadsTheSlotAfterItsSecond)
  {
    ExpectAccepted(WithCode({Fields(Opcode::Compare, 1, LAST_SLOT - 1, 1), END_0}));
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::Compare, 1, LAST_SLOT, 1), END_0}));
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Fields(Opcode::Compare, 0, 0, 0), END_0}, 1));
  }

  TEST_METHOD(AFunctionReturnsWhatItsRecordSays)
  {
    ExpectAccepted(WithCode({RET_S0}, SLOT_COUNT, 1));
    ExpectFaultAt(VerifyFault::WrongReturn, 1, 0, WithCode({RET_S0}, SLOT_COUNT, 0));
    ExpectAccepted(WithCode({RETV}, SLOT_COUNT, 0));
    ExpectFaultAt(VerifyFault::WrongReturn, 1, 0, WithCode({RETV}, SLOT_COUNT, 1));
    // Not only as the last instruction.
    ExpectFaultAt(VerifyFault::WrongReturn, 1, 1, WithCode({END_0, RET_S0, END_0}, SLOT_COUNT, 0));
  }

  // ── Calls across an interface ─────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(ACallAcrossAnInterfaceNamesOneInTheList)
  {
    for (const Opcode call : {Opcode::CallI, Opcode::RetryI, Opcode::LookUpI})
    {
      ExpectAccepted(WithCode({Constant(call, 0, OperationOf(FUSED, 0)), END_0}));
      ExpectAccepted(WithCode({Constant(call, 0, OperationOf(FUSED, 1)), END_0}));
      ExpectFaultAt(VerifyFault::NoSuchInterface, 1, 0, WithCode({Constant(call, 0, OperationOf(INTERFACE_COUNT, 0)), END_0}));
      ExpectFaultAt(VerifyFault::NoSuchInterface, 1, 0, WithCode({Constant(call, 0, OperationOf(0xFFFF, 0xFFFF)), END_0}));
    }
  }

  TEST_METHOD(ACallAcrossAnInterfaceNamesOneOfItsOperations)
  {
    for (const Opcode call : {Opcode::CallI, Opcode::RetryI, Opcode::LookUpI})
    {
      ExpectFaultAt(VerifyFault::NoSuchOperation, 1, 0, WithCode({Constant(call, 0, OperationOf(FUSED, 2)), END_0}));
      ExpectFaultAt(VerifyFault::NoSuchOperation, 1, 0, WithCode({Constant(call, 0, OperationOf(FUSED, 0xFFFF)), END_0}));
      // An interface with no operations has none to call.
      ExpectFaultAt(VerifyFault::NoSuchOperation, 1, 0, WithCode({Constant(call, 0, OperationOf(CHILD, 0)), END_0}));
    }
  }

  TEST_METHOD(AComponentDoesNotCallAnInterfaceItExports)
  {
    ExpectFaultAt(VerifyFault::InterfaceNotCallable, 1, 0, WithCode({Constant(Opcode::CallI, 0, OperationOf(SERVICE, 0)), END_0}));
    ExpectFaultAt(VerifyFault::InterfaceNotCallable, 1, 0, WithCode({Constant(Opcode::RetryI, 0, OperationOf(SERVICE, 0)), END_0}));
    ExpectFaultAt(VerifyFault::InterfaceNotCallable, 1, 0, WithCode({Constant(Opcode::LookUpI, 0, OperationOf(SERVICE, 0)), END_0}));
    // An interface that is only named can be called: that is what its handles are for.
    ComponentBytes parts;
    const Bytes target = Join({Start(1, 1, 1, 0, "Target"), Operation("Go", 0, 0), Allowed()});
    const Crypto::Hash256 targetHash = Crypto::HashOf(Crypto::HashKind::Interface, target);
    parts.interfaces.push_back({1, Join({Start(1, 1, 1, 1, "Source"), Bytes(targetHash.begin(), targetHash.end()), Operation("Get", 0, 1),
                                         Allowed(), OneHandle(1)})});
    parts.interfaces.push_back({3, target});
    parts.functions.push_back({2, 0, 0, {Constant(Opcode::CallI, 0, OperationOf(1, 0)), END_0}});
    ExpectAccepted(parts.Build());
  }

  TEST_METHOD(ACallAcrossAnInterfaceHasItsArgumentsInTheFrame)
  {
    for (const Opcode call : {Opcode::CallI, Opcode::RetryI, Opcode::LookUpI})
    {
      // Poke passes the handle and one number: two slots after a. In a frame of 8, a can be slot 5 and not slot 6.
      ExpectAccepted(WithCode({Constant(call, 5, OperationOf(FUSED, 0)), END_0}));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Constant(call, 6, OperationOf(FUSED, 0)), END_0}));
      // Send passes the handle, an array and its count, and for the array that comes back its address, its room
      // and the address of its count: six slots, and the link is splittable, so the time to wait makes seven.
      ExpectAccepted(WithCode({Constant(call, 0, OperationOf(SPLITTABLE, 0)), END_0}, 8));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Constant(call, 0, OperationOf(SPLITTABLE, 0)), END_0}, 7));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Constant(call, 1, OperationOf(SPLITTABLE, 0)), END_0}, 8));
      // Hand passes the handle and one handle more, and the time to wait.
      ExpectAccepted(WithCode({Constant(call, 0, OperationOf(SPLITTABLE, 1)), END_0}, 4));
      ExpectFaultAt(VerifyFault::SlotOutsideFrame, 1, 0, WithCode({Constant(call, 0, OperationOf(SPLITTABLE, 1)), END_0}, 3));
    }
  }

  TEST_METHOD(AFaultIsReportedWhereItIs)
  {
    // The third function's second instruction.
    ComponentBytes parts;
    parts.functions.push_back({1, 0, 0, {END_0}});
    parts.functions.push_back({1, 0, 0, {END_0, END_0}});
    parts.functions.push_back({2, 0, 0, {END_0, Fields(Opcode::Mov, 1, 2, 0), END_0}});
    ExpectFaultAt(VerifyFault::SlotOutsideFrame, 3, 1, parts.Build());
  }
};

} // namespace Neuron::RuntimeTests
