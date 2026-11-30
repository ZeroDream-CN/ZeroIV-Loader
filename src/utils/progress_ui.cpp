#include "main.h"
#include "utils/progress_ui.h"
#include "utils/i18n.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace
{
	constexpr UINT kMsgRefresh = WM_APP + 1;
	constexpr UINT kMsgClose = WM_APP + 2;
	constexpr UINT_PTR kTimerShow = 1;
	constexpr UINT_PTR kTimerTick = 2;

	struct SharedState
	{
		int percent = 0;
		std::wstring status;
		std::wstring detail;
	};

	std::mutex g_mutex;
	SharedState g_state;
	std::thread g_thread;
	std::atomic<HWND> g_hwnd{ nullptr };
	std::atomic<bool> g_active{ false };
	std::atomic<bool> g_closing{ false };
	bool g_zh = false;
	int g_delayMs = 250;
	ULONGLONG g_startTick = 0;
	bool g_visible = false;
	HFONT g_fontTitle = nullptr;
	HFONT g_fontBody = nullptr;
	HFONT g_fontSmall = nullptr;

	std::wstring utf8_to_wide(const std::string& s)
	{
		if (s.empty())
			return {};
		const int len = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
		if (len <= 0)
			return {};
		std::wstring out(static_cast<size_t>(len), L'\0');
		::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
		return out;
	}

	int scale_dpi(HWND hwnd, int px)
	{
		UINT dpi = 96;
		const HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
		if (user32)
		{
			using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
			const auto fn = reinterpret_cast<GetDpiForWindowFn>(
				::GetProcAddress(user32, "GetDpiForWindow"));
			if (fn && hwnd)
				dpi = fn(hwnd);
		}
		return ::MulDiv(px, static_cast<int>(dpi), 96);
	}

	void create_fonts(HWND hwnd)
	{
		const wchar_t* face = g_zh ? L"Microsoft YaHei UI" : L"Segoe UI";
		g_fontTitle = ::CreateFontW(-scale_dpi(hwnd, 16), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
			DEFAULT_PITCH | FF_SWISS, face);
		g_fontBody = ::CreateFontW(-scale_dpi(hwnd, 13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
			DEFAULT_PITCH | FF_SWISS, face);
		g_fontSmall = ::CreateFontW(-scale_dpi(hwnd, 12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
			DEFAULT_PITCH | FF_SWISS, face);
	}

	void destroy_fonts()
	{
		if (g_fontTitle) { ::DeleteObject(g_fontTitle); g_fontTitle = nullptr; }
		if (g_fontBody)  { ::DeleteObject(g_fontBody);  g_fontBody = nullptr; }
		if (g_fontSmall) { ::DeleteObject(g_fontSmall); g_fontSmall = nullptr; }
	}

	void paint_window(HWND hwnd)
	{
		PAINTSTRUCT ps;
		HDC hdc = ::BeginPaint(hwnd, &ps);

		RECT rc{};
		::GetClientRect(hwnd, &rc);
		const int w = rc.right - rc.left;
		const int h = rc.bottom - rc.top;

		// Double buffer to avoid flicker on rapid updates.
		HDC memDC = ::CreateCompatibleDC(hdc);
		HBITMAP bmp = ::CreateCompatibleBitmap(hdc, w, h);
		HGDIOBJ oldBmp = ::SelectObject(memDC, bmp);

		HBRUSH bgBrush = ::CreateSolidBrush(RGB(28, 30, 36));
		::FillRect(memDC, &rc, bgBrush);
		::DeleteObject(bgBrush);

		SharedState snap;
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			snap = g_state;
		}
		const int pct = std::clamp(snap.percent, 0, 100);
		const ULONGLONG elapsedSec = (::GetTickCount64() - g_startTick) / 1000ull;
		const unsigned long mins = static_cast<unsigned long>(elapsedSec / 60ull);
		const unsigned long secs = static_cast<unsigned long>(elapsedSec % 60ull);

		const int pad = scale_dpi(hwnd, 20);
		::SetBkMode(memDC, TRANSPARENT);

		// Header + elapsed timer
		HGDIOBJ oldFont = ::SelectObject(memDC, g_fontTitle);
		::SetTextColor(memDC, RGB(240, 243, 248));
		RECT headerRc{ pad, pad, w - pad - scale_dpi(hwnd, 90), pad + scale_dpi(hwnd, 24) };
		const wchar_t* titleText = g_zh ? L"ZeroIV 正在准备模组资源" : L"ZeroIV - Preparing Mods";
		::DrawTextW(memDC, titleText, -1, &headerRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

		wchar_t timeBuf[64]{};
		if (g_zh)
			std::swprintf(timeBuf, 64, L"已用 %02lu:%02lu", mins, secs);
		else
			std::swprintf(timeBuf, 64, L"%02lu:%02lu", mins, secs);
		::SelectObject(memDC, g_fontSmall);
		::SetTextColor(memDC, RGB(160, 168, 180));
		RECT timeRc{ w - pad - scale_dpi(hwnd, 90), pad, w - pad, pad + scale_dpi(hwnd, 24) };
		::DrawTextW(memDC, timeBuf, -1, &timeRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

		// Status line
		::SelectObject(memDC, g_fontBody);
		::SetTextColor(memDC, RGB(220, 225, 232));
		RECT statusRc{ pad, pad + scale_dpi(hwnd, 32), w - pad, pad + scale_dpi(hwnd, 54) };
		const std::wstring statusText = snap.status.empty()
			? (g_zh ? L"正在初始化..." : L"Initializing...")
			: snap.status;
		::DrawTextW(memDC, statusText.c_str(), -1, &statusRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

		// Progress bar track
		const int barTop = pad + scale_dpi(hwnd, 62);
		const int barH = scale_dpi(hwnd, 18);
		const int pctW = scale_dpi(hwnd, 46);
		RECT trackRc{ pad, barTop, w - pad - pctW, barTop + barH };

		HBRUSH trackBrush = ::CreateSolidBrush(RGB(48, 52, 62));
		::FillRect(memDC, &trackRc, trackBrush);
		::DeleteObject(trackBrush);

		const int trackW = trackRc.right - trackRc.left;
		const int fillW = (trackW * pct) / 100;
		if (fillW > 0)
		{
			RECT fillRc{ trackRc.left, trackRc.top, trackRc.left + fillW, trackRc.bottom };
			HBRUSH fillBrush = ::CreateSolidBrush(RGB(64, 158, 255));
			::FillRect(memDC, &fillRc, fillBrush);
			::DeleteObject(fillBrush);
		}

		HBRUSH borderBrush = ::CreateSolidBrush(RGB(72, 78, 92));
		::FrameRect(memDC, &trackRc, borderBrush);
		::DeleteObject(borderBrush);

		wchar_t pctBuf[16]{};
		std::swprintf(pctBuf, 16, L"%d%%", pct);
		::SelectObject(memDC, g_fontBody);
		::SetTextColor(memDC, RGB(230, 234, 240));
		RECT pctRc{ trackRc.right + scale_dpi(hwnd, 6), barTop, w - pad, barTop + barH };
		::DrawTextW(memDC, pctBuf, -1, &pctRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

		// Detail / hint line
		::SelectObject(memDC, g_fontSmall);
		::SetTextColor(memDC, RGB(150, 158, 172));
		const int detailTop = barTop + barH + scale_dpi(hwnd, 12);
		RECT detailRc{ pad, detailTop, w - pad, detailTop + scale_dpi(hwnd, 22) };
		const std::wstring detailText = snap.detail.empty()
			? (g_zh ? L"正在处理模组与配置文件，完成后将自动启动游戏，请勿关闭进程"
			        : L"Processing mods and data files; the game will launch automatically")
			: snap.detail;
		::DrawTextW(memDC, detailText.c_str(), -1, &detailRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

		::SelectObject(memDC, oldFont);
		::BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
		::SelectObject(memDC, oldBmp);
		::DeleteObject(bmp);
		::DeleteDC(memDC);
		::EndPaint(hwnd, &ps);
	}

	LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
	{
		switch (msg)
		{
		case WM_CREATE:
		{
			create_fonts(hwnd);
			if (const HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll"))
			{
				using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
				if (const auto fn = reinterpret_cast<DwmSetWindowAttributeFn>(
						::GetProcAddress(dwm, "DwmSetWindowAttribute")))
				{
					BOOL dark = TRUE;
					fn(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
				}
				::FreeLibrary(dwm);
			}
			::SetTimer(hwnd, kTimerShow, static_cast<UINT>((std::max)(1, g_delayMs)), nullptr);
			::SetTimer(hwnd, kTimerTick, 500, nullptr);
			return 0;
		}

		case WM_TIMER:
			if (wp == kTimerShow)
			{
				::KillTimer(hwnd, kTimerShow);
				if (!g_closing.load() && !g_visible)
				{
					g_visible = true;
					::ShowWindow(hwnd, SW_SHOWNOACTIVATE);
					::SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
						SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
				}
			}
			else if (wp == kTimerTick && g_visible)
			{
				::InvalidateRect(hwnd, nullptr, FALSE);
			}
			return 0;

		case kMsgRefresh:
			if (g_visible)
				::InvalidateRect(hwnd, nullptr, FALSE);
			return 0;

		case kMsgClose:
			::DestroyWindow(hwnd);
			return 0;

		case WM_CLOSE:
			// Ignore accidental close clicks while I/O is still running.
			return 0;

		case WM_PAINT:
			paint_window(hwnd);
			return 0;

		case WM_DESTROY:
			::KillTimer(hwnd, kTimerShow);
			::KillTimer(hwnd, kTimerTick);
			destroy_fonts();
			::PostQuitMessage(0);
			return 0;
		}
		return ::DefWindowProcW(hwnd, msg, wp, lp);
	}

	void ui_thread_proc()
	{
		const wchar_t* kClass = L"ZeroIVProgressWindow";
		WNDCLASSEXW wc{};
		wc.cbSize = sizeof(wc);
		wc.style = CS_HREDRAW | CS_VREDRAW | CS_NOCLOSE;
		wc.lpfnWndProc = wnd_proc;
		wc.hInstance = ::GetModuleHandleW(nullptr);
		wc.hCursor = ::LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_APPSTARTING));
		wc.lpszClassName = kClass;
		::RegisterClassExW(&wc);

		const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
		const DWORD style = WS_POPUP | WS_CAPTION | WS_BORDER;
		RECT winRc{ 0, 0, scale_dpi(nullptr, 520), scale_dpi(nullptr, 146) };
		::AdjustWindowRectEx(&winRc, style, FALSE, exStyle);
		const int w = winRc.right - winRc.left;
		const int h = winRc.bottom - winRc.top;
		const int screenW = ::GetSystemMetrics(SM_CXSCREEN);
		const int screenH = ::GetSystemMetrics(SM_CYSCREEN);
		const int x = (screenW - w) / 2;
		const int y = (screenH - h) / 2;

		const wchar_t* title = g_zh ? L"ZeroIV 模组加载器" : L"ZeroIV Loader";
		HWND hwnd = ::CreateWindowExW(
			exStyle,
			kClass,
			title,
			style,
			x, y, w, h,
			nullptr, nullptr, wc.hInstance, nullptr);

		if (!hwnd)
		{
			::UnregisterClassW(kClass, wc.hInstance);
			return;
		}

		g_hwnd.store(hwnd);
		if (g_closing.load())
		{
			::DestroyWindow(hwnd);
		}
		else if (g_delayMs <= 0)
		{
			g_visible = true;
			::ShowWindow(hwnd, SW_SHOWNOACTIVATE);
			::SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
				SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
		}

		MSG msg;
		while (::GetMessageW(&msg, nullptr, 0, 0) > 0)
		{
			::TranslateMessage(&msg);
			::DispatchMessageW(&msg);
		}

		g_hwnd.store(nullptr);
		g_visible = false;
		::UnregisterClassW(kClass, wc.hInstance);
	}
}

namespace progress_ui
{
	void Begin(int delayMs)
	{
		if (g_active.exchange(true))
			return;
		g_zh = i18n::isChinese();
		g_delayMs = delayMs;
		g_startTick = ::GetTickCount64();
		g_closing.store(false);
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			g_state = {};
		}
		g_thread = std::thread(ui_thread_proc);
	}

	void Update(int percent, const std::wstring& status, const std::wstring& detail)
	{
		if (!g_active.load())
			return;
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			g_state.percent = std::clamp(percent, 0, 100);
			if (!status.empty())
				g_state.status = status;
			g_state.detail = detail;
		}
		const HWND hwnd = g_hwnd.load();
		if (hwnd)
			::PostMessageW(hwnd, kMsgRefresh, 0, 0);
	}

	void UpdateUtf8(int percent, const std::string& statusUtf8, const std::string& detailUtf8)
	{
		Update(percent, utf8_to_wide(statusUtf8), utf8_to_wide(detailUtf8));
	}

	void End()
	{
		if (!g_active.exchange(false))
			return;
		g_closing.store(true);
		const HWND hwnd = g_hwnd.load();
		if (hwnd)
			::PostMessageW(hwnd, kMsgClose, 0, 0);
		if (g_thread.joinable())
			g_thread.join();
	}
}
