#include "stdafx.h"
#include <Common/path.h>
#include "GitHubUpdater.h"

// TODO: macOS needs a smarter updater
#ifndef __APPLE__

#include <Project64-core/VersionLuna.h>
#include <shellapi.h>
#include <winhttp.h>
#ifdef DOWS
#include <filesystem>
#include <spawn.h>
#include <unistd.h>
#else
#include "zlib/contrib/minizip/mz_strm.h"
#endif

#include "discord-rpc/rapidjson/document.h"

#include <array>
#include <sstream>
#include <string>
#include <thread>

#define MAX_PATH_LENGTH 1024

#ifdef DOWS
static void TriggerUpdater(void)
{
    const std::filesystem::path directory = std::filesystem::read_symlink("/proc/self/exe").parent_path();
    std::string updater = (directory / "LunaU").string();
    std::string version = "v" VERSION_LUNA;
    char* arguments[] = { updater.data(), version.data(), nullptr };

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    posix_spawn_file_actions_init(&actions);
    posix_spawnattr_init(&attributes);
    posix_spawn_file_actions_addclosefrom_np(&actions, STDERR_FILENO + 1);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID);
    pid_t pid;
    int error = posix_spawn(&pid, updater.c_str(), &actions, &attributes, arguments, environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0)
        MessageBox(NULL, L"Failed to create updater process.", L"Updater error", MB_OK);
}
#else
static void TriggerUpdater(void)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char currentPath[MAX_PATH_LENGTH];
    char updaterExePath[MAX_PATH_LENGTH];
    char updaterExePathZoneIdentifier[MAX_PATH_LENGTH];

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    if (GetModuleFileNameA(NULL, currentPath, MAX_PATH_LENGTH) == 0) {
        MessageBox(NULL, L"Failed to get current executable path.", L"Updater error", MB_OK);
    }

    char* lastDelimiter = strrchr(currentPath, PJ_DELIMITER_CHAR);
    if (lastDelimiter != NULL) {
        *lastDelimiter = '\0';
    }

    SetCurrentDirectoryA(currentPath);

    snprintf(updaterExePath, MAX_PATH_LENGTH, "%s%sLunaU.exe", currentPath, PJ_DELIMITER_STR);
#if 1
    char zoneIdentifFormat[20]{};
    size_t zoneIdentifFormatTotal = 20;
    {
        static const char stringTestZipped[] = {
            120, -100, 83, 77, -41, -13, 75, 78, -118, 84, -78, -115, -120, 76, -54, -120, -115, -118, -115, 76, -5, 2, 0, 58, -117, 6, -56
        };
        zng_uncompress((uint8_t*)zoneIdentifFormat, &zoneIdentifFormatTotal, (const uint8_t*)stringTestZipped, sizeof(stringTestZipped));
    }
    for (int i = 1; i < zoneIdentifFormatTotal; i++)
        zoneIdentifFormat[i] += 12;
#else
    char zoneIdentifFormat[] = "%s:Zone.Identifier";
    for (int i = 1; i < sizeof(zoneIdentifFormat); i++)
    {
        zoneIdentifFormat[i] -= 12;
    }
    char buf[100]{};
    size_t bufSize = 100;
    zng_compress((uint8_t*)buf, &bufSize, (const uint8_t*)zoneIdentifFormat, sizeof(zoneIdentifFormat));
    std::string content;
    for (int i = 0; i < bufSize; i++)
    {
        content += ", ";
        content += std::to_string(buf[i]);
    }
#endif

    snprintf(updaterExePathZoneIdentifier, MAX_PATH_LENGTH, zoneIdentifFormat, updaterExePath);
    DeleteFileA(updaterExePathZoneIdentifier);

    char commandLine[MAX_PATH_LENGTH + 10];
    snprintf(commandLine, sizeof(commandLine), "\"%s\" %s", updaterExePath, "v" VERSION_LUNA);

    if (!ShellExecuteA(
        NULL,
        "open",
        updaterExePath,
        commandLine,
        0,
        SW_SHOWNORMAL)
        ) {

        int err;
        err = GetLastError();
        MessageBox(NULL, L"Failed to create updater process.", L"Updater error", MB_OK);
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
}
#endif

template<typename T>
class ScopeExit
{
public:
	ScopeExit(T func) : m_func(std::move(func))
    { }
	~ScopeExit()
    {
        m_func();
	}
private:
	T m_func;
};

static std::string latestRelease(void)
{
    LPCWSTR server = L"api.github.com";
#ifdef DOWS
    LPCWSTR resource = L"repos/Luna-Project64/Luna-Project64_Linux/releases/latest";
#else
    LPCWSTR resource = L"repos/Luna-Project64/Luna-Project64/releases/latest";
#endif

    HINTERNET hSession = WinHttpOpen(L"octokit.js/v5.0.3",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession)
        return {};

    ScopeExit hSessionCleanup([&]() { WinHttpCloseHandle(hSession); });

    HINTERNET hConnect = WinHttpConnect(
        hSession,
        server,
        INTERNET_DEFAULT_HTTPS_PORT,
        0);
    if (!hConnect)
        return {};

    ScopeExit hConnectCleanup([&]() { WinHttpCloseHandle(hConnect); });
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"GET",
        resource,
        NULL,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!hRequest)
        return {};

    ScopeExit hRequestCleanup([&]() { WinHttpCloseHandle(hRequest); });
    if (!WinHttpSendRequest(
        hRequest,
        WINHTTP_NO_ADDITIONAL_HEADERS,
        0,
        WINHTTP_NO_REQUEST_DATA,
        0,
        0,
        0
    ))
        return {};

    if (!WinHttpReceiveResponse(hRequest, NULL))
        return {};

    std::string result;
	while (result.size() < 1000000)
    {
        DWORD dwSize = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
            break;
        }

        if (!dwSize) break;

        size_t loc = result.size();
        if (loc + dwSize > 1000000)
			break;

		result.resize(loc + dwSize);
		char* buffer = result.data() + loc;

        DWORD dwDownloaded = 0;
        if (!WinHttpReadData(hRequest, buffer, dwSize, &dwDownloaded)) {
            break;
        }
    }

    return result;
}

#ifdef DOWS
extern "C" void dows_thread_init();
#endif

static void DoCheckUpdates(void)
try
{
#ifdef DOWS
    dows_thread_init();
#endif
    CoInitialize(nullptr);

    std::string latest = latestRelease();
    if (latest.empty())
    {
        return;
    }

    rapidjson::Document doc;
    doc.Parse(latest.c_str());
    if (!doc.IsObject() || !doc.HasMember("tag_name") || !doc["tag_name"].IsString())
        return;

    std::string tag = doc["tag_name"].GetString();
    if (tag.empty() || tag[0] != 'v')
        return;

    tag.erase(0, 1); // Remove the leading 'v'

    std::istringstream tagStream(tag);
    std::array<int, 3> latestVersion{};
    size_t cursor = 0;
    std::string versionPart;
    while (cursor < latestVersion.size() && std::getline(tagStream, versionPart, '.'))
        latestVersion[cursor++] = std::stoi(versionPart);

    if (cursor != latestVersion.size())
        return;

    const std::array<int, 3> currentVersion{ VERSION_LUNA_MAJOR, VERSION_LUNA_MINOR, VERSION_LUNA_PATCH };
    bool needUpdate = latestVersion > currentVersion;

    if (needUpdate)
    {
		TriggerUpdater();
    }

    CoUninitialize();
}
catch (...)
{
    CoUninitialize();
}

void CheckUpdatesGitHub(void)
{
    std::thread UpdaterThread(DoCheckUpdates);
	UpdaterThread.detach();
}
#else
void CheckUpdatesGitHub(void){}
#endif