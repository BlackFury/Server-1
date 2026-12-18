#include "stdafx.h"
#include "RegKeyHandler.h"

// WinSQLite gates its declarations by SDK version. Keep the legacy target for other headers.
#pragma push_macro("NTDDI_VERSION")
#undef NTDDI_VERSION
#define NTDDI_VERSION WDK_NTDDI_VERSION
#include <winsqlite/winsqlite3.h>
#pragma pop_macro("NTDDI_VERSION")

#include <cstring>
#include <stdexcept>
#include <vector>

#pragma comment(lib, "winsqlite3.lib")

namespace {

constexpr char serverRoot[] = "Software\\Vircom\\The 4th Coming Server";
constexpr char editorsRoot[] = "Software\\Vircom\\T4C Editors";
constexpr int configApplicationId = 0x54354343;

sqlite3* database = nullptr;

void CheckSql(int result)
{
    if (result != SQLITE_OK)
        throw std::runtime_error(sqlite3_errstr(result));
}

class Statement {
public:
    explicit Statement(const char* sql)
    {
        CheckSql(sqlite3_prepare_v2(database, sql, -1, &statement, nullptr));
    }

    ~Statement() { sqlite3_finalize(statement); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void Text(int index, const std::string& value)
    {
        CheckSql(sqlite3_bind_text(statement, index, value.c_str(), -1, SQLITE_TRANSIENT));
    }

    void Integer(int index, sqlite3_int64 value)
    {
        CheckSql(sqlite3_bind_int64(statement, index, value));
    }

    bool Next()
    {
        const int result = sqlite3_step(statement);
        if (result == SQLITE_ROW)
            return true;
        if (result != SQLITE_DONE)
            CheckSql(result);
        return false;
    }

    int Type() const { return sqlite3_column_type(statement, 0); }
    sqlite3_int64 Integer() const { return sqlite3_column_int64(statement, 0); }

    const char* Text() const
    {
        return reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
    }

private:
    sqlite3_stmt* statement = nullptr;
};

void Execute(const char* sql)
{
    CheckSql(sqlite3_exec(database, sql, nullptr, nullptr, nullptr));
}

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

void OpenDatabase(bool create)
{
    const std::wstring path = InstallDirectory() + L"server-config.sqlite3";
    const std::string utf8Path = Encode(path.c_str(), CP_UTF8);
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX;
    CheckSql(sqlite3_open_v2(utf8Path.c_str(), &database,
                            flags | (create ? SQLITE_OPEN_CREATE : 0), nullptr));
    CheckSql(sqlite3_busy_timeout(database, 2000));
    Execute("PRAGMA foreign_keys = ON");
}

int ApplicationId()
{
    Statement query("PRAGMA application_id");
    return query.Next() ? static_cast<int>(query.Integer()) : 0;
}

void CreateSchema()
{
    Statement objects("SELECT 1 FROM sqlite_master LIMIT 1");
    if (ApplicationId() != 0 || objects.Next())
        throw std::runtime_error("Configuration already exists or belongs to another application");

    Execute(
        "CREATE TABLE config_sections (section TEXT PRIMARY KEY COLLATE NOCASE NOT NULL);"
        "CREATE TABLE config_settings ("
        "  section TEXT NOT NULL COLLATE NOCASE REFERENCES config_sections(section),"
        "  name TEXT NOT NULL COLLATE NOCASE,"
        "  value NOT NULL CHECK (typeof(value) = 'text' OR "
        "    (typeof(value) = 'integer' AND value BETWEEN 0 AND 4294967295)),"
        "  PRIMARY KEY (section, name)"
        ");"
        "PRAGMA user_version = 1;"
    );
    const std::string applicationId = "PRAGMA application_id = " + std::to_string(configApplicationId);
    Execute(applicationId.c_str());
}

void AddSection(const std::string& section)
{
    Statement query("INSERT OR IGNORE INTO config_sections VALUES (?1)");
    query.Text(1, section);
    query.Next();
}

void Save(const std::string& section, const std::string& name, const std::string* text, DWORD value)
{
    Statement query("INSERT OR REPLACE INTO config_settings (section, name, value) VALUES (?1, ?2, ?3)");
    query.Text(1, section);
    query.Text(2, name);
    if (text)
        query.Text(3, *text);
    else
        query.Integer(3, value);
    query.Next();
}

void SaveText(const std::string& section, const std::string& name, const std::string& text)
{
    Save(section, name, &text, 0);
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
    AddSection(section);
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
            Save(section, setting, nullptr, value);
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

void CloseDatabase()
{
    if (database)
        sqlite3_close(database);
    database = nullptr;
}

bool CreateConfiguration(void (*populate)(REGSAM), REGSAM view)
{
    try {
        OpenDatabase(true);
        Execute("BEGIN IMMEDIATE");
        CreateSchema();
        populate(view);
        Execute("COMMIT");
        CloseDatabase();
        fprintf(stdout, "Created server-config.sqlite3 next to the executable.\n");
        return true;
    } catch (const std::exception& error) {
        // Closing the connection rolls back an unfinished import.
        CloseDatabase();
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
            AddSection("Editors");
            SaveText("Editors", "NPCFile", Encode(value.data(), CP_UTF8));
        }
    }
}

void WriteLocalConfiguration(REGSAM)
{
    for (const char* section : {"Server", "Server\\Paths", "Server\\Network", "Server\\GeneralConfig",
                                "Server\\Authentication", "Server\\ExtensionDLLs", "Server\\Characters"})
        AddSection(section);

    const std::wstring directory = InstallDirectory();
    SaveText("Server\\Paths", "BINARY_PATH", Encode(directory.c_str(), CP_UTF8));
    SaveText("Server\\Paths", "LOG_PATH", Encode((directory + L"logs").c_str(), CP_UTF8));
    SaveText("Server\\Network", "RECV_IP", "127.0.0.1");
    SaveText("Server\\Network", "SEND_IP", "127.0.0.1");
    Save("Server\\Network", "RECV_PORT", nullptr, 11677);
    Save("Server\\Network", "SEND_PORT", nullptr, 11678);
    SaveText("Server\\GeneralConfig", "LangDB1", "t4c_eng.elng");
    Save("Server\\GeneralConfig", "Version", nullptr, 168);
    Save("Server\\Authentication", "AuthenticationMethod", nullptr, 1);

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
        OpenDatabase(false);
        Statement version("PRAGMA user_version");
        if (ApplicationId() != configApplicationId || !version.Next() || version.Integer() != 1)
            throw std::runtime_error("Invalid server configuration format");
        Statement check("SELECT section, name, value FROM config_settings LIMIT 0");
        Statement sections("SELECT section FROM config_sections LIMIT 0");
        return true;
    } catch (const std::exception& error) {
        CloseDatabase();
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
    if (key != HKEY_LOCAL_MACHINE || !database)
        return FALSE;

    const std::string candidate = SectionName(subkey);
    if (candidate.empty())
        return FALSE;

    Statement query("SELECT 1 FROM config_sections WHERE section = ?1");
    query.Text(1, candidate);
    if (!query.Next())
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
        Statement query("SELECT value FROM config_settings WHERE section = ?1 AND name = ?2");
        query.Text(1, section);
        query.Text(2, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8));
        if (query.Next() && query.Type() == SQLITE_TEXT)
            returnValue = Encode(Decode(query.Text(), CP_UTF8).c_str(), CP_ACP);
    }
    return returnValue.c_str();
}

DWORD RegKeyHandler::GetProfileInt(LPCTSTR item, DWORD defaultValue)
{
    if (section.empty())
        return defaultValue;

    Statement query("SELECT value FROM config_settings WHERE section = ?1 AND name = ?2");
    query.Text(1, section);
    query.Text(2, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8));
    if (query.Next() && query.Type() == SQLITE_INTEGER)
        return static_cast<DWORD>(query.Integer());
    return defaultValue;
}

BOOL RegKeyHandler::DeleteValue(LPCTSTR item)
{
    if (section.empty())
        return FALSE;

    Statement query("DELETE FROM config_settings WHERE section = ?1 AND name = ?2");
    query.Text(1, section);
    query.Text(2, Encode(Decode(item, CP_ACP).c_str(), CP_UTF8));
    query.Next();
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
