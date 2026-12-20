#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
    struct GameDatabase;
    GameDatabase* t4c_db_open(const char* url);
    void t4c_db_close(GameDatabase* database);
    void t4c_db_clear(GameDatabase* database);
    int32_t t4c_db_query(GameDatabase* database, const char* query);
    uint32_t t4c_db_last_server_error(const GameDatabase* database);
    int32_t t4c_db_fetch(GameDatabase* database);
    int32_t t4c_db_alive(GameDatabase* database);
    int32_t t4c_db_u32(const GameDatabase* database, size_t column, uint32_t* output);
    int32_t t4c_db_i32(const GameDatabase* database, size_t column, int32_t* output);
    int32_t t4c_db_double(const GameDatabase* database, size_t column, double* output);
    int32_t t4c_db_string(const GameDatabase* database, size_t column, char* output, size_t capacity);
}
