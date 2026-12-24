// Tests/EncodingTests/StartedProgramsTests.cpp: the programs a runtime starts by itself.
#include "pch.h"
#include "Encoding/StartedPrograms.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::StartedPrograms;

[[nodiscard]] StartedPrograms OneProgram()
{
  const Encoding::RemoteCapability capability{.object = Name(0x74),
                                              .delegation = Encoding::Delegation{.token = Name(0x75), .hostingDecision = Name(0x76)}};
  return {.programs = {
            {.component = Name(0xC1),
             .app = Name(0x68),
             .holder = {.kind = Encoding::PrincipalKind::Device, .name = Name(0x11)},
             .arguments = {0x61, 0x62},
             .imports = {Encoding::ConsoleImport{}, Encoding::ActiveObjectImport{.capability = capability, .interfaceHash = Name(0x71)},
                         Encoding::WatchImport{.object = Name(0x74)}, Encoding::ViewImport{}}}}};
}

} // namespace

TEST_CLASS(StartedProgramsTests)
{
public:
  TEST_METHOD(ThePrograms)
  {
    RequireSample(SAMPLE_STARTED_PROGRAM, OneProgram(), Encoding::WriteStartedPrograms, Encoding::ReadStartedPrograms);
    RequireSample(SAMPLE_NO_STARTED_PROGRAM, StartedPrograms{}, Encoding::WriteStartedPrograms, Encoding::ReadStartedPrograms);
  }

  TEST_METHOD(AProgramLeavesNothingUnnamed)
  {
    StartedPrograms programs = OneProgram();
    programs.programs[0].component = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteStartedPrograms(programs));
    programs = OneProgram();
    programs.programs[0].app = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteStartedPrograms(programs));
    programs = OneProgram();
    programs.programs[0].imports[2] = Encoding::WatchImport{};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteStartedPrograms(programs));
  }

  TEST_METHOD(ThereAreCeilings)
  {
    StartedPrograms programs = OneProgram();
    programs.programs.assign(Encoding::STARTED_PROGRAMS_MAX + 1, OneProgram().programs[0]);
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteStartedPrograms(programs));
    programs = OneProgram();
    programs.programs[0].arguments.assign(Encoding::PROGRAM_ARGUMENTS_BYTES_MAX + 1, 0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteStartedPrograms(programs));
    programs = OneProgram();
    programs.programs[0].imports.assign(Encoding::PROGRAM_IMPORTS_MAX + 1, Encoding::ConsoleImport{});
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteStartedPrograms(programs));
  }
};

} // namespace Neuron::EncodingTests
