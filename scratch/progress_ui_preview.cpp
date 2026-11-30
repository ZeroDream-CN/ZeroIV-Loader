#include "utils/progress_ui.h"
#include "utils/i18n.h"

#include <windows.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace
{
	bool g_zh = true;
}

// Lightweight stub so progress_ui.cpp links standalone without the game/ASI runtime.
namespace i18n
{
	void init() {}
	bool isChinese() { return g_zh; }
	void show(Message) {}
	void showIncompatibleResources(const std::vector<std::string>&, int) {}
}

int main(int argc, char** argv)
{
	bool loop = true;
	int holdMs = 0;
	for (int i = 1; i < argc; ++i)
	{
		if (std::strcmp(argv[i], "--en") == 0)
			g_zh = false;
		else if (std::strcmp(argv[i], "--zh") == 0)
			g_zh = true;
		else if (std::strcmp(argv[i], "--once") == 0)
			loop = false;
		else if (std::strcmp(argv[i], "--fast") == 0)
			holdMs = 150;
	}

	const int stepMs = holdMs > 0 ? holdMs : 700;
	std::printf("ZeroIV progress_ui preview (%s). Press Ctrl+C in this console to exit.\n",
		g_zh ? "zh" : "en");

	progress_ui::Begin(0);

	do
	{
		progress_ui::UpdateUtf8(2,
			g_zh ? "正在扫描 unpack-mods 模组目录..." : "Scanning unpack-mods directory...",
			"H:\\SteamLibrary\\steamapps\\common\\Grand Theft Auto V Enhanced\\unpack-mods");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));

		progress_ui::UpdateUtf8(18,
			g_zh ? "正在处理模组 [1/5]: crown180l" : "Processing mod [1/5]: crown180l",
			g_zh ? "校验资源与生成 DLC 缓存 (12 个流式文件)" : "Checking assets & building DLC cache (12 streamed files)");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));

		progress_ui::UpdateUtf8(45,
			g_zh ? "正在处理模组 [3/5]: rs7" : "Processing mod [3/5]: rs7",
			g_zh ? "校验资源与生成 DLC 缓存 (14 个流式文件)" : "Checking assets & building DLC cache (14 streamed files)");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));

		progress_ui::UpdateUtf8(74,
			g_zh ? "首次初始化：正在复制 update.rpf 到 mods 目录 (约 1.9 GB)..." : "First-time setup: copying update.rpf to mods (~1.9 GB)...",
			"mods\\update\\update.rpf");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));

		progress_ui::UpdateUtf8(84,
			g_zh ? "正在合并 vehicles.meta..." : "Merging vehicles.meta...",
			"mods/update/update.rpf");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));

		progress_ui::UpdateUtf8(92,
			g_zh ? "正在写入并校验 mods/update/update.rpf..." : "Writing & verifying mods/update/update.rpf...",
			"update.rpf");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));

		progress_ui::UpdateUtf8(100,
			g_zh ? "模组准备完成，正在启动游戏..." : "Mods ready, launching game...",
			"");
		std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
	} while (loop);

	progress_ui::End();
	return 0;
}
