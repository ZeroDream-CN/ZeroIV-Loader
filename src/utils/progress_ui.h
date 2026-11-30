#pragma once

#include <string>

// Lightweight, topmost Win32 progress dialog shown while ZeroIV prepares
// FiveM resources and updates mods/update/update.rpf on startup.
//
// Runs its own message-pumping UI thread so it never freezes ("Not Responding")
// during heavy disk I/O, and waits ~250ms before appearing so cached fast starts
// do not flash a window unnecessarily.
namespace progress_ui
{
	void Begin(int delayMs = 250);
	void Update(int percent, const std::wstring& status, const std::wstring& detail = L"");
	void UpdateUtf8(int percent, const std::string& statusUtf8, const std::string& detailUtf8 = "");
	void End();
}
