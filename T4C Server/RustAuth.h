#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
    struct AuthDatabase;
    AuthDatabase* t4c_auth_open(const char* url);
    void t4c_auth_close(AuthDatabase* database);
    int32_t t4c_auth_ping(const AuthDatabase* database);
    int32_t t4c_auth_write_credits(const AuthDatabase* database, const char* query,
        const char* account, uint32_t credits);
    // Returns 1 for an account, 0 for no match, or -1 for a database/data error.
    int32_t t4c_auth_lookup(const AuthDatabase* database, const char* query,
        const char* account, char* password, size_t capacity, uint32_t* credits);
}
