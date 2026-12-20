#include "stdafx.h"
#include "RegKeyHandler.h"

#include "ServerConfiguration.h"

#include <cstring>
#include <stdexcept>
#include <vector>

namespace {

constexpr char serverRoot[] = "Software\\Vircom\\The 4th Coming Server";
constexpr char editorsRoot[] = "Software\\Vircom\\T4C Editors";
ServerConfiguration configuration;

std::wstring Decode(const char* text, UINT codePage)
{
    const int size = MultiByteToWideChar(codePage, 0, text, -1, nullptr, 0);
    if (!size)
        throw std::runtime_error("Cannot decode configuration text");
    std::wstring result(size, L'\0');
    if (!MultiByteToWideChar(codePage, 0, text, -1, &result[0], size))
        throw std::runtime_error("Cannot decode configuration text");
    result.pop_back();
    return result;
}

std::string Encode(const wchar_t* text, UINT codePage)
{
    const int size = WideCharToMultiByte(codePage, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (!size)
        throw std::runtime_error("Cannot encode configuration text");
    std::string result(size, '\0');
    if (!WideCharToMultiByte(codePage, 0, text, -1, &result[0], size, nullptr, nullptr))
        throw std::runtime_error("Cannot encode configuration text");
    result.pop_back();
    return result;
}

std::string SectionName(const char* legacyPath)
{
    const size_t serverSize = sizeof(serverRoot) - 1;
    const size_t editorsSize = sizeof(editorsRoot) - 1;
    const char* suffix = nullptr;
    std::string result;
    if (_strnicmp(legacyPath, serverRoot, serverSize) == 0 &&
        (legacyPath[serverSize] == '\\' || !legacyPath[serverSize])) {
        result = "Server";
        suffix = legacyPath + serverSize;
    } else if (_strnicmp(legacyPath, editorsRoot, editorsSize) == 0 &&
               (legacyPath[editorsSize] == '\\' || !legacyPath[editorsSize])) {
        result = "Editors";
        suffix = legacyPath + editorsSize;
    } else {
        return {};
    }
    result += suffix;
    while (result.back() == '\\')
        result.pop_back();
    return Encode(Decode(result.c_str(), CP_ACP).c_str(), CP_UTF8);
}

std::wstring InstallDirectory()
{
    std::vector<wchar_t> path(32768);
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size())
        throw std::runtime_error("Cannot resolve server installation directory");
    const std::wstring executable(path.data(), size);
    const size_t separator = executable.find_last_of(L"\\/");
    if (separator == std::wstring::npos)
        throw std::runtime_error("Cannot resolve server installation directory");
    return executable.substr(0, separator + 1);
}

std::string ConfigurationPath()
{
    return Encode((InstallDirectory() + L"server-config.sqlite3").c_str(), CP_UTF8);
}

void SaveText(const std::string& section, const std::string& name, const std::string& text)
{
    configuration.Set(section, name, &text, 0);
}

class RegistryKey {
public:
    RegistryKey() = default;
    ~RegistryKey() { if (handle) RegCloseKey(handle); }
    RegistryKey(const RegistryKey&) = delete;
    RegistryKey& operator=(const RegistryKey&) = delete;

    HKEY handle = nullptr;
};

void CheckRegistry(LSTATUS result)
{
    if (result != ERROR_SUCCESS)
        throw std::runtime_error("Cannot read legacy configuration (Win32 " + std::to_string(result) + ")");
}

bool IsTransient(const std::string& section, const std::string& name)
{
    return (section == "Server" &&
            (_stricmp(name.c_str(), "SHUTDOWN") == 0 || _stricmp(name.c_str(), "RegUpdate") == 0)) ||
           (_stricmp(section.c_str(), "Server\\GeneralConfig") == 0 &&
            _stricmp(name.c_str(), "T4C_CRASH") == 0);
}

void ImportSection(HKEY key, const std::string& section, REGSAM view)
{
    DWORD maxChild = 0, maxName = 0, maxData = 0;
    CheckRegistry(RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, &maxChild,
                                  nullptr, nullptr, &maxName, &maxData, nullptr, nullptr));
    configuration.AddSection(section);
    std::vector<wchar_t> name(maxName + 1);
    // REG_SZ from the old server can lack a final NUL. Keep a spare wchar_t.
    std::vector<wchar_t> data(maxData / sizeof(wchar_t) + 2);

    for (DWORD index = 0; ; ++index) {
        DWORD nameSize = static_cast<DWORD>(name.size());
        DWORD dataSize = maxData;
        DWORD type = 0;
        const LSTATUS status = RegEnumValueW(key, index, name.data(), &nameSize, nullptr,
                                            &type, reinterpret_cast<BYTE*>(data.data()), &dataSize);
        if (status == ERROR_NO_MORE_ITEMS)
            break;
        CheckRegistry(status);
        const std::string setting = Encode(name.data(), CP_UTF8);
        if (IsTransient(section, setting))
            continue;

        if (type == REG_DWORD && dataSize == sizeof(DWORD)) {
            DWORD value = 0;
            memcpy(&value, data.data(), sizeof(value));
            configuration.Set(section, setting, nullptr, value);
        } else if ((type == REG_SZ || type == REG_EXPAND_SZ) && dataSize % sizeof(wchar_t) == 0) {
            data[dataSize / sizeof(wchar_t)] = L'\0';
            SaveText(section, setting, Encode(data.data(), CP_UTF8));
        } else {
            throw std::runtime_error("Unsupported registry value type (" + std::to_string(type) + ")");
        }
    }

    std::vector<wchar_t> childName(maxChild + 1);
    for (DWORD index = 0; ; ++index) {
        DWORD size = static_cast<DWORD>(childName.size());
        const LSTATUS status = RegEnumKeyExW(key, index, childName.data(), &size, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS)
            break;
        CheckRegistry(status);
        RegistryKey child;
        CheckRegistry(RegOpenKeyExW(key, childName.data(), 0, KEY_READ | view, &child.handle));
        ImportSection(child.handle, section + "\\" + Encode(childName.data(), CP_UTF8), view);
    }
}

void ReportConfigError(const std::exception& error)
{
    fprintf(stderr, "server-config.sqlite3: %s\n", error.what());
}

bool CreateConfiguration(void (*populate)(REGSAM), REGSAM view)
{
    try {
        configuration.Open(ConfigurationPath(), true);
        configuration.BeginInitialization();
        populate(view);
        configuration.Commit();
        configuration.Close();
        fprintf(stdout, "Created server-config.sqlite3 next to the executable.\n");
        return true;
    } catch (const std::exception& error) {
        // Closing the connection rolls back an unfinished import.
        configuration.Close();
        ReportConfigError(error);
        return false;
    }
}

void ReadLegacyConfiguration(REGSAM view)
{
    RegistryKey server;
    CheckRegistry(RegOpenKeyExW(HKEY_LOCAL_MACHINE, Decode(serverRoot, CP_ACP).c_str(),
                                0, KEY_READ | view, &server.handle));
    ImportSection(server.handle, "Server", view);

    RegistryKey editors;
    const LSTATUS status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, Decode(editorsRoot, CP_ACP).c_str(),
                                        0, KEY_READ | view, &editors.handle);
    if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) {
        CheckRegistry(status);
        // NPCFile is the only editor value the server consumes.
        DWORD size = 0;
        const LSTATUS lookup = RegGetValueW(editors.handle, nullptr, L"NPCFile",
                                          RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                                          nullptr, nullptr, &size);
        if (lookup != ERROR_FILE_NOT_FOUND && lookup != ERROR_PATH_NOT_FOUND) {
            CheckRegistry(lookup);
            std::vector<wchar_t> value(size / sizeof(wchar_t) + 1);
            CheckRegistry(RegGetValueW(editors.handle, nullptr, L"NPCFile",
                                      RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                                      nullptr, value.data(), &size));
            configuration.AddSection("Editors");
            SaveText("Editors", "NPCFile", Encode(value.data(), CP_UTF8));
        }
    }
}

void WriteLocalConfiguration(REGSAM)
{
    for (const char* section : {"Server", "Server\\Paths", "Server\\Network", "Server\\GeneralConfig",
                                "Server\\Authentication", "Server\\ExtensionDLLs", "Server\\Characters"})
        configuration.AddSection(section);

    const std::wstring directory = InstallDirectory();
    SaveText("Server\\Paths", "BINARY_PATH", Encode(directory.c_str(), CP_UTF8));
    SaveText("Server\\Paths", "LOG_PATH", Encode((directory + L"logs").c_str(), CP_UTF8));
    SaveText("Server\\Network", "RECV_IP", "127.0.0.1");
    SaveText("Server\\Network", "SEND_IP", "127.0.0.1");
    configuration.Set("Server\\Network", "RECV_PORT", nullptr, 11677);
    configuration.Set("Server\\Network", "SEND_PORT", nullptr, 11678);
    SaveText("Server\\GeneralConfig", "LangDB1", "t4c_eng.elng");
    configuration.Set("Server\\GeneralConfig", "Version", nullptr, 168);
    configuration.Set("Server\\Authentication", "AuthenticationMethod", nullptr, 1);

    unsigned number = 1;
    for (const wchar_t* module : {L"gameops.dll", L"NPCs.dll", L"NPC AddOn.dll", L"NPC Arakas.dll",
                                 L"NPC RavensDust.dll", L"NPC Remort.dll", L"NPC Stoneheim.dll",
                                 L"NPC WindHowl.dll"}) {
        SaveText("Server\\ExtensionDLLs", "NPCDLL" + std::to_string(number++),
                 Encode((directory + module).c_str(), CP_UTF8));
    }
    number = 1;
    for (const char* item : {"Cloth pants", "Cloth vest", "Rusted dirk", "Torch", "Torch"})
        SaveText("Server\\Characters", "StartupItem" + std::to_string(number++), item);
}

} // namespace

RegKeyHandler::~RegKeyHandler() = default;

bool RegKeyHandler::Initialize()
{
    try {
        configuration.Open(ConfigurationPath());
        configuration.Validate();
        return true;
    } catch (const std::exception& error) {
        configuration.Close();
        ReportConfigError(error);
        fprintf(stderr, "Use --import-registry on an existing installation or --init-local-config for a local test.\n");
        return false;
    }
}

bool RegKeyHandler::ImportRegistry(bool use32BitView)
{
    return CreateConfiguration(ReadLegacyConfiguration, use32BitView ? KEY_WOW64_32KEY : KEY_WOW64_64KEY);
}

bool RegKeyHandler::InitializeLocalConfig()
{
    return CreateConfiguration(WriteLocalConfiguration, 0);
}

BOOL RegKeyHandler::Open(HKEY key, LPCTSTR subkey)
{
    Close();
    if (key != HKEY_LOCAL_MACHINE || !configuration.IsOpen())
        return FALSE;

    const std::string candidate = SectionName(subkey);
    if (candidate.empty())
        return FALSE;

    if (!configuration.HasSection(candidate))
        return FALSE;
    section = candidate;
    return TRUE;
}

void RegKeyHandler::Close()
{
    section.clear();
    returnValue.clear();
}

LPCTSTR RegKeyHandler::GetProfileString(LPCTSTR item, LPCTSTR defaultValue)
{
    returnValue = defaultValue ? defaultValue : "";
    if (!section.empty()) {
        std::string text;
        if (configuration.ReadText(section, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8), text))
            returnValue = Encode(Decode(text.c_str(), CP_UTF8).c_str(), CP_ACP);
    }
    return returnValue.c_str();
}

DWORD RegKeyHandler::GetProfileInt(LPCTSTR item, DWORD defaultValue)
{
    if (section.empty())
        return defaultValue;

    std::uint32_t value;
    return configuration.ReadInteger(section, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8), value)
        ? value : defaultValue;
}

BOOL RegKeyHandler::DeleteValue(LPCTSTR item)
{
    if (section.empty())
        return FALSE;

    configuration.Remove(section, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8));
    return TRUE;
}

BOOL RegKeyHandler::WriteProfileString(LPCTSTR item, LPCTSTR value)
{
    if (section.empty())
        return FALSE;
    try {
        SaveText(section, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8),
                 Encode(Decode(value, CP_ACP).c_str(), CP_UTF8));
        return TRUE;
    } catch (const std::exception& error) {
        ReportConfigError(error);
        return FALSE;
    }
}
