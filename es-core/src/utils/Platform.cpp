#include "Platform.h"

#include <SDL_events.h>

#if WIN32
#include <codecvt>
#include <windows.h>
#pragma comment(lib, "version.lib")
#else
#include <sys/types.h>
#include <unistd.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <fcntl.h>
#include "Window.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "Log.h"
#include "Scripting.h"
#include "Paths.h"
#include "Settings.h"
#include <fstream>
#include <string>
#include "renderers/Renderer.h"

// #define DEVTEST

namespace Utils
{
	namespace Platform
	{
		ProcessStartInfo::ProcessStartInfo()
		{
			window = nullptr;
			waitForExit = true;
			showWindow = true;
#ifndef WIN32
			stderrFilename = "es_launch_stderr.log";
			stdoutFilename = "es_launch_stdout.log";
#endif
		}

		ProcessStartInfo::ProcessStartInfo(const std::string& cmd)
		{
			command = cmd;
			window = nullptr;
			waitForExit = true;
			showWindow = true;
#ifndef WIN32
			stderrFilename = "es_launch_stderr.log";
			stdoutFilename = "es_launch_stdout.log";
#endif
		}

		int ProcessStartInfo::run() const
		{
			if (command.empty())
				return 1;

			if (window != nullptr)
				window->renderSplashScreen();

			std::string cmd_utf8 = command;

#ifdef WIN32
			std::wstring cmd_w = Utils::String::convertToWideString(cmd_utf8);

			DWORD dwLen = ExpandEnvironmentStringsW(cmd_w.c_str(), NULL, 0);
			if (dwLen > 0)
			{
				WCHAR* szEnvPath = new WCHAR[dwLen];

				dwLen = ExpandEnvironmentStringsW(cmd_w.c_str(), szEnvPath, dwLen);
				if (dwLen > 0)
					cmd_utf8 = Utils::String::convertFromWideString(szEnvPath);

				delete[] szEnvPath;
			}

			std::string exe;
			std::string args;
			Utils::FileSystem::splitCommand(cmd_utf8, &exe, &args);

			exe = Utils::FileSystem::getPreferredPath(exe);

			std::wstring wexe = Utils::String::convertToWideString(exe);
			std::wstring wargs = Utils::String::convertToWideString(args);

			SHELLEXECUTEINFOW lpExecInfo;
			lpExecInfo.cbSize = sizeof(SHELLEXECUTEINFOW);
			lpExecInfo.lpFile = wexe.c_str();
			lpExecInfo.fMask = SEE_MASK_DOENVSUBST | SEE_MASK_NOCLOSEPROCESS;
			lpExecInfo.hwnd = NULL;
			lpExecInfo.lpVerb = L"open"; // to open  program
			lpExecInfo.lpDirectory = NULL;
			// ShellExecuteHide : hide the command prompt of programs started with a batch file
			lpExecInfo.nShow = showWindow && !Settings::getInstance()->getBool("ShellExecuteHide") ? SW_SHOW : SW_HIDE;
			lpExecInfo.hInstApp = (HINSTANCE)SE_ERR_DDEFAIL;   //WINSHELLAPI BOOL WINAPI result;
			lpExecInfo.lpParameters = wargs.c_str(); //  file name as an argument

			std::wstring wpath;

			// Don't set directory for relative paths
			if (!Utils::String::startsWith(exe, ".") && !Utils::String::startsWith(exe, "/") && !Utils::String::startsWith(exe, "\\"))
			{
				wpath = Utils::String::convertToWideString(Utils::FileSystem::getAbsolutePath(Utils::FileSystem::getParent(exe)));
				lpExecInfo.lpDirectory = wpath.c_str();
			}

			if (waitForExit)
				Renderer::setWindowResizable(false);

			ShellExecuteExW(&lpExecInfo);

			if (lpExecInfo.hProcess != NULL)
			{
				if (!waitForExit)
					return 0;

				if (window == nullptr)
					WaitForSingleObject(lpExecInfo.hProcess, INFINITE);
				else
				{
				

					while (WaitForSingleObject(lpExecInfo.hProcess, 50) == 0x00000102L)
					{
						bool polled = false;

						SDL_Event event;
						while (SDL_PollEvent(&event))
							polled = true;

						if (window != nullptr && polled)
							window->renderSplashScreen();
					}				
				}

				DWORD dwExitCode;
				if (!GetExitCodeProcess(lpExecInfo.hProcess, &dwExitCode))
					dwExitCode = 0;

				CloseHandle(lpExecInfo.hProcess); 
				
				if (waitForExit)
					Renderer::setWindowResizable(true);

				return dwExitCode;
			}

			if (waitForExit)
				Renderer::setWindowResizable(true);

			return 1;
#else
			// getting the output when in a pipe is not easy...
			// https://stackoverflow.com/questions/1221833/pipe-output-and-capture-exit-status-in-bash
			std::string cmdOutput = "((((" + cmd_utf8 + " 2> " + Utils::FileSystem::combine(Paths::getLogPath(), stderrFilename) + " ; echo $? >&3) | head -300 > " + Utils::FileSystem::combine(Paths::getLogPath(), stdoutFilename) + ") 3>&1) | (read xs; exit $xs))";
			if (!Log::enabled())
			  cmdOutput = "((((" + cmd_utf8 + " 2> /dev/null ; echo $? >&3) | head -300 > /dev/null) 3>&1) | (read xs; exit $xs))";

			if (waitForExit) {
			  int n = system(cmdOutput.c_str());
			  return WEXITSTATUS(n);
			}

			// fork the current process
			pid_t ret = fork();
			if (ret == 0)
			{
				ret = fork();
				if (ret == 0)
				{
					execl("/bin/sh", "sh", "-c", cmdOutput.c_str(), (char *) NULL);
					_exit(1); // execl failed
				}
				_exit(0); // exit the child process
			}
			else
			{
				if (ret > 0)
				{
					int status;
					waitpid(ret, &status, 0); // keep calm and kill zombies
				}
			}

			return 0;
#endif
		}

		int runShutdownCommand()
		{
#ifdef WIN32 // windows
			return system("shutdown -s -t 0");
#else // osx / linux
		return system("shutdown -P -h now");
#endif
		}

		int runRestartCommand()
		{
#ifdef WIN32 // windows
			return system("shutdown -r -t 0");
#else // osx / linux
			return system("shutdown -r now");
#endif
		}

		static QuitMode quitMode = QuitMode::QUIT;

		int quitES(QuitMode mode)
		{
			quitMode = mode;

			switch (quitMode)
			{
			case QuitMode::REBOOT:
			case QuitMode::FAST_REBOOT:
				Scripting::fireEvent("quit", "reboot");
				Scripting::fireEvent("reboot");
				break;

			case QuitMode::SHUTDOWN:
			case QuitMode::FAST_SHUTDOWN:
				Scripting::fireEvent("quit", "shutdown");
				Scripting::fireEvent("shutdown");
				break;
			}

			SDL_Event* quit = new SDL_Event();
			quit->type = SDL_QUIT;
			SDL_PushEvent(quit);
			return 0;
		}

		void touch(const std::string& filename)
		{
#ifndef WIN32
			int fd = open(filename.c_str(), O_CREAT | O_WRONLY, 0644);
			if (fd >= 0)
				close(fd);

			// system(("touch " + filename).c_str());
#endif
		}

		void processQuitMode()
		{

			switch (quitMode)
			{
			case QuitMode::QUIT:
				Scripting::fireEvent("quit");
				break;

			case QuitMode::RESTART:
				LOG(LogInfo) << "Restarting EmulationStation";
				touch("/tmp/restart.please");
				break;
			case QuitMode::REBOOT:
			case QuitMode::FAST_REBOOT:
				LOG(LogInfo) << "Rebooting system";
				touch("/tmp/reboot.please");
				runRestartCommand();
				break;
			case QuitMode::SHUTDOWN:
			case QuitMode::FAST_SHUTDOWN:
				LOG(LogInfo) << "Shutting system down";
				touch("/tmp/shutdown.please");
				runShutdownCommand();
				break;
			}
		}

		bool isFastShutdown()
		{
			return quitMode == QuitMode::FAST_REBOOT || quitMode == QuitMode::FAST_SHUTDOWN;
		}

		std::string queryIPAddress()
		{
#ifdef DEVTEST
			return "127.0.0.1";
#endif

			std::string result;

#if WIN32
			// Init WinSock
			WSADATA wsa_Data;
			int wsa_ReturnCode = WSAStartup(0x101, &wsa_Data);
			if (wsa_ReturnCode != 0)
				return "";

			char* szLocalIP = nullptr;

			// Get the local hostname
			char szHostName[255];
			if (gethostname(szHostName, 255) == 0)
			{
				struct hostent* host_entry;
				host_entry = gethostbyname(szHostName);
				if (host_entry != nullptr)
					szLocalIP = inet_ntoa(*(struct in_addr*)*host_entry->h_addr_list);
			}

			WSACleanup();

			if (szLocalIP == nullptr)
				return "";

			return std::string(szLocalIP); // "127.0.0.1"
#else
			struct ifaddrs* ifAddrStruct = NULL;
			struct ifaddrs* ifa = NULL;
			void* tmpAddrPtr = NULL;

			if (getifaddrs(&ifAddrStruct) != 0)
				return "";

			auto isActiveInterface = [](const struct ifaddrs* interface)
			{
				return interface->ifa_addr != nullptr &&
					(interface->ifa_flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING) &&
					(interface->ifa_flags & IFF_LOOPBACK) == 0;
			};

			for (ifa = ifAddrStruct; ifa != NULL; ifa = ifa->ifa_next)
			{
				if (!isActiveInterface(ifa))
					continue;

				// check it is IP4 is a valid IP4 Address
				if (ifa->ifa_addr->sa_family == AF_INET)
				{
					tmpAddrPtr = &((struct sockaddr_in*)ifa->ifa_addr)->sin_addr;
					uint32_t address = ntohl(((struct in_addr*)tmpAddrPtr)->s_addr);
					if (address == INADDR_ANY || address == INADDR_BROADCAST ||
						(address >> 24) == 127 || IN_MULTICAST(address))
						continue;

					char addressBuffer[INET_ADDRSTRLEN];
					if (inet_ntop(AF_INET, tmpAddrPtr, addressBuffer, INET_ADDRSTRLEN) == nullptr)
						continue;

					// Prefer a configured IPv4 address over an automatic link-local address.
					bool linkLocal = (address & 0xffff0000) == 0xa9fe0000;
					if (result.empty() || !linkLocal)
						result = addressBuffer;
					if (!linkLocal)
						break;
				}
			}
			// Seeking for ipv6 if no IPV4
			if (result.empty())
			{
				for (ifa = ifAddrStruct; ifa != NULL; ifa = ifa->ifa_next)
				{
					if (!isActiveInterface(ifa))
						continue;

					// check it is IP6 is a valid IP6 Address
					if (ifa->ifa_addr->sa_family == AF_INET6)
					{
						tmpAddrPtr = &((struct sockaddr_in6*)ifa->ifa_addr)->sin6_addr;
						const struct in6_addr* address = (struct in6_addr*)tmpAddrPtr;
						if (IN6_IS_ADDR_UNSPECIFIED(address) || IN6_IS_ADDR_LOOPBACK(address) ||
							IN6_IS_ADDR_MULTICAST(address) || IN6_IS_ADDR_LINKLOCAL(address))
							continue;

						char addressBuffer[INET6_ADDRSTRLEN];
						if (inet_ntop(AF_INET6, tmpAddrPtr, addressBuffer, INET6_ADDRSTRLEN) == nullptr)
							continue;

						result = addressBuffer;
						break;
					}
				}
			}

			if (ifAddrStruct != NULL)
				freeifaddrs(ifAddrStruct);
#endif

			return result;

		}

		BatteryInformation queryBatteryInformation()
		{
			BatteryInformation ret;
			ret.hasBattery = false;
			ret.isCharging = false;
			ret.level = 0;

#ifdef DEVTEST
			ret.hasBattery = true;
			ret.isCharging = true;
			ret.level = 33;

			time_t     clockNow = time(0);
			struct tm  clockTstruct = *localtime(&clockNow);
			ret.level = clockTstruct.tm_min;

			return ret;
#endif

#ifdef WIN32
			SYSTEM_POWER_STATUS systemPowerStatus;
			if (GetSystemPowerStatus(&systemPowerStatus))
			{
				if ((systemPowerStatus.BatteryFlag & 128) == 128)
					ret.hasBattery = false;
				else
				{
					ret.hasBattery = true;
					ret.isCharging = (systemPowerStatus.BatteryFlag & 8) == 8;
					ret.level = systemPowerStatus.BatteryLifePercent;
				}
			}
			else
				ret.hasBattery = false;

			return ret;

#endif

			static std::string batteryStatusPath;
			static std::string batteryCapacityPath;
			static std::string batteryCurrChargePath;
			static std::string batteryMaxChargePath;
			static std::string batteryCurrentPath;

			// Find battery path - only at the first call
			if (batteryStatusPath.empty())
			{
				std::string batteryRootPath;
				std::string fuelgaugeRootPath;
				std::string chargerRootPath;

				auto files = Utils::FileSystem::getDirContent("/sys/class/power_supply");
				for (auto file : files)
				{
					if ((Utils::String::toLower(file).find("/bat") != std::string::npos) && (batteryRootPath.empty()))
						batteryRootPath = file;

					// Qualcomm devices use "qcom-battery"
					if ((Utils::String::toLower(file).find("/qcom-battery") != std::string::npos) && (batteryRootPath.empty()))
						batteryRootPath = file;

					if ((Utils::String::toLower(file).find("fuel") != std::string::npos) && (fuelgaugeRootPath.empty()))
						fuelgaugeRootPath = file;

					if ((Utils::String::toLower(file).find("charger") != std::string::npos) && (chargerRootPath.empty()))
						chargerRootPath = file;
				}

				// Some laptops name their battery after the ACPI device (BAPM), so fall back to its type; skip pad batteries
				if (batteryRootPath.empty() && fuelgaugeRootPath.empty())
				{
					for (auto file : files)
					{
						if (Utils::String::trim(Utils::FileSystem::readAllText(file + "/type")) == "Battery" &&
							Utils::String::trim(Utils::FileSystem::readAllText(file + "/scope")) != "Device")
						{
							batteryRootPath = file;
							break;
						}
					}
				}

				// If there's no battery device, look for discrete charger and fuel gauge
				if (batteryRootPath.empty())
				{
					if (!fuelgaugeRootPath.empty())
					{
						batteryCurrChargePath = fuelgaugeRootPath + "/charge_now";
						batteryMaxChargePath = fuelgaugeRootPath + "/charge_full";
						batteryCapacityPath = ".";
						batteryCurrentPath = ".";
						// If there's a fuel gauge without "charge_now" or "charge_full" property, don't poll it
						if ((!Utils::FileSystem::exists(batteryCurrChargePath)) || (!Utils::FileSystem::exists(batteryMaxChargePath)))
						{
							batteryCurrChargePath = ".";
							batteryMaxChargePath = ".";
						}
					}
					if (!chargerRootPath.empty())
						batteryStatusPath = chargerRootPath + "/status";
					else
						batteryStatusPath = ".";
				}
				else
				{
					batteryStatusPath = batteryRootPath + "/status";
					batteryCapacityPath = batteryRootPath + "/capacity";
					batteryCurrentPath = batteryRootPath + "/current_avg";
				}
			}

			if ((batteryStatusPath.length() <= 1) && (batteryCurrChargePath.length() <= 1))
			{
				ret.hasBattery = false;
				ret.isCharging = false;
				ret.level = 0;
			}
			else
			{
				ret.hasBattery = true;
				std::string chargerStatus;
				chargerStatus = Utils::String::replace(Utils::FileSystem::readAllText(batteryStatusPath), "\n", "");
				ret.isCharging = ((chargerStatus != "Not charging") && (chargerStatus != "Discharging"));

				if (batteryCurrentPath.length() > 1 && Utils::FileSystem::exists(batteryCurrentPath))
				{
					int currentVal = Utils::String::toInteger(Utils::FileSystem::readAllText(batteryCurrentPath));
					if (currentVal > 0)
						ret.isCharging = true;
				}

				// If reading from fuel gauge, we have to calculate remaining charge
				if (batteryCapacityPath.length() <= 1)
				{
					if ((!batteryCurrChargePath.empty()) && (!batteryMaxChargePath.empty()))
					{
						float now = std::stof(Utils::FileSystem::readAllText(batteryCurrChargePath).c_str());
						float full = std::stof(Utils::FileSystem::readAllText(batteryMaxChargePath).c_str());
						ret.level = int(round((now / full) * 100));
					}
				}
				else
				{
					std::ifstream file(batteryCapacityPath);
					if (file.is_open())
					{
						std::string buffer;
						std::getline(file, buffer);
						file.close();
						if (!buffer.empty())
						{
							ret.level = Utils::String::toInteger(buffer);
						}
						else
						{
							LOG(LogError) << "Error reading: " << batteryCapacityPath;
						}
					}
					else
					{
						LOG(LogError) << "Error opening: " << batteryCapacityPath;
					}
				}
			}

			return ret;
		}

#if WIN32
		static bool _getWindowsVersion(WORD& major, WORD& minor, WORD& build, WORD& revision)
		{
			// Use product version in kernel32.dll to have real Windows version as we don't have a compatibility manifest (GetVersion is limited to 6.2)
			HMODULE kernel32Module = GetModuleHandle("kernel32.dll");
			if (kernel32Module != nullptr)
			{
				wchar_t filePath[MAX_PATH];
				DWORD length = GetModuleFileNameW(kernel32Module, filePath, MAX_PATH);
				if (length > 0)
				{
					DWORD dummy;
					DWORD versionSize = GetFileVersionInfoSizeW(filePath, &dummy);

					std::vector<char> versionData(versionSize);
					if (GetFileVersionInfoW(filePath, 0, versionSize, versionData.data()))
					{
						VS_FIXEDFILEINFO* fileInfo;
						UINT fileInfoSize;

						if (VerQueryValueW(versionData.data(), L"\\", reinterpret_cast<void**>(&fileInfo), &fileInfoSize))
						{
						    major = HIWORD(fileInfo->dwProductVersionMS);
							minor = LOWORD(fileInfo->dwProductVersionMS);
							build = HIWORD(fileInfo->dwProductVersionLS);
							revision = LOWORD(fileInfo->dwProductVersionLS);

							return true;
						}
					}
				}
			}

			return false;
		}

		bool isWindows10()
		{
			static const bool result = []()
			{
				WORD major, minor, build, revision;

				if (_getWindowsVersion(major, minor, build, revision))
					return major > 10 || (major == 10);

				return false;
			}();

			return result;
		}

		bool isWindows11()
		{
			static const bool result = []()
			{
				WORD major, minor, build, revision;

				if (_getWindowsVersion(major, minor, build, revision))
					return major > 10 || (major == 10 && (minor > 0 || build >= 22000));

				return false;
			}();

			return result;
		}

		// Declared locally (instead of pulled from ShellScalingApi.h / a newer
		// winuser.h) so this builds regardless of which Windows SDK version ES is
		// compiled against; on older SDKs the constant/type simply doesn't exist yet.
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
		DECLARE_HANDLE(DPI_AWARENESS_CONTEXT);
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)-4)
#endif

		typedef BOOL(WINAPI* SetProcessDpiAwarenessContext_t)(DPI_AWARENESS_CONTEXT);
		typedef HRESULT(WINAPI* SetProcessDpiAwareness_t)(int);
		typedef BOOL(WINAPI* SetProcessDPIAware_t)();

		// Marks the process Per-Monitor-V2 DPI aware so Windows stops bitmap-
		// stretching our output on displays scaled above 100% (e.g. 4K @ 150%).
		// Without this, ES is treated as DPI-unaware, gets handed a virtualized
		// logical resolution, and users have to manually enable the "Override high
		// DPI scaling" compatibility option for fullscreen/video sizing to be correct.
		// Resolved dynamically (rather than via an app manifest or direct linking) so
		// the same binary degrades gracefully on Windows 8.1/7, where PMv2 and even
		// PROCESS_PER_MONITOR_DPI_AWARE don't exist.
		void setDpiAwareness()
		{
			HMODULE user32 = LoadLibraryA("user32.dll");
			if (user32 != NULL)
			{
				auto setContext = (SetProcessDpiAwarenessContext_t)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
				if (setContext != NULL && setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
				{
					FreeLibrary(user32);
					return;
				}
			}

			HMODULE shcore = LoadLibraryA("Shcore.dll");
			if (shcore != NULL)
			{
				auto setAwareness = (SetProcessDpiAwareness_t)GetProcAddress(shcore, "SetProcessDpiAwareness");
				if (setAwareness != NULL && SUCCEEDED(setAwareness(2 /* PROCESS_PER_MONITOR_DPI_AWARE */)))
				{
					FreeLibrary(shcore);
					if (user32 != NULL)
						FreeLibrary(user32);
					return;
				}

				FreeLibrary(shcore);
			}

			if (user32 != NULL)
			{
				auto setAware = (SetProcessDPIAware_t)GetProcAddress(user32, "SetProcessDPIAware");
				if (setAware != NULL)
					setAware();

				FreeLibrary(user32);
			}
		}
#else
		bool isBuildroot()
		{
			static const bool cached = []() 
			{
				std::ifstream f("/etc/os-release");
				if (!f)
					return false;

				std::string line;
				while (std::getline(f, line))
					if (line == "ID=buildroot")
						return true;

				return false;
			}();

			return cached;
		}
#endif

		std::string getArchString()
		{
#if WIN32
			return "windows";
#else
			std::string arch = Utils::FileSystem::readAllText("/usr/share/batocera/batocera.arch");
			if (!arch.empty())
				return arch;

#if X86
			return "x86";
#endif

#if X86_64
			return "x86_64";
#endif

#if RPIZERO2
			return "rpizero2";
#endif

#if RPI1 || BCM2835
			return "rpi1";
#endif

#if RPI2
			return "rpi2";
#endif

#if RPI3 || BCM2836 || BCM2837
			return "rpi3";
#endif

#if RPI4 || BCM2711
			return "rpi4";
#endif

#if ODROIDXU4
			return "odroidxu4";
#endif

#if RK3128
			return "rk3128";
#endif

#if RK3288
			return "rk3288";
#endif

#if RK3326
			return "rk3326";
#endif

#if RK3328
			return "rk3328";
#endif

#if RK3399
			return "rk3399";
#endif

#if RK3568
			return "rk3568";
#endif

#if RK3588
			return "rk3588";
#endif

#if H3
			return "h3";
#endif

#if H5
			return "h5";
#endif

#if H6
			return "h6";
#endif

#if H616
			return "h616";
#endif

#if S812
			return "s812";
#endif

#if S905
			return "s905";
#endif

#if S912
			return "s912";
#endif

#if S905GEN2
			return "s905gen2";
#endif

#if S905GEN3
			return "s905gen3";
#endif

#if S922X
			return "s922x";
#endif

#endif

			return "";
		}

		unsigned long long getTotalSystemMemory() 
		{
#ifdef WIN32
			MEMORYSTATUSEX status;
			status.dwLength = sizeof(status);
			if (GlobalMemoryStatusEx(&status))
				return status.ullTotalPhys;
			
			return 0;
#else
			long pages = sysconf(_SC_PHYS_PAGES);
			long page_size = sysconf(_SC_PAGE_SIZE);
			if (pages == -1 || page_size == -1)
				return 0;
			
			return (unsigned long long)pages * (unsigned long long)page_size;
#endif
		}
	}
}
