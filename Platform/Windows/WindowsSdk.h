// Platform/Windows/WindowsSdk.h
//
// The one way the port includes the Windows SDK. This header owns the Windows macro family (AGENTS.md §4) and the
// oldest version of Windows the port is written for, and defines both before <windows.h>. Windows 11 and Windows Server
// 2022 are the oldest supported (ADR-025): NTDDI_VERSION names Server 2022's release, the older of the two, so the SDK
// declares nothing newer.
#pragma once

#define NOMINMAX 1
#define WIN32_LEAN_AND_MEAN 1
#define NTDDI_VERSION 0x0A00000A // NTDDI_WIN10_FE: Windows Server 2022

#include <windows.h>
