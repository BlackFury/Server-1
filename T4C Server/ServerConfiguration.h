#pragma once

#include <cstdint>
#include <string>

struct sqlite3;

// Shared on-disk configuration. Paths, section names and text use UTF-8.
class ServerConfiguration
{
public:
    ServerConfiguration() = default;
    ~ServerConfiguration();
    ServerConfiguration(const ServerConfiguration&) = delete;
    ServerConfiguration& operator=(const ServerConfiguration&) = delete;

    void Open(const std::string& path, bool create = false);
    void Close();
    bool IsOpen() const { return database != nullptr; }
    void Validate() const;

    // Closing before Commit rolls back initialization.
    void BeginInitialization();
    void Commit();
    void AddSection(const std::string& section);
    void Set(const std::string& section, const std::string& name,
             const std::string* text, std::uint32_t value);
    void Remove(const std::string& section, const std::string& name);

    bool HasSection(const std::string& section) const;
    bool ReadText(const std::string& section, const std::string& name, std::string& value) const;
    bool ReadInteger(const std::string& section, const std::string& name, std::uint32_t& value) const;

private:
    sqlite3* database = nullptr;
};
