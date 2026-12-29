#!/usr/bin/env python3
"""Build/CheckProjectFiles.py: the build shape, the project registries and the rules clang-tidy cannot see.

AGENTS.md §1 (R2, R7, R11), §2 (the project graph, flat directories, includes spelled from the root, the
HeaderFilterRegex registry), §3 (the settings every project carries; Debug, Release and Asan aligned by rule), R12 and R13
(platform headers stay in a port) and §6 (keep the project files honest). It runs first in CI because it is seconds
and it catches what would otherwise surface as a confusing build failure or, worse, a build that passes against a
stale object. Nothing beyond the Python standard library.

Exit 0 on a clean tree; 1 with one line per finding, `<path>[:<line>]: <rule>: <message>`; 2 on a usage error.
`--list-rules` prints the fifteen rules.

The fifteen rules, in the order they run:

  Shape           Every .vcxproj: Debug and Release on x64 and ARM64 (ADR-016), Asan on x64 for the suites and every
                  library (ADR-013), Fuzz on x64 for every library; a fuzz target has Fuzz|x64 alone (ADR-022); an
                  app has Debug and Release on x64 alone, is a Utility project, compiles nothing with MSVC,
                  references Ncc, which builds it, and imports Build/App.targets, which says how (ADR-027); every other project has
                  v145; the ConfigurationType its kind needs; stdcpp23; /permissive-;
                  /W4 /WX; /sdl; /fp:precise; no EnableEnhancedInstructionSet (no /arch switch, R17); Unicode; the
                  precompiled header pch.h, created by pch.cpp; include directories exactly $(SolutionDir), plus the
                  unit-test include for a test suite; none of the Windows macro family in PreprocessorDefinitions;
                  OutDir anchored on $(SolutionDir); debug information for anything that links.
  Alignment       Debug and Release differ only in ALLOWED_TO_DIFFER (the machine-readable form of AGENTS.md §3) and
                  in _DEBUG versus NDEBUG. Asan is Debug plus exactly SANITIZER_SETTINGS, and only Asan sets those.
                  A configuration on ARM64 is the same configuration on x64, setting for setting (ADR-016). Fuzz is
                  Asan plus EnableFuzzer and nothing else, only Fuzz sets EnableFuzzer, and a fuzz target's Fuzz
                  carries FUZZER_SETTINGS (ADR-022). Nothing but Release is optimized, except OPTIMIZED_PROJECTS in
                  Debug and Asan, with OPTIMIZED_SETTINGS (ADR-141).
  Registration    Every .cpp, .h (and stray .c) on disk under a project directory is in its .vcxproj and its .filters
                  with byte-identical spelling, and every listed file exists. An app lists its .c and .h files as
                  None items, which ncc compiles and MSVC does not (ADR-027).
  Flat            No subdirectory under a project directory, except the <Project>/<Platform>/ directories named in
                  PLATFORM_SUBDIRECTORIES (Platform/Windows/). Tests/ holds the test suites' directories and those
                  of the programs a suite starts (TEST_PROGRAM_PROJECTS), and nothing else, and no suite sits at the
                  top level; Tools/ holds the development tools' and Fuzz/ the fuzz targets' in the same way.
  R7              PascalCase.h/.cpp only, plus pch.h and pch.cpp; no .hpp .cc .cxx .inl .hh .hxx .asm .s .S anywhere,
                  and no .c in these C++ projects.
  R2              No type named with an I/C/S/E/T prefix or a Base/Abstract/Impl/_t suffix.
  R11             No identifier spelled colour, initialise, serialise, normalise, quantise, synchronise, behaviour,
                  neighbour, centre, grey, cancelled or licence (comments and strings are not identifiers).
  WindowsMacro    No identifier the Windows headers define as an empty macro (far, near, IN, OUT, ...), in a test
                  suite or in any header (every header is compiled after CppUnitTest.h by its suite).
  Apps            Apps/ holds directories of an app's C and nothing else; each is PascalCase and flat, holds .c and .h
                  files only, PascalCase but for the C standard's own header names in Apps/Libc, and is held to R2
                  (those headers excepted) and R11. A directory is either one of APP_SOURCE_DIRECTORIES, which belong
                  to no project, or an app, which also holds its own .vcxproj and .filters (ADR-027). ncc compiles
                  them, MSVC never does.
  Includes        A quoted include is "pch.h", "CppUnitTest.h" (test suites only) or spelled from the repository root
                  as "<Project>/<File>.h" -- "<Project>/<Platform>/<File>.h" for a port's own header, from the files
                  beside it only; "Tests/<Project>Tests/<File>.h" for a suite's own header and
                  "Tools/<Project>/<File>.h" for a development tool's and "Fuzz/<Project>/<File>.h" for a fuzz
                  target's -- naming a file that exists; every .cpp
                  includes "pch.h" first.
  Edges           ProjectReferences and root-spelled includes follow ALLOWED_DEPENDENCIES; a reference names a
                  project of the tree by its path and its ProjectGuid.
  PlatformHeaders Outside a port's platform directory, a test suite and a program a suite starts, no Windows SDK
                  header (R12); outside those and a tool front (TOOL_FRONT_PROJECTS), none of the standard headers
                  that reach the platform (R13).
  OneHash         R28: what hashes or signs bare bytes, "Crypto/Blake2b.h", "Crypto/Sha512.h", "Crypto/Sha256.h",
                  "Crypto/Ed25519.h", "Crypto/SlhDsa.h" and "Crypto/EcdsaP256.h", is included only by a .cpp of Crypto and by CryptoTests. Every other project takes a hash through
                  "Crypto/HashKind.h", which wants the kind of the thing, and signs and checks such a hash through
                  "Crypto/SigningKey.h", "Crypto/HashBasedSigningKey.h" and "Crypto/Signature.h".
  HeaderFilter    .clang-tidy's HeaderFilterRegex names every project that is not a test suite or an app, by its
                  directory, and matches a header directly inside every such project directory.
  Solution        NeuronCore.slnx lists exactly the projects of PROJECTS with their ProjectGuids, only the x64 and
                  ARM64 platforms and only the Debug, Release, Asan and Fuzz build types. A project without Asan or
                  Fuzz is mapped to Debug and not built in it; one with it is mapped to Debug and not built in it on
                  ARM64; a fuzz target is built in Fuzz|x64 alone; an app is mapped to x64 on ARM64 and built in
                  Debug|x64 and Release|x64 alone. No two projects share a GUID.
"""
import argparse
import os
import pathlib
import re
import sys
import xml.etree.ElementTree as ElementTree

ROOT = pathlib.Path(__file__).resolve().parent.parent
MSBUILD_NAMESPACE = "http://schemas.microsoft.com/developer/msbuild/2003"
SOLUTION = "NeuronCore.slnx"
CLANG_TIDY_CONFIG = ".clang-tidy"

# name -> directory relative to the root. A project is a top-level directory of its own name; a test suite is
# <Project>Tests inside Tests/, which holds the suites and nothing else; and a development tool, with a library
# only such tools use, is inside Tools/ in the same way (AGENTS.md §2, ADR-011).
TESTS_DIRECTORY = "Tests"
TOOLS_DIRECTORY = "Tools"
FUZZ_DIRECTORY = "Fuzz"
PROJECTS = {
  "CoreLibrary": "CoreLibrary",
  "Crypto": "Crypto",
  "PCode": "PCode",
  "Runtime": "Runtime",
  "Platform": "Platform",
  "Session": "Session",
  "Sync": "Sync",
  "LauncherCore": "LauncherCore",
  "GateCore": "GateCore",
  "PlacementCore": "PlacementCore",
  "ScreenCore": "ScreenCore",
  "SecurityKeyCore": "SecurityKeyCore",
  "BrokerCore": "BrokerCore",
  "ObjectStoreCore": "ObjectStoreCore",
  "RuntimeServiceCore": "RuntimeServiceCore",
  "InstanceCore": "InstanceCore",
  "IntakeCore": "IntakeCore",
  "AppPackage": "AppPackage",
  "FixtureCore": "Tools/FixtureCore",
  "PackCore": "Tools/PackCore",
  "Encoding": "Encoding",
  "Ipc": "Ipc",
  "Merge": "Merge",
  "WorkspaceCore": "WorkspaceCore",
  "Views": "Views",
  "Drawing": "Drawing",
  "Rules": "Rules",
  "SimulatedPlatform": "Tools/SimulatedPlatform",
  "ComponentWriter": "Tools/ComponentWriter",
  "OutsideMock": "Tools/OutsideMock",
  "Assembler": "Tools/Assembler",
  "Pasm": "Tools/Pasm",
  "NccCore": "Tools/NccCore",
  "Ncc": "Tools/Ncc",
  "Launcher": "Launcher",
  "Gate": "Gate",
  "Placement": "Placement",
  "Screen": "Screen",
  "SecurityKey": "SecurityKey",
  "Broker": "Broker",
  "ObjectStore": "ObjectStore",
  "RuntimeService": "RuntimeService",
  "Instance": "Instance",
  "HandIn": "HandIn",
  "Intake": "Intake",
  "Fixture": "Tools/Fixture",
  "Pack": "Tools/Pack",
  "StandIn": "Tools/StandIn",
  "SigningRuntime": "Tools/SigningRuntime",
  "ShortDayStore": "Tools/ShortDayStore",
  "WorkspaceRuntime": "Tools/WorkspaceRuntime",
  "CoreLibraryTests": "Tests/CoreLibraryTests",
  "CryptoTests": "Tests/CryptoTests",
  "PCodeTests": "Tests/PCodeTests",
  "RuntimeTests": "Tests/RuntimeTests",
  "PlatformTests": "Tests/PlatformTests",
  "PortProbe": "Tests/PortProbe",
  "AssemblerTests": "Tests/AssemblerTests",
  "ComponentWriterTests": "Tests/ComponentWriterTests",
  "NccCoreTests": "Tests/NccCoreTests",
  "EncodingTests": "Tests/EncodingTests",
  "IpcTests": "Tests/IpcTests",
  "MergeTests": "Tests/MergeTests",
  "WorkspaceCoreTests": "Tests/WorkspaceCoreTests",
  "ViewsTests": "Tests/ViewsTests",
  "DrawingTests": "Tests/DrawingTests",
  "RulesTests": "Tests/RulesTests",
  "SimulatedPlatformTests": "Tests/SimulatedPlatformTests",
  "SessionTests": "Tests/SessionTests",
  "SyncTests": "Tests/SyncTests",
  "LauncherProbe": "Tests/LauncherProbe",
  "LauncherCoreTests": "Tests/LauncherCoreTests",
  "GateCoreTests": "Tests/GateCoreTests",
  "PlacementCoreTests": "Tests/PlacementCoreTests",
  "ScreenCoreTests": "Tests/ScreenCoreTests",
  "SecurityKeyCoreTests": "Tests/SecurityKeyCoreTests",
  "BrokerCoreTests": "Tests/BrokerCoreTests",
  "ObjectStoreCoreTests": "Tests/ObjectStoreCoreTests",
  "RuntimeServiceCoreTests": "Tests/RuntimeServiceCoreTests",
  "InstanceCoreTests": "Tests/InstanceCoreTests",
  "IntakeCoreTests": "Tests/IntakeCoreTests",
  "AppPackageTests": "Tests/AppPackageTests",
  "FixtureCoreTests": "Tests/FixtureCoreTests",
  "SystemTests": "Tests/SystemTests",
  "CallValuesFuzz": "Fuzz/CallValuesFuzz",
  "ComponentFuzz": "Fuzz/ComponentFuzz",
  "DescriptionFuzz": "Fuzz/DescriptionFuzz",
  "InstanceFuzz": "Fuzz/InstanceFuzz",
  "NamesFuzz": "Fuzz/NamesFuzz",
  "PrinterFuzz": "Fuzz/PrinterFuzz",
  "StoreFuzz": "Fuzz/StoreFuzz",
  "GateFuzz": "Fuzz/GateFuzz",
  "IpcFuzz": "Fuzz/IpcFuzz",
  "EncodingFuzz": "Fuzz/EncodingFuzz",
  "ServiceCallsFuzz": "Fuzz/ServiceCallsFuzz",
  "MergeFuzz": "Fuzz/MergeFuzz",
  "RuntimeRecordsFuzz": "Fuzz/RuntimeRecordsFuzz",
  "SyncFuzz": "Fuzz/SyncFuzz",
  "PackageFuzz": "Fuzz/PackageFuzz",
  "DrawingFuzz": "Fuzz/DrawingFuzz",
  "FontFuzz": "Fuzz/FontFuzz",
  "Hello": "Apps/Hello",
  "Board": "Apps/Board",
  "Caller": "Apps/Caller",
  "Ledger": "Apps/Ledger",
  "Tally": "Apps/Tally",
}
APPS_DIRECTORY = "Apps"
TEST_PROJECTS = {name for name in PROJECTS if name.endswith("Tests")}
# A program a test suite starts, to see from outside what a process the port starts can and cannot do. It sits in
# Tests/ beside the suites, and like a suite it may reach the platform directly, which is what it is there to try
# (ADR-025). It is an application, so it has no Asan.
TEST_PROGRAM_PROJECTS = {"PortProbe", "LauncherProbe"}
TOOL_PROJECTS = {name for name, directory in PROJECTS.items() if directory.startswith(TOOLS_DIRECTORY + "/")}
APPLICATION_PROJECTS = {"Pasm", "Ncc", "PortProbe", "LauncherProbe", "Launcher", "Gate", "Placement", "Screen", "SecurityKey", "Broker", "ObjectStore", "RuntimeService", "Instance", "Fixture", "StandIn", "SigningRuntime", "ShortDayStore", "WorkspaceRuntime", "Intake", "HandIn", "Pack"}
# A fuzz target is an executable of its own in Fuzz/, built in the Fuzz configuration and in nothing else (ADR-022).
FUZZ_PROJECTS = {name for name, directory in PROJECTS.items() if directory.startswith(FUZZ_DIRECTORY + "/")}
# An app is C that ncc compiles into a component: a Utility project in Apps/ that MSVC compiles nothing in, built in
# Debug and Release on x64 alone, after the Ncc it references (ADR-027).
APP_PROJECTS = {name for name, directory in PROJECTS.items() if directory.startswith(APPS_DIRECTORY + "/")}
APP_CONFIGURATIONS = ("Debug|x64", "Release|x64")
APP_COMPILER = "Ncc"
# How every app is built, in one file that its project imports last, after MSBuild's own targets.
APP_IMPORTS = ["$(VCTargetsPath)\\Microsoft.Cpp.targets", "..\\..\\Build\\App.targets"]
SANITIZED_PROJECTS = set(PROJECTS) - APPLICATION_PROJECTS - FUZZ_PROJECTS - APP_PROJECTS
# Every library carries Fuzz, so that the code a fuzz target reaches is instrumented for coverage (ADR-022).
FUZZED_LIBRARIES = SANITIZED_PROJECTS - TEST_PROJECTS

# The fronts of development tools (AGENTS.md R13): they read and write files for a core that touches no platform, so
# they may use the whole standard library. They are not a port, so the Windows SDK stays out of them all the same.
TOOL_FRONT_PROJECTS = {"Pasm", "Ncc", "Fixture", "HandIn", "Pack"}

# The project graph (AGENTS.md §2): what each project may include from and reference. Self is implied.
ALLOWED_DEPENDENCIES = {
  "CoreLibrary": set(),
  "Crypto": {"CoreLibrary"},
  "PCode": {"CoreLibrary"},
  "Runtime": {"PCode", "Crypto", "CoreLibrary"},
  # The platform contract and, in Platform/Windows/, its port (ADR-025). It knows no service and no layer above it.
  "Platform": set(),
  # The one writer of a component file, for the assembler and for the compiler (ADR-010). Runtime never meets it.
  "ComponentWriter": {"PCode", "Crypto", "CoreLibrary"},
  "Assembler": {"ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  "OutsideMock": {"Runtime", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  "Pasm": {"Assembler", "ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  # The compiler's core writes a component through the same writer as the assembler, and never meets the assembler.
  "NccCore": {"ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  "Ncc": {"NccCore", "ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  "CoreLibraryTests": {"CoreLibrary"},
  "CryptoTests": {"Crypto", "CoreLibrary"},
  "PCodeTests": {"PCode", "CoreLibrary"},
  # PlatformTests drives the real port of the machine it runs on, through the contract alone (ADR-025).
  "PlatformTests": {"Platform"},
  # The probe gets its channel and start-up bytes from the port, as any process the port starts does (ADR-025).
  "PortProbe": {"Platform"},
  # RuntimeTests may also use Assembler: its test programs are .pasm text, assembled in the test process (ADR-001).
  # And ComponentWriter: what the writer writes from parts is verified and run there (ADR-010).
  "RuntimeTests": {"Runtime", "Assembler", "ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  "AssemblerTests": {"Assembler", "ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  "ComponentWriterTests": {"ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  # NccCoreTests runs what it compiles: each test program is verified and run by the runtime (ADR-012).
  "NccCoreTests": {"NccCore", "Runtime", "ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  # The fuzz target of a call's values: Runtime/CallValues on made-up messages and answers (ADR-022).
  "CallValuesFuzz": {"Runtime", "PCode", "Crypto", "CoreLibrary"},
  # The component reader's fuzz target: Runtime::Component::Verify on made-up bytes (ADR-022).
  "ComponentFuzz": {"Runtime", "PCode", "Crypto", "CoreLibrary"},
  # The description reader's fuzz target: PCode::ReadInterfaceDescription, and what it reads written back by the writer.
  "DescriptionFuzz": {"ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  # The fuzz target of a running instance: Runtime::Instance on made-up code, calls and answers (ADR-022).
  "InstanceFuzz": {"Runtime", "PCode", "Crypto", "CoreLibrary"},
  # The names object's: PCode::ReadNameObject, and what it reads written back by the writer (ADR-098).
  "NamesFuzz": {"ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  # The printer's fuzz target: Assembler::Print on made-up bytes, and what it prints assembled again (ADR-005).
  "PrinterFuzz": {"Assembler", "Runtime", "ComponentWriter", "PCode", "Crypto", "CoreLibrary"},
  # The store reader's fuzz target: Platform::StoreLog on made-up files. It touches no platform (ADR-035).
  "StoreFuzz": {"Platform"},
  # The fuzz target of what the network gate does with a datagram: GateCore::DatagramFilter (ADR-051).
  "GateFuzz": {"GateCore", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The IPC's fuzz target: Ipc::Connection against whatever the other end sends (ADR-044).
  "IpcFuzz": {"Ipc", "Platform", "PCode", "CoreLibrary"},
  "ServiceCallsFuzz": {"Encoding", "PCode", "Crypto", "CoreLibrary"},
  "RuntimeRecordsFuzz": {"AppPackage", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  # The store reader's fuzz target: Platform::StoreLog on made-up files. It touches no platform (ADR-035).
  "StoreFuzz": {"Platform"},
  # The libraries the services are built from, and their suites (ADR-042).
  "Encoding": {"PCode", "Crypto", "CoreLibrary"},
  "EncodingTests": {"Encoding", "PCode", "Crypto", "CoreLibrary"},
  # The fuzz target of every reader in Encoding (ADR-043).
  "EncodingFuzz": {"Encoding", "PCode", "Crypto", "CoreLibrary"},
  "MergeFuzz": {"Merge", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  # A call's record is bytes to Ipc, so it meets no Encoding; PCode is for the outcome of a call without an answer (ADR-044).
  "Ipc": {"Platform", "PCode", "CoreLibrary"},
  "IpcTests": {"Ipc", "SimulatedPlatform", "Platform", "PCode", "CoreLibrary"},
  "Merge": {"Encoding", "PCode", "Crypto", "CoreLibrary"},
  "MergeTests": {"Merge", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  "WorkspaceCore": {"Merge", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  # Tests/ObjectStoreCoreTests/SyncWorld.h is two stores that sync, for a test on what two devices show (ADR-087).
  "WorkspaceCoreTests": {"WorkspaceCore", "ObjectStoreCoreTests", "Merge", "ObjectStoreCore", "SimulatedPlatform", "Sync", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # What a person sees and is asked, as lists of what to draw. ScreenCore only measures and marks them in the suite (ADR-107).
  "Views": {"WorkspaceCore", "Drawing", "Merge", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "ViewsTests": {"Views", "ScreenCore", "WorkspaceCore", "Drawing", "Merge", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # What a view hands over, as pixels. It knows no port and no service, and no key or hash (ADR-120, ADR-121).
  "Drawing": {"CoreLibrary"},
  "DrawingTests": {"Drawing", "CoreLibrary"},
  "DrawingFuzz": {"Drawing", "CoreLibrary"},
  "FontFuzz": {"Drawing", "CoreLibrary"},
  "Rules": {"Crypto", "CoreLibrary"},
  "RulesTests": {"Rules", "Crypto", "CoreLibrary"},
  "SimulatedPlatform": {"Platform", "CoreLibrary"},
  # Tests/PlatformTests/StoreContract.h holds what both ports are held to (ADR-113).
  "SimulatedPlatformTests": {"SimulatedPlatform", "Platform", "CoreLibrary", "PlatformTests"},
  # The services, their programs and the rest of ADR-042.
  "Session": {"Encoding", "PCode", "Crypto", "CoreLibrary"},
  "SessionTests": {"Session", "SimulatedPlatform", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  "Sync": {"Encoding", "PCode", "Crypto", "CoreLibrary"},
  "SyncTests": {"Sync", "SimulatedPlatform", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  # The fuzz target of the two readers of what object stores say to each other (ADR-062).
  "SyncFuzz": {"Sync", "Encoding", "PCode", "Crypto", "CoreLibrary"},
  "PackageFuzz": {"IntakeCore", "AppPackage", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "LauncherCore": {"Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The stand-in for every service is also run in the suite's own process, on the simulated platform (ADR-056).
  "LauncherProbe": {"Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "LauncherCoreTests": {"LauncherCore", "LauncherProbe", "SimulatedPlatform", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "GateCore": {"Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "GateCoreTests": {"GateCore", "SimulatedPlatform", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "PlacementCore": {"Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "PlacementCoreTests": {"PlacementCore", "WorkspaceCore", "Merge", "SimulatedPlatform", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "ScreenCore": {"Drawing", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "ScreenCoreTests": {"ScreenCore", "SimulatedPlatform", "Drawing", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "SecurityKeyCore": {"Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "SecurityKeyCoreTests": {"SecurityKeyCore", "SimulatedPlatform", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The broker reads what object stores say to each other in one case: a device that came back from a backup answers
  # its own store's sync for a lost device from what a storage node holds (ADR-083). Otherwise it carries it unread.
  "BrokerCore": {"Rules", "Session", "Sync", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The mock machine runs the components that a test has assembled (ADR-093).
  "BrokerCoreTests": {"BrokerCore", "LauncherCore", "OutsideMock", "Runtime", "Assembler", "ComponentWriter", "SimulatedPlatform", "Rules", "Session", "Sync", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "ObjectStoreCore": {"Sync", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "ObjectStoreCoreTests": {"ObjectStoreCore", "SimulatedPlatform", "Sync", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # Not Runtime: the service that holds the content keys takes no component apart (ADR-142).
  "RuntimeServiceCore": {"AppPackage", "Views", "WorkspaceCore", "Drawing", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The suite runs a checked component as an instance does, with Runtime and the mock machine (ADR-092).
  "RuntimeServiceCoreTests": {"AppPackageTests", "AppPackage", "RuntimeServiceCore", "OutsideMock", "Runtime", "Assembler", "ComponentWriter", "Views", "WorkspaceCore", "Drawing", "SimulatedPlatform", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "InstanceCore": {"Runtime", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # A stranger's package is taken apart here and nowhere else before the yes (ADR-142).
  "IntakeCore": {"AppPackage", "Runtime", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # How a package looks and travels, and what is stored of it; and HandIn, which brings one (ADR-142).
  "AppPackage": {"Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "InstanceCoreTests": {"InstanceCore", "SimulatedPlatform", "Assembler", "ComponentWriter", "Runtime", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "IntakeCoreTests": {"AppPackageTests", "IntakeCore", "AppPackage", "SimulatedPlatform", "Assembler", "ComponentWriter", "Runtime", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "AppPackageTests": {"AppPackage", "SimulatedPlatform", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "FixtureCore": {"AppPackage", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # PackCore reads what each component is with Runtime, as the instance later does.
  "PackCore": {"AppPackage", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The suite holds what the tool writes against what reads it: the rules, the object store's index and judge, and the
  # simulated platform; it makes its components with the assembler (ADR-066).
  "FixtureCoreTests": {"AppPackage", "FixtureCore", "Assembler", "ComponentWriter", "SimulatedPlatform", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "ObjectStoreCore", "Sync", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Launcher": {"LauncherCore", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Gate": {"GateCore", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Placement": {"PlacementCore", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Screen": {"ScreenCore", "Drawing", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "SecurityKey": {"SecurityKeyCore", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Broker": {"BrokerCore", "Rules", "Session", "Sync", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "ObjectStore": {"ObjectStoreCore", "Sync", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "RuntimeService": {"AppPackage", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Instance": {"InstanceCore", "Runtime", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # Outside the installation: a person starts it, and nothing confines it.
  "HandIn": {"AppPackage", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Intake": {"IntakeCore", "AppPackage", "Runtime", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Fixture": {"AppPackage", "FixtureCore", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "Pack": {"PackCore", "AppPackage", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The test program that takes the runtime's place in the two-machine test (Design/Demonstrator.md).
  "StandIn": {"AppPackage", "FixtureCore", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The runtime's service with the fixture's root keys as signer, for the two-machine test.
  "SigningRuntime": {"AppPackage", "FixtureCore", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # The object store with short days, and the runtime that makes a workspace without a person, for the run that shows old
  # versions going (ADR-130).
  "ShortDayStore": {"ObjectStoreCore", "Sync", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  "WorkspaceRuntime": {"AppPackage", "FixtureCore", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "Runtime", "Merge", "Rules", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
  # An app references the compiler that builds it, and nothing else: its C links nothing of NeuronCore (ADR-027).
  "Hello": {APP_COMPILER},
  "Board": {APP_COMPILER},
  "Caller": {APP_COMPILER},
  "Ledger": {APP_COMPILER},
  "Tally": {APP_COMPILER},
  # Two whole installations, simulated in one process, so every service is linked here and nowhere else (ADR-070).
  # Of ShortDayStore, a program, it includes the one header that says how long a day is there.
  "SystemTests": {"ShortDayStore", "AppPackage", "IntakeCore", "PackCore", "LauncherCore", "GateCore", "BrokerCore", "PlacementCore", "ScreenCore", "ObjectStoreCore", "RuntimeServiceCore", "Views", "WorkspaceCore", "Drawing", "InstanceCore", "FixtureCore", "SimulatedPlatform", "NccCore", "ComponentWriter", "Session", "Sync", "Merge", "Rules", "Runtime", "Ipc", "Encoding", "Platform", "PCode", "Crypto", "CoreLibrary"},
}

# AGENTS.md §2's one sanctioned subdirectory: <Project>/<Platform>/, in the project that implements the platform
# contract and in no other. Project name -> the platform directories it may have. Only the files in such a directory
# may include a Windows SDK header (PlatformHeaders). The contract's own headers sit directly in Platform/ and name no
# platform (ADR-025).
PLATFORM_SUBDIRECTORIES = {"Platform": {"Windows"}}

# Apps/ holds the C that is compiled by ncc and never by MSVC: one directory per body of app sources, flat, of .c and
# .h files only (R7, ADR-012). These directories belong to no project, so this checker is what keeps their shape; every
# other directory in Apps/ is an app, which holds its project files beside its C (ADR-027).
APP_SOURCE_DIRECTORIES = {"Nc", "Libc", "CompilerTests"}
APP_EXTENSIONS = {".c", ".h"}
APP_PROJECT_EXTENSIONS = (".vcxproj", ".vcxproj.filters")
PASCAL_CASE_DIRECTORY = re.compile(r"^[A-Z][A-Za-z0-9]*$")
PASCAL_CASE_APP_FILE = re.compile(r"^[A-Z][A-Za-z0-9]*\.(c|h)$")
# The C library keeps the names the C standard gives its headers (R4), and its own declarations keep the standard's
# spelling, `_t` and all, so R7 and R2 make way for exactly these files.
LIBC_DIRECTORY = "Apps/Libc"
C_STANDARD_HEADERS = {
  "assert.h", "complex.h", "ctype.h", "errno.h", "fenv.h", "float.h", "inttypes.h", "iso646.h", "limits.h",
  "locale.h", "math.h", "setjmp.h", "signal.h", "stdalign.h", "stdarg.h", "stdatomic.h", "stdbit.h", "stdbool.h",
  "stdckdint.h", "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "stdnoreturn.h", "string.h", "tgmath.h", "threads.h",
  "time.h", "uchar.h", "wchar.h", "wctype.h",
}

CONFIGURATIONS = ("Debug|x64", "Release|x64")

# ADR-016: ARM64 is built as well as x64, in Debug and Release, and a configuration on ARM64 is the same configuration on
# x64, setting for setting. Nothing about the processor is a setting: no /arch switch on either (R17).
PLATFORMS = ("x64", "ARM64")
ARM64_CONFIGURATIONS = ("Debug|ARM64", "Release|ARM64")
BUILD_CONFIGURATIONS = CONFIGURATIONS + ARM64_CONFIGURATIONS

# ADR-013: a third configuration, for running the test suites under AddressSanitizer. It is Debug with /fsanitize=address
# and with what MSVC requires beside it: no /RTC, no incremental link and no Edit and Continue (/ZI). Every library a
# suite links carries it too, or the code under test would not be instrumented; an application does not. It is x64 only
# (ADR-016).
SANITIZER_CONFIGURATION = "Asan|x64"
SANITIZER_SETTINGS = {
  ("Property", "EnableASAN"): "true",
  ("Property", "LinkIncremental"): "false",
  ("ClCompile", "BasicRuntimeChecks"): "Default",
  ("ClCompile", "DebugInformationFormat"): "ProgramDatabase",
}
# ADR-022: a fourth configuration, for the fuzz targets. It is Asan with libFuzzer (EnableFuzzer, /fsanitize=fuzzer), which
# also instruments the code for coverage. Every library carries it, so that what a target reaches is instrumented; a
# fuzz target has it alone. It is x64 only.
FUZZ_CONFIGURATION = "Fuzz|x64"
FUZZ_ONLY_SETTING = ("Property", "EnableFuzzer")
FUZZER_SETTINGS = dict(SANITIZER_SETTINGS)
FUZZER_SETTINGS[FUZZ_ONLY_SETTING] = "true"
ALL_CONFIGURATIONS = BUILD_CONFIGURATIONS + (SANITIZER_CONFIGURATION, FUZZ_CONFIGURATION)

# AGENTS.md §3: the four things Debug and Release differ in, as the MSBuild properties that spell them.
ALLOWED_TO_DIFFER = {
  ("Property", "UseDebugLibraries"),
  ("Property", "WholeProgramOptimization"),
  ("Property", "LinkIncremental"),
  ("ClCompile", "Optimization"),
  ("ClCompile", "FunctionLevelLinking"),
  ("ClCompile", "IntrinsicFunctions"),
  ("ClCompile", "RuntimeLibrary"),
  ("ClCompile", "WholeProgramOptimization"),
  ("Link", "EnableCOMDATFolding"),
  ("Link", "OptimizeReferences"),
  ("Link", "LinkTimeCodeGeneration"),
  ("Lib", "LinkTimeCodeGeneration"),
}

# ADR-141: one library is built optimized where every other project is not, in Debug on both processors and in Asan,
# because the suites spend most of their time in it. It carries what MSVC asks for beside an optimization there: no /RTC,
# and no Edit and Continue. Its Release is as every Release, and its Fuzz stays unoptimized, so that the fuzz targets
# still run the code as it was written under the sanitizer.
UNOPTIMIZED = "Disabled"
OPTIMIZED_PROJECTS = {"Crypto"}
OPTIMIZED_CONFIGURATIONS = ("Debug|x64", "Debug|ARM64", SANITIZER_CONFIGURATION)
OPTIMIZED_SETTINGS = {
  ("ClCompile", "Optimization"): "MaxSpeed",
  ("ClCompile", "BasicRuntimeChecks"): "Default",
  ("ClCompile", "DebugInformationFormat"): "ProgramDatabase",
}
# What that lets its Debug differ from its Release in, beside ALLOWED_TO_DIFFER, and its Fuzz from its Asan.
OPTIMIZED_MAY_DIFFER_FROM_RELEASE = {("ClCompile", "BasicRuntimeChecks"), ("ClCompile", "DebugInformationFormat")}
OPTIMIZED_MAY_DIFFER_IN_FUZZ = {("ClCompile", "Optimization")}

RUNTIME_LIBRARY_PAIR = {"MultiThreadedDebugDLL", "MultiThreadedDLL"}
CONFIGURATION_DEFINES = {"_DEBUG", "NDEBUG"}

# AGENTS.md §4: the port's own header owns these, and no .vcxproj defines any of them.
WINDOWS_MACRO_FAMILY = {"NOMINMAX", "WIN32_LEAN_AND_MEAN", "NODRAWTEXT", "NOGDI", "NOBITMAP", "NOMCX", "NOSERVICE",
                        "NOHELP"}
SOLUTION_INCLUDE = {"$(SolutionDir)", "$(SolutionDir)\\"}
UNIT_TEST_INCLUDE = "$(VCInstallDir)Auxiliary\\VS\\UnitTest\\include"
UNIT_TEST_HEADER = "CppUnitTest.h"
PRECOMPILED_HEADER = "pch.h"

BUILD_OUTPUT_DIRECTORIES = {"x64", "ARM64", ".vs"}
SOURCE_EXTENSIONS = {".cpp", ".h"}
# .c is not banned tree-wide -- an app's C is .c (R7) -- but it does not belong in any of these C++ projects.
BANNED_EXTENSIONS = {".hpp", ".cc", ".cxx", ".inl", ".hh", ".hxx", ".asm", ".s", ".S", ".c"}
R7_EXCEPTIONS = {"pch.h", "pch.cpp"}
PASCAL_CASE_FILE = re.compile(r"^[A-Z][A-Za-z0-9]*\.(cpp|h)$")

# R2: a prefix letter followed by an uppercase-led word (IFoo, CFoo, SFoo, EFoo, TFoo), or a banned suffix. The third
# character must be lowercase, so an acronym spelled as a word (`Crdt`, `Tcp`) and a lone template parameter (`T`,
# `Ts`) never match; `TTable` does, and is meant to.
BANNED_TYPE_PREFIX = re.compile(r"^[ICSET][A-Z][a-z]")
BANNED_TYPE_SUFFIX = re.compile(r"(Base|Abstract|Impl|_t)$")
TYPE_DECLARATION = re.compile(
  r"\b(?:class|struct|union|concept|enum(?:\s+(?:class|struct))?)\s+([A-Za-z_][A-Za-z0-9_]*)")
ALIAS_DECLARATION = re.compile(r"\busing\s+([A-Za-z_][A-Za-z0-9_]*)\s*=")
IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
# R11: the losing half of each spelling family, matched inside identifiers, case-insensitively.
BANNED_SPELLINGS = ("colour", "initialise", "serialise", "normalise", "quantise", "synchronise", "behaviour",
                    "neighbour", "centre", "grey", "cancelled", "licence")
# What Windows's own headers call something is the SDK's spelling, whatever family it is of.
SDK_NAMES = {"ERROR_CANCELLED", "NTE_USER_CANCELLED"}

# Identifiers the Windows headers have already taken, as OBJECT-LIKE MACROS that expand to nothing or to another
# keyword. A local or a field with one of these names does not fail to compile -- it VANISHES, and the error lands a
# line or two later on something innocent. The sibling tree learned this from a local named `far`, which minwindef.h
# defines as nothing. Clang on Linux has no windef.h at all, so no local check sees it.
#
# Here the Windows headers arrive in a test suite, through CppUnitTest.h. So the rule covers every file of a test
# suite, and every header of every project, because each header is compiled by its suite after CppUnitTest.h.
WINDOWS_MACRO_NAMES = ("far", "near", "pascal", "cdecl", "interface", "IN", "OUT", "OPTIONAL")

# R12: headers of the Windows SDK. Only a port's platform directory includes one (and a test suite, which gets them
# through CppUnitTest.h anyway). Compared case-insensitively; <intrin.h> is the compiler's, not the SDK's.
WINDOWS_SDK_HEADERS = {
  "windows.h", "winsock2.h", "ws2tcpip.h", "bcrypt.h", "ncrypt.h", "wincrypt.h", "winternl.h", "ntstatus.h",
  "winbase.h", "winnt.h", "windef.h", "minwindef.h", "winerror.h", "winuser.h", "objbase.h", "combaseapi.h",
  "shlobj.h", "shellapi.h", "fileapi.h", "handleapi.h", "memoryapi.h", "processthreadsapi.h", "synchapi.h",
  "sysinfoapi.h", "timezoneapi.h", "winreg.h", "winsvc.h", "wtypes.h", "unknwn.h", "d3d12.h", "dxgi.h",
}
# R13: the part of the standard library that is the platform under another name -- files, the console, threads,
# clocks, the random device and locales. A port, a test suite and a tool front may use them; nothing else.
PLATFORM_STANDARD_HEADERS = {
  "filesystem", "fstream", "cstdio", "stdio.h", "iostream", "print",
  "thread", "mutex", "shared_mutex", "condition_variable", "future", "semaphore", "latch", "barrier", "stop_token",
  "threads.h", "chrono", "ctime", "time.h", "random", "locale", "clocale", "locale.h",
}

# R28: nothing is hashed or signed as bare bytes. A primitive's header is for the project that holds it and for the
# suite that runs its known answers; everything else goes through the header beside it here, which wants the kind, or
# the hash that has it. A header of Crypto never includes one either, or it would arrive in every project behind that
# header's back.
BARE_BYTES_HEADERS = {
  "Crypto/Blake2b.h": "Crypto/HashKind.h",
  "Crypto/Sha512.h": "Crypto/HashKind.h",
  "Crypto/Sha256.h": "Crypto/HashKind.h",
  "Crypto/Ed25519.h": "Crypto/SigningKey.h or Crypto/Signature.h",
  "Crypto/SlhDsa.h": "Crypto/HashBasedSigningKey.h or Crypto/Signature.h",
  "Crypto/EcdsaP256.h": "Crypto/Signature.h",
}
BARE_BYTES_PROJECT = "Crypto"
BARE_BYTES_SUITE = "CryptoTests"

QUOTED_INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]+"([^"]+)"', re.MULTILINE)
ANGLE_INCLUDE = re.compile(r"^[ \t]*#[ \t]*include[ \t]+<([^>]+)>", re.MULTILINE)
ANY_INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]+([<"][^>"]+[>"])', re.MULTILINE)
ROOT_SPELLED_INCLUDE = re.compile(r"^((?:[A-Za-z0-9]+/)*[A-Za-z0-9]+)/([A-Za-z0-9]+\.h)$")
HEADER_FILTER = re.compile(r"^HeaderFilterRegex:\s*'([^']*)'\s*$", re.MULTILINE)
GUID = re.compile(r"^\{([0-9A-F]{8}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{12})\}$")


class Findings:
  """Collects `<path>[:<line>]: <rule>: <message>` lines; every rule runs, then the script exits once."""

  def __init__(self):
    self.lines = []

  def add(self, rule, path, message, line=None):
    location = f"{path}:{line}" if line else str(path)
    self.lines.append(f"{location}: {rule}: {message}")


def relative(path):
  return pathlib.Path(path).resolve().relative_to(ROOT).as_posix()


def tag(element):
  return element.tag.replace(f"{{{MSBUILD_NAMESPACE}}}", "")


def condition_matches(condition, configuration, findings, path):
  """Evaluates the configuration conditions this tree uses; anything else is a finding, not a guess."""
  if condition is None:
    return True
  text = condition.replace(" ", "")
  name, platform = configuration.split("|")
  match = re.fullmatch(r"'\$\(Configuration\)\|\$\(Platform\)'=='([^']*)'", text)
  if match:
    return match.group(1) == configuration
  match = re.fullmatch(r"'\$\(Configuration\)'=='([^']*)'", text)
  if match:
    return match.group(1) == name
  match = re.fullmatch(r"'\$\(Platform\)'=='([^']*)'", text)
  if match:
    return match.group(1) == platform
  findings.add("Shape", path, f"unsupported condition {condition!r}; only configuration conditions are evaluated")
  return False


class Project:
  """One .vcxproj, read into the effective settings of each configuration."""

  def __init__(self, name, findings):
    self.name = name
    self.directory = ROOT / PROJECTS[name]
    self.path = self.directory / f"{name}.vcxproj"
    self.filters_path = self.directory / f"{name}.vcxproj.filters"
    self.relative = relative(self.path)
    self.configurations = []
    self.properties = {configuration: {} for configuration in ALL_CONFIGURATIONS}
    self.definitions = {configuration: {} for configuration in ALL_CONFIGURATIONS}
    self.items = {}  # item type -> list of (include, metadata dict)
    self.references = []  # (Include, Project GUID text)
    self.imports = []  # the files imported at the top level, in order
    self.has_target = False  # says itself how something is built
    self.filter_items = set()
    self.findings = findings
    self.loaded = self._load()

  def _load(self):
    if not self.path.is_file():
      self.findings.add("Registration", self.relative, "project file is missing")
      return False
    try:
      root = ElementTree.parse(self.path).getroot()
    except ElementTree.ParseError as error:
      self.findings.add("Shape", self.relative, f"not well-formed XML: {error}")
      return False
    for element in root:
      kind = tag(element)
      condition = element.get("Condition")
      if kind == "ItemGroup" and element.get("Label") == "ProjectConfigurations":
        self.configurations = [child.get("Include") for child in element if tag(child) == "ProjectConfiguration"]
      elif kind == "Import":
        self.imports.append(element.get("Project", ""))
      elif kind == "Target":
        self.has_target = True
      elif kind == "PropertyGroup":
        for configuration in ALL_CONFIGURATIONS:
          if condition_matches(condition, configuration, self.findings, self.relative):
            for child in element:
              self.properties[configuration][tag(child)] = (child.text or "").strip()
      elif kind == "ItemDefinitionGroup":
        for configuration in ALL_CONFIGURATIONS:
          if condition_matches(condition, configuration, self.findings, self.relative):
            for item in element:
              metadata = self.definitions[configuration].setdefault(tag(item), {})
              for child in item:
                # MSBuild's %(Name) inside a value is the value so far; expand it, or a later group would hide an
                # earlier one and a define leaked through the shared group would never be seen.
                name = tag(child)
                value = (child.text or "").strip()
                metadata[name] = value.replace(f"%({name})", metadata.get(name, ""))
      elif kind == "ItemGroup":
        if condition is not None:
          self.findings.add("Shape", self.relative,
                            "an ItemGroup with a condition: files belong to both configurations")
        for item in element:
          item_kind = tag(item)
          metadata = {tag(child): (child.text or "").strip() for child in item}
          if item_kind == "ProjectReference":
            self.references.append((item.get("Include", ""), metadata.get("Project", "")))
          else:
            self.items.setdefault(item_kind, []).append((item.get("Include", ""), metadata))
    if self.filters_path.is_file():
      try:
        filters_root = ElementTree.parse(self.filters_path).getroot()
        for group in filters_root:
          if tag(group) == "ItemGroup":
            for item in group:
              if tag(item) in self.source_item_kinds():
                self.filter_items.add(item.get("Include", ""))
      except ElementTree.ParseError as error:
        self.findings.add("Registration", relative(self.filters_path), f"not well-formed XML: {error}")
    else:
      self.findings.add("Registration", relative(self.filters_path), "filters file is missing")
    return True

  def property(self, name, configuration="Debug|x64"):
    return self.properties[configuration].get(name)

  def metadata(self, item, name, configuration="Debug|x64"):
    return self.definitions[configuration].get(item, {}).get(name)

  def source_item_kinds(self):
    """The item types that list a project's sources: an app's are None items, which MSVC does not compile."""
    return ("None",) if self.name in APP_PROJECTS else ("ClCompile", "ClInclude")

  def expected_configurations(self):
    if self.name in APP_PROJECTS:
      return APP_CONFIGURATIONS
    if self.name in FUZZ_PROJECTS:
      return (FUZZ_CONFIGURATION,)
    if self.name in FUZZED_LIBRARIES:
      return ALL_CONFIGURATIONS
    if self.name in SANITIZED_PROJECTS:
      return BUILD_CONFIGURATIONS + (SANITIZER_CONFIGURATION,)
    return BUILD_CONFIGURATIONS

  def guid(self):
    match = GUID.match(self.property("ProjectGuid") or "")
    return match.group(1) if match else None

  def listed_files(self):
    """Include attributes of the source items, as written (backslashes and all)."""
    return {include for kind in self.source_item_kinds() for include, _ in self.items.get(kind, [])}

  def include_directories(self, configuration="Debug|x64"):
    return split_list(self.metadata("ClCompile", "AdditionalIncludeDirectories", configuration))

  def on_disk_files(self):
    """Source files under the project directory, build output excepted."""
    files = []
    for path in sorted(self.directory.rglob("*")):
      parts = path.relative_to(self.directory).parts
      if any(part in BUILD_OUTPUT_DIRECTORIES for part in parts):
        continue
      if path.is_file() and path.suffix in SOURCE_EXTENSIONS | BANNED_EXTENSIONS:
        files.append(path)
    return files

  def in_platform_directory(self, path):
    parts = path.relative_to(self.directory).parts
    return len(parts) > 1 and parts[0] in PLATFORM_SUBDIRECTORIES.get(self.name, set())


def split_list(value):
  return [entry for entry in (value or "").split(";") if entry and not entry.startswith("%(")]


def check_shape(project, findings):
  rule = "Shape"
  path = project.relative
  configurations = project.expected_configurations()
  if sorted(project.configurations) != sorted(configurations):
    findings.add(rule, path, f"project configurations are {project.configurations}; they must be {list(configurations)} "
                             "(§3, ADR-013, ADR-016, ADR-022, ADR-027)")
  if project.name in APP_PROJECTS:
    check_app_shape(project, configurations, findings)
    return
  if project.name in TEST_PROJECTS:
    configuration_type, subsystem = "DynamicLibrary", "Windows"
    if project.property("ProjectSubType") != "NativeUnitTestProject":
      findings.add(rule, path, f"ProjectSubType is {project.property('ProjectSubType')!r}, "
                               "must be 'NativeUnitTestProject' for a test suite (§3)")
  elif project.name in APPLICATION_PROJECTS or project.name in FUZZ_PROJECTS:
    configuration_type, subsystem = "Application", "Console"
  else:
    configuration_type, subsystem = "StaticLibrary", None
  expected_properties = {"PlatformToolset": "v145", "CharacterSet": "Unicode", "ConfigurationType": configuration_type}
  for configuration in configurations:
    for name, expected in expected_properties.items():
      actual = project.property(name, configuration)
      if actual != expected:
        findings.add(rule, path, f"{name} is {actual!r} in {configuration}, must be {expected!r}")
  expected_compile = {
    "LanguageStandard": "stdcpp23",
    "ConformanceMode": "true",
    "WarningLevel": "Level4",
    "TreatWarningAsError": "true",
    "SDLCheck": "true",
    "FloatingPointModel": "Precise",
    "PrecompiledHeader": "Use",
    "PrecompiledHeaderFile": PRECOMPILED_HEADER,
  }
  for configuration in configurations:
    for name, expected in expected_compile.items():
      actual = project.metadata("ClCompile", name, configuration)
      if actual != expected:
        findings.add(rule, path, f"ClCompile.{name} is {actual!r} in {configuration}, must be {expected!r} (§3)")
    instruction_set = project.metadata("ClCompile", "EnableEnhancedInstructionSet", configuration)
    if instruction_set is not None:
      findings.add(rule, path, f"ClCompile.EnableEnhancedInstructionSet is {instruction_set!r} in {configuration}; "
                               "no /arch switch, each processor's baseline is the target (R17)")
    if subsystem is not None:
      if project.metadata("Link", "SubSystem", configuration) != subsystem:
        findings.add(rule, path, f"Link.SubSystem is {project.metadata('Link', 'SubSystem', configuration)!r} in "
                                 f"{configuration}, must be {subsystem!r}")
      if project.metadata("Link", "GenerateDebugInformation", configuration) != "true":
        findings.add(rule, path, f"Link.GenerateDebugInformation is not true in {configuration}; both "
                                 "configurations have debug information (§3)")
  defines = set()
  for configuration in configurations:
    defines |= set(split_list(project.metadata("ClCompile", "PreprocessorDefinitions", configuration)))
  leaked = sorted(defines & WINDOWS_MACRO_FAMILY)
  if leaked:
    findings.add(rule, path,
                 f"PreprocessorDefinitions defines {leaked}; the port's own header owns the Windows macro family (§4)")
  for configuration in configurations:
    entries = project.include_directories(configuration)
    solution_entries = [entry for entry in entries if entry in SOLUTION_INCLUDE]
    if len(solution_entries) != 1:
      findings.add(rule, path, f"include directories in {configuration} name $(SolutionDir) "
                               f"{len(solution_entries)} times; it is the one project include directory (§2)")
    for entry in entries:
      if entry in SOLUTION_INCLUDE:
        continue
      if entry == UNIT_TEST_INCLUDE:
        if project.name not in TEST_PROJECTS:
          findings.add(rule, path, f"include directory {entry!r} belongs to test suites only")
        continue
      findings.add(rule, path, f"include directory {entry!r} in {configuration}; the repository root, as "
                               "$(SolutionDir), is the only one, and headers are spelled from it (§2)")
    if project.name in TEST_PROJECTS and UNIT_TEST_INCLUDE not in entries:
      findings.add(rule, path, f"a test suite needs {UNIT_TEST_INCLUDE!r} on its include path in {configuration}")
  out_dir = project.property("OutDir", configurations[0])
  if not out_dir or not out_dir.startswith("$(SolutionDir)"):
    findings.add(rule, path, f"OutDir is {out_dir!r}; it must be anchored on $(SolutionDir) (§3)")
  pch_items = [metadata for include, metadata in project.items.get("ClCompile", []) if include == "pch.cpp"]
  if not pch_items or pch_items[0].get("PrecompiledHeader") != "Create":
    findings.add(rule, path, "pch.cpp must be a ClCompile item with PrecompiledHeader Create")
  if project.guid() is None:
    findings.add(rule, path, f"ProjectGuid is {project.property('ProjectGuid')!r}; it must be an uppercase GUID in "
                             "braces")


def check_app_shape(project, configurations, findings):
  """An app is a Utility project that compiles nothing with MSVC and references the Ncc that builds it (ADR-027)."""
  rule = "Shape"
  path = project.relative
  for configuration in configurations:
    for name, expected in (("PlatformToolset", "v145"), ("ConfigurationType", "Utility")):
      actual = project.property(name, configuration)
      if actual != expected:
        findings.add(rule, path, f"{name} is {actual!r} in {configuration}, must be {expected!r} (ADR-027)")
  compiled = sorted(kind for kind in ("ClCompile", "ClInclude") if project.items.get(kind))
  compiled += sorted(kind for kind in ("ClCompile", "Link") if any(kind in project.definitions[configuration]
                                                                    for configuration in configurations))
  if compiled:
    findings.add(rule, path, f"an app has {sorted(set(compiled))}; MSVC compiles nothing in it, ncc does (ADR-027)")
  for include, _ in project.items.get("None", []):
    if pathlib.PurePosixPath(include).suffix not in APP_EXTENSIONS:
      findings.add(rule, path, f"lists {include!r} as a source; an app's sources are .c and .h (ADR-027)")
  if not [include for include, _ in project.items.get("None", []) if include.endswith(".c")]:
    findings.add(rule, path, "an app lists no .c file, so ncc has nothing to compile (ADR-027)")
  if [pathlib.PureWindowsPath(reference).stem for reference, _ in project.references] != [APP_COMPILER]:
    findings.add(rule, path, f"an app references {APP_COMPILER}, which builds it, and nothing else (ADR-027)")
  if project.imports[-2:] != APP_IMPORTS or project.has_target:
    findings.add(rule, path, f"an app's last two imports are {' and '.join(APP_IMPORTS)}, and it has no target of its own: "
                             "every app is built in one way (ADR-027)")
  out_dir = project.property("OutDir", configurations[0])
  if not out_dir or not out_dir.startswith("$(SolutionDir)"):
    findings.add(rule, path, f"OutDir is {out_dir!r}; it must be anchored on $(SolutionDir) (§3)")
  if project.guid() is None:
    findings.add(rule, path, f"ProjectGuid is {project.property('ProjectGuid')!r}; it must be an uppercase GUID in "
                             "braces")


def check_alignment(project, findings):
  rule = "Alignment"
  path = project.relative
  for (item, name), expected in sorted(SANITIZER_SETTINGS.items()):
    for configuration in BUILD_CONFIGURATIONS:
      value = project.properties[configuration].get(name) if item == "Property" else project.metadata(item, name, configuration)
      if name == "EnableASAN" and value is not None:
        findings.add(rule, path, f"EnableASAN is set in {configuration}; only Asan is sanitized (ADR-013)")
    if project.name in SANITIZED_PROJECTS:
      value = (project.properties[SANITIZER_CONFIGURATION].get(name) if item == "Property"
               else project.metadata(item, name, SANITIZER_CONFIGURATION))
      if value != expected:
        findings.add(rule, path, f"{item}.{name} is {value!r} in Asan, must be {expected!r} (ADR-013)")
  if project.name in SANITIZED_PROJECTS:
    check_sanitizer_alignment(project, findings)
  if project.name not in APP_PROJECTS:
    # An app has no ARM64 configuration to be held to its x64 one (ADR-027).
    check_platform_alignment(project, findings)
  check_fuzz_alignment(project, findings)
  check_optimization(project, findings)
  debug, release = (project.properties[configuration] for configuration in CONFIGURATIONS)
  for name in sorted(set(debug) | set(release)):
    if debug.get(name) != release.get(name) and ("Property", name) not in ALLOWED_TO_DIFFER:
      findings.add(rule, path, f"property {name} is {debug.get(name)!r} in Debug and {release.get(name)!r} in Release")
  debug_items, release_items = (project.definitions[configuration] for configuration in CONFIGURATIONS)
  for item in sorted(set(debug_items) | set(release_items)):
    left, right = debug_items.get(item, {}), release_items.get(item, {})
    for name in sorted(set(left) | set(right)):
      if left.get(name) == right.get(name):
        continue
      if name == "PreprocessorDefinitions":
        difference = set(split_list(left.get(name))) ^ set(split_list(right.get(name)))
        if difference != CONFIGURATION_DEFINES:
          findings.add(rule, path,
                       f"{item}.PreprocessorDefinitions differ by {sorted(difference)}; only _DEBUG/NDEBUG may")
        continue
      if name == "RuntimeLibrary" and {left.get(name), right.get(name)} != RUNTIME_LIBRARY_PAIR:
        findings.add(rule, path, f"{item}.RuntimeLibrary must be the debug and release CRT pair, "
                                 f"not {left.get(name)!r}/{right.get(name)!r}")
        continue
      if project.name in OPTIMIZED_PROJECTS and (item, name) in OPTIMIZED_MAY_DIFFER_FROM_RELEASE:
        continue
      if (item, name) not in ALLOWED_TO_DIFFER:
        findings.add(rule, path,
                     f"{item}.{name} is {left.get(name)!r} in Debug and {right.get(name)!r} in Release (§3)")


def check_optimization(project, findings):
  """Nothing but Release is optimized, except OPTIMIZED_PROJECTS in OPTIMIZED_CONFIGURATIONS (ADR-141)."""
  rule = "Alignment"
  path = project.relative
  if project.name in APP_PROJECTS:
    # MSVC compiles nothing in an app (ADR-027).
    return
  for configuration in project.expected_configurations():
    if configuration.startswith("Release|"):
      continue
    name = configuration.split("|")[0] if configuration.endswith("|x64") else configuration
    if project.name in OPTIMIZED_PROJECTS and configuration in OPTIMIZED_CONFIGURATIONS:
      for (item, setting), expected in sorted(OPTIMIZED_SETTINGS.items()):
        value = setting_of(project, configuration, item, setting)
        if value != expected:
          findings.add(rule, path, f"{item}.{setting} is {value!r} in {name}, must be {expected!r}: this project is "
                                   "built optimized there (ADR-141)")
      continue
    value = setting_of(project, configuration, "ClCompile", "Optimization")
    if value != UNOPTIMIZED:
      findings.add(rule, path, f"ClCompile.Optimization is {value!r} in {name}, must be {UNOPTIMIZED!r}: outside Release "
                               f"only {', '.join(sorted(OPTIMIZED_PROJECTS))} is optimized, in Debug and Asan (ADR-141)")


def check_platform_alignment(project, findings):
  """A configuration on ARM64 is the same configuration on x64, setting for setting (ADR-016)."""
  rule = "Alignment"
  path = project.relative
  for x64, arm64 in zip(CONFIGURATIONS, ARM64_CONFIGURATIONS):
    left, right = project.properties[x64], project.properties[arm64]
    for name in sorted(set(left) | set(right)):
      if left.get(name) != right.get(name):
        findings.add(rule, path, f"property {name} is {left.get(name)!r} in {x64} and {right.get(name)!r} in {arm64} "
                                 "(ADR-016)")
    left_items, right_items = project.definitions[x64], project.definitions[arm64]
    for item in sorted(set(left_items) | set(right_items)):
      left, right = left_items.get(item, {}), right_items.get(item, {})
      for name in sorted(set(left) | set(right)):
        if left.get(name) != right.get(name):
          findings.add(rule, path, f"{item}.{name} is {left.get(name)!r} in {x64} and {right.get(name)!r} in {arm64} "
                                   "(ADR-016)")


def setting_of(project, configuration, item, name):
  if item == "Property":
    return project.properties[configuration].get(name)
  return project.metadata(item, name, configuration)


def check_fuzz_alignment(project, findings):
  """Fuzz is Asan plus EnableFuzzer, and only Fuzz sets EnableFuzzer (ADR-022)."""
  rule = "Alignment"
  path = project.relative
  item, name = FUZZ_ONLY_SETTING
  for configuration in ALL_CONFIGURATIONS:
    if configuration != FUZZ_CONFIGURATION and setting_of(project, configuration, item, name) is not None:
      findings.add(rule, path, f"{name} is set in {configuration}; only Fuzz runs libFuzzer (ADR-022)")
  if project.name not in FUZZED_LIBRARIES | FUZZ_PROJECTS:
    return
  for (item, name), expected in sorted(FUZZER_SETTINGS.items()):
    value = setting_of(project, FUZZ_CONFIGURATION, item, name)
    if value != expected:
      findings.add(rule, path, f"{item}.{name} is {value!r} in Fuzz, must be {expected!r} (ADR-022)")
  if project.name in FUZZ_PROJECTS:
    # A target has no Asan to be held to, so the two settings Asan takes from Debug are named here.
    for item, name, expected in (("Property", "UseDebugLibraries", "true"), ("ClCompile", "Optimization", "Disabled")):
      value = setting_of(project, FUZZ_CONFIGURATION, item, name)
      if value != expected:
        findings.add(rule, path, f"{item}.{name} is {value!r} in Fuzz, must be {expected!r} as in Asan (ADR-022)")
    return
  asan, fuzz = project.properties[SANITIZER_CONFIGURATION], project.properties[FUZZ_CONFIGURATION]
  for name in sorted(set(asan) | set(fuzz)):
    if asan.get(name) != fuzz.get(name) and ("Property", name) != FUZZ_ONLY_SETTING:
      findings.add(rule, path, f"property {name} is {asan.get(name)!r} in Asan and {fuzz.get(name)!r} in Fuzz (ADR-022)")
  asan_items, fuzz_items = project.definitions[SANITIZER_CONFIGURATION], project.definitions[FUZZ_CONFIGURATION]
  for item in sorted(set(asan_items) | set(fuzz_items)):
    left, right = asan_items.get(item, {}), fuzz_items.get(item, {})
    for name in sorted(set(left) | set(right)):
      if project.name in OPTIMIZED_PROJECTS and (item, name) in OPTIMIZED_MAY_DIFFER_IN_FUZZ:
        continue
      if left.get(name) != right.get(name):
        findings.add(rule, path, f"{item}.{name} is {left.get(name)!r} in Asan and {right.get(name)!r} in Fuzz "
                                 "(ADR-022)")


def check_sanitizer_alignment(project, findings):
  """Asan is Debug plus SANITIZER_SETTINGS, and nothing else: the trial measures the sanitizer, not a drift."""
  rule = "Alignment"
  path = project.relative
  debug, asan = project.properties["Debug|x64"], project.properties[SANITIZER_CONFIGURATION]
  for name in sorted(set(debug) | set(asan)):
    if debug.get(name) != asan.get(name) and ("Property", name) not in SANITIZER_SETTINGS:
      findings.add(rule, path, f"property {name} is {debug.get(name)!r} in Debug and {asan.get(name)!r} in Asan")
  debug_items, asan_items = project.definitions["Debug|x64"], project.definitions[SANITIZER_CONFIGURATION]
  for item in sorted(set(debug_items) | set(asan_items)):
    left, right = debug_items.get(item, {}), asan_items.get(item, {})
    for name in sorted(set(left) | set(right)):
      if left.get(name) != right.get(name) and (item, name) not in SANITIZER_SETTINGS:
        findings.add(rule, path, f"{item}.{name} is {left.get(name)!r} in Debug and {right.get(name)!r} in Asan "
                                 "(ADR-013)")


def check_registration(project, findings):
  rule = "Registration"
  listed = project.listed_files()
  listed_normalized = {entry.replace("\\", "/") for entry in listed}
  on_disk = {path.relative_to(project.directory).as_posix() for path in project.on_disk_files()}
  for missing in sorted(on_disk - listed_normalized):
    findings.add(rule, f"{relative(project.directory)}/{missing}", f"on disk but not in {project.path.name}")
  for phantom in sorted(listed_normalized - on_disk):
    findings.add(rule, project.relative, f"lists {phantom!r}, which is not on disk with that spelling")
  filters_normalized = {entry.replace("\\", "/") for entry in project.filter_items}
  for missing in sorted(listed_normalized - filters_normalized):
    findings.add(rule, relative(project.filters_path), f"{missing!r} is in the project but not in the filters")
  for phantom in sorted(filters_normalized - listed_normalized):
    findings.add(rule, relative(project.filters_path), f"lists {phantom!r}, which the project does not")
  # Spelling must be byte-identical: a case-insensitive file system hides a wrong case until CI.
  disk_by_lower = {entry.lower(): entry for entry in on_disk}
  for entry in sorted(listed_normalized):
    if entry not in on_disk and entry.lower() in disk_by_lower:
      findings.add(rule, project.relative, f"{entry!r} is spelled {disk_by_lower[entry.lower()]!r} on disk (R7)")


def check_flat(project, findings):
  allowed = PLATFORM_SUBDIRECTORIES.get(project.name, set())
  for path in sorted(project.directory.rglob("*")):
    if not path.is_dir():
      continue
    parts = path.relative_to(project.directory).parts
    if parts[0] in BUILD_OUTPUT_DIRECTORIES:
      continue
    if len(parts) > 1 or parts[0] not in allowed:
      findings.add("Flat", relative(path),
                   "a subdirectory of a project; only a port's <Project>/<Platform>/ is sanctioned (§2)")


def check_grouping_directory(findings, grouping, members, what):
  """A grouping is not a project: it holds one directory for each of its projects, and nothing else."""
  rule = "Flat"
  directory = ROOT / grouping
  expected = {pathlib.PurePosixPath(PROJECTS[name]).name for name in members}
  if directory.is_dir():
    for path in sorted(directory.iterdir()):
      if path.name in BUILD_OUTPUT_DIRECTORIES:
        continue
      if not path.is_dir():
        findings.add(rule, relative(path),
                     f"a file directly in {grouping}/; it belongs to no project, so nothing builds or checks it (§2)")
      elif path.name not in expected:
        findings.add(rule, relative(path), f"a directory in {grouping}/ that is not {what} of this tree")


def check_tests_directory(findings):
  """Tests/ holds one directory per suite or program a suite starts, and a suite is nowhere else."""
  check_grouping_directory(findings, TESTS_DIRECTORY, TEST_PROJECTS | TEST_PROGRAM_PROJECTS,
                           "a test suite or a program one starts")
  for path in sorted(ROOT.iterdir()):
    if path.is_dir() and path.name != TESTS_DIRECTORY and path.name.endswith("Tests"):
      findings.add("Flat", relative(path), f"a test suite at the top level; suites live in {TESTS_DIRECTORY}/ (§2)")


def check_tools_directory(findings):
  """Tools/ holds one directory per development tool's project, and such a project is nowhere else."""
  check_grouping_directory(findings, TOOLS_DIRECTORY, TOOL_PROJECTS, "a development tool's project")
  for name in sorted(TOOL_PROJECTS):
    if (ROOT / name).is_dir():
      findings.add("Flat", name, f"a development tool's project at the top level; it lives in {TOOLS_DIRECTORY}/ (§2)")


def check_fuzz_directory(findings):
  """Fuzz/ holds one directory per fuzz target, and a fuzz target is nowhere else (ADR-022)."""
  check_grouping_directory(findings, FUZZ_DIRECTORY, FUZZ_PROJECTS, "a fuzz target")
  for path in sorted(ROOT.iterdir()):
    if path.is_dir() and path.name != FUZZ_DIRECTORY and path.name.endswith("Fuzz"):
      findings.add("Flat", relative(path), f"a fuzz target at the top level; fuzz targets live in {FUZZ_DIRECTORY}/ (§2)")


def check_r7(project, findings):
  rule = "R7"
  for path in project.on_disk_files():
    name = path.name
    location = relative(path)
    if path.suffix == ".c":
      findings.add(rule, location, "a .c file in a C++ project; an app's C does not live here (R7)")
      continue
    if path.suffix in BANNED_EXTENSIONS:
      findings.add(rule, location, f"{path.suffix} is not used; .h and .cpp only (R7)")
      continue
    if name in R7_EXCEPTIONS:
      continue
    if not PASCAL_CASE_FILE.match(name):
      findings.add(rule, location, "a source file is PascalCase.h or PascalCase.cpp (R7)")


# The start of a raw string literal, with its encoding prefix if it has one, up to the parenthesis.
RAW_STRING_START = re.compile(r'(?:u8|u|U|L)?R"([^()\\\s"]{0,16})\(')


def strip_comments_and_strings(text):
  """Replaces comments, string and character literals with spaces, keeping newlines so line numbers survive."""
  out = []
  i = 0
  n = len(text)
  while i < n:
    two = text[i:i + 2]
    if two == "//":
      end = text.find("\n", i)
      end = n if end < 0 else end
      out.append(" " * (end - i))
      i = end
    elif two == "/*":
      end = text.find("*/", i + 2)
      end = n if end < 0 else end + 2
      out.append("".join("\n" if character == "\n" else " " for character in text[i:end]))
      i = end
    elif (raw := RAW_STRING_START.match(text, i)) and not (i > 0 and (text[i - 1].isalnum() or text[i - 1] == "_")):
      # R"delimiter( ... )delimiter": no escapes, and it may run over many lines.
      end = text.find(")" + raw.group(1) + '"', raw.end())
      end = n if end < 0 else end + len(raw.group(1)) + 2
      out.append("".join("\n" if character == "\n" else " " for character in text[i:end]))
      i = end
    elif text[i] == '"' and (i == 0 or text[i - 1] != "'"):
      j = i + 1
      while j < n and text[j] != '"' and text[j] != "\n":
        j += 2 if text[j] == "\\" else 1
      out.append(" " * (min(j + 1, n) - i))
      i = min(j + 1, n)
    elif text[i] == "'":
      j = i + 1
      while j < n and text[j] != "'" and text[j] != "\n":
        j += 2 if text[j] == "\\" else 1
      out.append(" " * (min(j + 1, n) - i))
      i = min(j + 1, n)
    else:
      out.append(text[i])
      i += 1
  return "".join(out)


def line_of(text, offset):
  return text.count("\n", 0, offset) + 1


def check_r2_r11_and_windows_macros(project, findings):
  for path in project.on_disk_files():
    if path.suffix not in SOURCE_EXTENSIONS:
      continue
    sees_windows = project.name in TEST_PROJECTS | TEST_PROGRAM_PROJECTS or path.suffix == ".h"
    check_r2_r11_in_file(path, relative(path), True, sees_windows, findings)


def check_r2_r11_in_file(path, location, checks_r2, sees_windows, findings):
  text = strip_comments_and_strings(path.read_text(encoding="utf-8", errors="replace"))
  if checks_r2:
    names = [(m.group(1), m.start(1)) for m in TYPE_DECLARATION.finditer(text)]
    names += [(m.group(1), m.start(1)) for m in ALIAS_DECLARATION.finditer(text)]
    for name, offset in names:
      if BANNED_TYPE_PREFIX.match(name) or BANNED_TYPE_SUFFIX.search(name):
        findings.add("R2", location, f"type {name!r} carries a prefix or affix; name the concept (R2)",
                     line_of(text, offset))
  for match in IDENTIFIER.finditer(text):
    name = match.group(0)
    if name in SDK_NAMES:
      continue
    lowered = name.lower()
    for spelling in BANNED_SPELLINGS:
      if spelling in lowered:
        findings.add("R11", location,
                     f"identifier {name!r} spells {spelling!r}; the SDK's spelling wins (R11)",
                     line_of(text, match.start()))
        break
    if sees_windows and name in WINDOWS_MACRO_NAMES:
      findings.add("WindowsMacro", location,
                   f"identifier {name!r} is an object-like macro in the Windows headers; it expands to nothing and "
                   f"the compiler reports the error somewhere else. Rename it",
                   line_of(text, match.start()))


def include_lines(path):
  """The text of a source file with comments and literals blanked, except that #include operands survive."""
  raw = path.read_text(encoding="utf-8", errors="replace")
  stripped = strip_comments_and_strings(raw)
  # An #include's operand is a string literal to the stripper; take the operands from the raw text, but only on lines
  # that still begin with #include once comments are gone, so a commented-out include is not read.
  live_lines = {line_of(stripped, match.start()) for match in re.finditer(r"^[ \t]*#[ \t]*include\b", stripped,
                                                                          re.MULTILINE)}
  return raw, live_lines


def check_includes_and_edges(projects, findings):
  by_name = {project.name: project for project in projects}
  name_by_directory = {directory: name for name, directory in PROJECTS.items() if name in by_name}
  guid_by_name = {project.name: project.guid() for project in projects}
  for project in projects:
    allowed = ALLOWED_DEPENDENCIES[project.name] | {project.name}
    # An app's C includes as ncc resolves it, from the app's include directories; check_apps holds its files.
    checks_includes = project.name not in APP_PROJECTS
    for reference, reference_guid in project.references:
      windows_path = pathlib.PureWindowsPath(reference)
      name = windows_path.stem
      if name not in PROJECTS:
        findings.add("Edges", project.relative, f"references {reference!r}, which is not a project of this tree")
        continue
      expected_path = os.path.relpath(by_name[name].path, project.directory).replace("/", "\\") \
          if name in by_name else reference
      if reference != expected_path:
        findings.add("Edges", project.relative, f"references {reference!r}; spell it {expected_path!r}")
      if name not in allowed:
        findings.add("Edges", project.relative, f"references {name}, which the project graph does not allow (§2)")
      expected_guid = guid_by_name.get(name)
      if expected_guid and reference_guid != f"{{{expected_guid}}}":
        findings.add("Edges", project.relative,
                     f"references {name} as {reference_guid!r}, but its ProjectGuid is {{{expected_guid}}}")
    for path in project.on_disk_files():
      if path.suffix not in SOURCE_EXTENSIONS or not checks_includes:
        continue
      location = relative(path)
      raw, live_lines = include_lines(path)
      operands = [(line_of(raw, match.start()), match.group(1)) for match in ANY_INCLUDE.finditer(raw)]
      operands = [(line, operand) for line, operand in operands if line in live_lines]
      if path.suffix == ".cpp" and (not operands or operands[0][1] != f'"{PRECOMPILED_HEADER}"'):
        findings.add("Includes", location, f'the first include of a .cpp is "{PRECOMPILED_HEADER}" (§2, §4)',
                     operands[0][0] if operands else None)
      for line, operand in operands:
        include = operand[1:-1]
        if operand.startswith("<"):
          check_angle_include(project, path, include, location, line, findings)
          continue
        if include == PRECOMPILED_HEADER:
          if path.suffix != ".cpp":
            findings.add("Includes", location, f'a header never includes "{PRECOMPILED_HEADER}"; a .cpp does, first',
                         line)
          continue
        if include == UNIT_TEST_HEADER:
          if project.name not in TEST_PROJECTS:
            findings.add("Includes", location, f'"{UNIT_TEST_HEADER}" belongs to test suites only', line)
          continue
        match = ROOT_SPELLED_INCLUDE.match(include)
        # A port's own header, "<Project>/<Platform>/<File>.h", is for the files of that same platform directory and
        # for nothing else: platform-neutral code reaches the port through the contract's headers (§2).
        if match and "/" in match.group(1):
          owner_directory, platform = match.group(1).rsplit("/", 1)
          owner = name_by_directory.get(owner_directory)
          if owner is not None and platform in PLATFORM_SUBDIRECTORIES.get(owner, set()):
            if not (owner == project.name and project.in_platform_directory(path)
                    and path.relative_to(project.directory).parts[0] == platform):
              findings.add("Includes", location,
                           f'"{include}" is a header of the {platform} port; only the files beside it include it (§2)',
                           line)
            elif not (by_name[owner].directory / platform / match.group(2)).is_file():
              findings.add("Includes", location, f'"{include}" names no file on disk with that spelling', line)
            continue
        if not match or match.group(1) not in name_by_directory:
          findings.add("Includes", location,
                       f'"{include}" is not spelled from the repository root as "<Project>/<File>.h", '
                       f'"{TOOLS_DIRECTORY}/<Project>/<File>.h" for a development tool\'s header, '
                       f'"{FUZZ_DIRECTORY}/<Project>/<File>.h" for a fuzz target\'s, or '
                       f'"{TESTS_DIRECTORY}/<Project>Tests/<File>.h" for a suite\'s own (§2)', line)
          continue
        owner = name_by_directory[match.group(1)]
        if not (by_name[owner].directory / match.group(2)).is_file():
          findings.add("Includes", location, f'"{include}" names no file on disk with that spelling', line)
          continue
        if owner not in allowed:
          findings.add("Edges", location,
                       f'includes "{include}" from {owner}; {project.name} may include only from {sorted(allowed)} '
                       "(§2)", line)
        if include in BARE_BYTES_HEADERS and not bare_bytes_allowed(project, path):
          findings.add("OneHash", location,
                       f'includes "{include}", which hashes or signs bare bytes; go through '
                       f"{BARE_BYTES_HEADERS[include]}, which wants a kind or the hash that has one (R28)", line)


def bare_bytes_allowed(project, path):
  if project.name == BARE_BYTES_SUITE:
    return True
  return project.name == BARE_BYTES_PROJECT and path.suffix == ".cpp"


def check_angle_include(project, path, include, location, line, findings):
  rule = "PlatformHeaders"
  if project.name in TEST_PROJECTS | TEST_PROGRAM_PROJECTS or project.in_platform_directory(path):
    return
  if include.replace("\\", "/").lower() in WINDOWS_SDK_HEADERS:
    findings.add(rule, location, f"<{include}> is a Windows SDK header; only a port's platform directory includes one "
                                 "(R12)", line)
  elif include in PLATFORM_STANDARD_HEADERS and project.name not in TOOL_FRONT_PROJECTS:
    findings.add(rule, location, f"<{include}> reaches the platform; outside a port, a test suite or a tool front it "
                                 "is not used (R13)", line)


def check_header_filter(projects, findings):
  rule = "HeaderFilter"
  path = ROOT / CLANG_TIDY_CONFIG
  try:
    text = path.read_text(encoding="utf-8")
  except OSError:
    findings.add(rule, CLANG_TIDY_CONFIG, "the clang-tidy configuration is missing")
    return
  match = HEADER_FILTER.search(text)
  if not match:
    findings.add(rule, CLANG_TIDY_CONFIG, "no single-quoted HeaderFilterRegex line to read")
    return
  pattern = match.group(1)
  try:
    compiled = re.compile(pattern)
  except re.error as error:
    findings.add(rule, CLANG_TIDY_CONFIG, f"HeaderFilterRegex does not compile: {error}")
    return
  alternatives = set()
  for group in re.findall(r"\(([^()]*\|[^()]*)\)", pattern):
    alternatives |= set(group.split("|"))
  for project in projects:
    if project.name in APP_PROJECTS:
      # An app holds C, which ncc checks and clang-tidy never reads (ADR-027).
      continue
    directory = PROJECTS[project.name]
    # A project is named by its directory, with either separator between the parts: Tools[/\\]Assembler.
    named_as = directory.replace("/", r"[/\\]")
    if project.name not in TEST_PROJECTS and named_as not in alternatives:
      findings.add(rule, CLANG_TIDY_CONFIG,
                   f"HeaderFilterRegex does not name {project.name} as {named_as}; its headers would be checked by "
                   "nothing (§2)")
    for separator in ("/", "\\"):
      sample = separator.join(["C:", "repo", *directory.split("/"), "Sample.h"])
      if not compiled.search(sample):
        findings.add(rule, CLANG_TIDY_CONFIG, f"HeaderFilterRegex does not match {sample!r}")


def check_solution(projects, findings):
  rule = "Solution"
  path = ROOT / SOLUTION
  if not path.is_file():
    findings.add(rule, SOLUTION, "the solution file is missing")
    return
  try:
    root = ElementTree.parse(path).getroot()
  except ElementTree.ParseError as error:
    findings.add(rule, SOLUTION, f"not well-formed XML: {error}")
    return
  listed = {element.get("Path", "").replace("\\", "/"): element.get("Id", "") for element in root.iter("Project")}
  expected = {f"{directory}/{name}.vcxproj": name for name, directory in PROJECTS.items()}
  for missing in sorted(set(expected) - set(listed)):
    findings.add(rule, SOLUTION, f"does not list {missing}")
  for extra in sorted(set(listed) - set(expected)):
    findings.add(rule, SOLUTION, f"lists {extra}, which is not one of the {len(PROJECTS)} projects (§2)")
  guid_by_name = {project.name: project.guid() for project in projects}
  for project_path, identifier in sorted(listed.items()):
    name = expected.get(project_path)
    guid = guid_by_name.get(name)
    if guid and identifier != guid.lower():
      findings.add(rule, SOLUTION, f"lists {project_path} with Id {identifier!r}; its ProjectGuid is {guid.lower()}")
  configurations = root.find("Configurations")
  platforms = {element.get("Name") for element in (configurations if configurations is not None else []) if
               element.tag == "Platform"}
  if platforms != set(PLATFORMS):
    findings.add(rule, SOLUTION, f"platforms are {sorted(platforms)}; they must be {sorted(PLATFORMS)} (§3, ADR-016)")
  build_types = {element.get("Name") for element in (configurations if configurations is not None else []) if
                 element.tag == "BuildType"}
  if build_types != {"Debug", "Release", "Asan", "Fuzz"}:
    findings.add(rule, SOLUTION, f"build types are {sorted(build_types)}; Debug, Release, Asan and Fuzz only (§3, "
                                 "ADR-013, ADR-022)")
  sanitizer_name = SANITIZER_CONFIGURATION.split("|")[0]
  fuzz_name = FUZZ_CONFIGURATION.split("|")[0]
  for element in root.iter("Project"):
    name = expected.get(element.get("Path", "").replace("\\", "/"))
    if name is None:
      continue
    rules = {(child.tag, child.get("Solution"), child.get("Project")) for child in element}
    wanted = set()
    if name in APP_PROJECTS:
      # An app is built in Debug and Release on x64 alone: ARM64 maps to x64 and builds nothing, because the ARM64 ncc
      # can't run where the solution is built, and Asan and Fuzz build no Ncc to run (ADR-027).
      wanted.add(("Platform", "*|ARM64", "x64"))
      for other in (sanitizer_name, fuzz_name):
        wanted |= {("BuildType", f"{other}|*", "Debug"), ("Build", f"{other}|*", "false")}
      wanted |= {("Build", "Debug|ARM64", "false"), ("Build", "Release|ARM64", "false")}
    elif name in FUZZ_PROJECTS:
      # A fuzz target has Fuzz|x64 alone: every other configuration maps to it and builds nothing (ADR-022).
      wanted.add(("Platform", "*|ARM64", "x64"))
      for other in ("Debug", "Release", sanitizer_name):
        wanted |= {("BuildType", f"{other}|*", fuzz_name), ("Build", f"{other}|*", "false")}
      wanted.add(("Build", f"{fuzz_name}|ARM64", "false"))
    else:
      # A project without Asan or Fuzz is not built in it on any platform; one with it has it on x64 alone (ADR-016).
      for configuration, members in ((sanitizer_name, SANITIZED_PROJECTS), (fuzz_name, FUZZED_LIBRARIES)):
        unbuilt = f"{configuration}|ARM64" if name in members else f"{configuration}|*"
        wanted |= {("BuildType", unbuilt, "Debug"), ("Build", unbuilt, "false")}
    if rules != wanted:
      findings.add(rule, SOLUTION, f"{name} has the configuration rules {sorted(rules)}; it must have "
                                   f"{sorted(wanted)} (ADR-013, ADR-016, ADR-022, ADR-027)")
  seen = {}
  for name, guid in sorted(guid_by_name.items()):
    if guid is None:
      continue
    if guid in seen:
      findings.add(rule, relative(ROOT / PROJECTS[name] / f"{name}.vcxproj"),
                   f"ProjectGuid {guid} is also {seen[guid]}'s")
    seen.setdefault(guid, name)


def check_apps(findings):
  """Apps/ holds directories of C sources: flat, .c and .h only, PascalCase but for the standard's headers."""
  directory = ROOT / APPS_DIRECTORY
  if not directory.is_dir():
    return
  for path in sorted(directory.iterdir()):
    location = relative(path)
    if path.name in BUILD_OUTPUT_DIRECTORIES:
      continue
    if not path.is_dir():
      findings.add("Apps", location, f"a file directly in {APPS_DIRECTORY}/; app sources live in a directory of their own")
      continue
    if not PASCAL_CASE_DIRECTORY.match(path.name):
      findings.add("Apps", location, "a directory is PascalCase (§1)")
    is_app = path.name not in APP_SOURCE_DIRECTORIES
    if is_app and path.name not in APP_PROJECTS:
      findings.add("Apps", location, f"a directory in {APPS_DIRECTORY}/ that is neither one of "
                                     f"{sorted(APP_SOURCE_DIRECTORIES)} nor an app with a project of its own (ADR-027)")
    project_files = {f"{path.name}{extension}" for extension in APP_PROJECT_EXTENSIONS} if is_app else set()
    for inner in sorted(path.rglob("*")):
      inner_location = relative(inner)
      if inner.is_dir():
        if inner.relative_to(path).parts[0] not in BUILD_OUTPUT_DIRECTORIES:
          findings.add("Apps", inner_location, "a subdirectory of app sources; they are flat, like a project (§2)")
        continue
      if inner.relative_to(path).parts[0] in BUILD_OUTPUT_DIRECTORIES or inner.name in project_files:
        continue
      if inner.suffix not in APP_EXTENSIONS:
        findings.add("Apps", inner_location, "app sources are .c and .h only, beside an app's own project files (R7)")
        continue
      is_standard = relative(inner.parent) == LIBC_DIRECTORY and inner.name in C_STANDARD_HEADERS
      if not is_standard and not PASCAL_CASE_APP_FILE.match(inner.name):
        findings.add("Apps", inner_location, "an app's source file is PascalCase.c or PascalCase.h (R7)")
      check_r2_r11_in_file(inner, inner_location, not is_standard, False, findings)


def list_rules():
  in_rules = False
  for line in __doc__.splitlines():
    if line.startswith("The fifteen rules"):
      in_rules = True
      continue
    if in_rules and line.strip():
      print(line)


def main():
  parser = argparse.ArgumentParser(description="Check the build shape, the project registries and the naming rules.")
  parser.add_argument("--list-rules", action="store_true", help="print the fifteen rules and exit")
  arguments = parser.parse_args()
  if arguments.list_rules:
    list_rules()
    return 0
  findings = Findings()
  projects = [Project(name, findings) for name in PROJECTS]
  for project in projects:
    if not project.loaded:
      continue
    check_shape(project, findings)
    check_alignment(project, findings)
    check_registration(project, findings)
    check_flat(project, findings)
    if project.name not in APP_PROJECTS:
      # An app's files are C, and check_apps holds them to R7, R2 and R11 as C (ADR-027).
      check_r7(project, findings)
      check_r2_r11_and_windows_macros(project, findings)
  loaded = [project for project in projects if project.loaded]
  check_tests_directory(findings)
  check_tools_directory(findings)
  check_fuzz_directory(findings)
  check_apps(findings)
  check_includes_and_edges(loaded, findings)
  check_header_filter(loaded, findings)
  check_solution(loaded, findings)
  if findings.lines:
    for line in findings.lines:
      print(line)
    print(f"CheckProjectFiles: {len(findings.lines)} finding(s)", file=sys.stderr)
    return 1
  print(f"CheckProjectFiles: {len(loaded)} projects, clean")
  return 0


if __name__ == "__main__":
  sys.exit(main())
