#include "ServerConfiguration.h"

#ifdef _WIN32
#include <windows.h>
#include <sdkddkver.h>
// WinSQLite gates its declarations by SDK version. Keep the legacy target for other headers.
#pragma push_macro("NTDDI_VERSION")
#undef NTDDI_VERSION
#define NTDDI_VERSION WDK_NTDDI_VERSION
#include <winsqlite/winsqlite3.h>
#pragma pop_macro("NTDDI_VERSION")
#pragma comment(lib, "winsqlite3.lib")
#else
#include <sqlite3.h>
#endif

#include <stdexcept>

namespace {

constexpr int configApplicationId = 0x54354343;

void CheckSql(int result)
{
    if (result != SQLITE_OK)
        throw std::runtime_error(sqlite3_errstr(result));
}

class Statement {
public:
    Statement(sqlite3* database, const char* sql)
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

void Execute(sqlite3* database, const char* sql)
{
    CheckSql(sqlite3_exec(database, sql, nullptr, nullptr, nullptr));
}

int ConfigApplicationId(sqlite3* database)
{
    Statement query(database, "PRAGMA application_id");
    return query.Next() ? static_cast<int>(query.Integer()) : 0;
}

} // namespace

void ServerConfiguration::BeginInitialization()
{
    Execute(database, "BEGIN IMMEDIATE");
    Statement objects(database, "SELECT 1 FROM sqlite_master LIMIT 1");
    if (ConfigApplicationId(database) != 0 || objects.Next())
        throw std::runtime_error("Configuration already exists or belongs to another application");

    Execute(database,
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
    Execute(database, applicationId.c_str());
}

void ServerConfiguration::AddSection(const std::string& section)
{
    Statement query(database, "INSERT OR IGNORE INTO config_sections VALUES (?1)");
    query.Text(1, section);
    query.Next();
}

void ServerConfiguration::Set(const std::string& section, const std::string& name, const std::string* text, std::uint32_t value)
{
    Statement query(database, "INSERT OR REPLACE INTO config_settings (section, name, value) VALUES (?1, ?2, ?3)");
    query.Text(1, section);
    query.Text(2, name);
    if (text)
        query.Text(3, *text);
    else
        query.Integer(3, value);
    query.Next();
}

ServerConfiguration::~ServerConfiguration()
{
    Close();
}

void ServerConfiguration::Open(const std::string& path, bool create)
{
    Close();
    try {
        const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX;
        CheckSql(sqlite3_open_v2(path.c_str(), &database,
                                flags | (create ? SQLITE_OPEN_CREATE : 0), nullptr));
        CheckSql(sqlite3_busy_timeout(database, 2000));
        Execute(database, "PRAGMA foreign_keys = ON");
    } catch (...) {
        Close();
        throw;
    }
}

void ServerConfiguration::Close()
{
    if (database)
        sqlite3_close(database);
    database = nullptr;
}

void ServerConfiguration::Validate() const
{
    Statement version(database, "PRAGMA user_version");
    if (ConfigApplicationId(database) != configApplicationId ||
        !version.Next() || version.Integer() != 1)
        throw std::runtime_error("Invalid server configuration format");

    Statement settings(database, "SELECT section, name, value FROM config_settings LIMIT 0");
    Statement sections(database, "SELECT section FROM config_sections LIMIT 0");
}

void ServerConfiguration::Commit()
{
    Execute(database, "COMMIT");
}

bool ServerConfiguration::HasSection(const std::string& section) const
{
    Statement query(database, "SELECT 1 FROM config_sections WHERE section = ?1");
    query.Text(1, section);
    return query.Next();
}

bool ServerConfiguration::ReadText(const std::string& section, const std::string& name,
                                   std::string& value) const
{
    Statement query(database, "SELECT value FROM config_settings WHERE section = ?1 AND name = ?2");
    query.Text(1, section);
    query.Text(2, name);
    if (!query.Next() || query.Type() != SQLITE_TEXT)
        return false;
    const char* text = query.Text();
    if (!text)
        throw std::runtime_error("Cannot read configuration text");
    value = text;
    return true;
}

bool ServerConfiguration::ReadInteger(const std::string& section, const std::string& name,
                                      std::uint32_t& value) const
{
    Statement query(database, "SELECT value FROM config_settings WHERE section = ?1 AND name = ?2");
    query.Text(1, section);
    query.Text(2, name);
    if (!query.Next() || query.Type() != SQLITE_INTEGER)
        return false;
    value = static_cast<std::uint32_t>(query.Integer());
    return true;
}

void ServerConfiguration::Remove(const std::string& section, const std::string& name)
{
    Statement query(database, "DELETE FROM config_settings WHERE section = ?1 AND name = ?2");
    query.Text(1, section);
    query.Text(2, name);
    query.Next();
}
