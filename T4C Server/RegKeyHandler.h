#pragma once

#include <string>

// The historical profile API now reads and writes the server's SQLite configuration.
class __declspec(dllexport) RegKeyHandler
{
public:
    RegKeyHandler() = default;
    virtual ~RegKeyHandler();

    static bool Initialize();
    static bool ImportRegistry(bool use32BitView);
    static bool InitializeLocalConfig();

    BOOL Open(HKEY key, LPCTSTR subkey);
    void Close();

    BOOL DeleteValue(LPCTSTR item);
    LPCTSTR GetProfileString(LPCTSTR item, LPCTSTR defaultValue);
    DWORD GetProfileInt(LPCTSTR item, DWORD defaultValue);
    BOOL WriteProfileString(LPCTSTR item, LPCTSTR value);

private:
    std::string section;
    std::string returnValue;
};
