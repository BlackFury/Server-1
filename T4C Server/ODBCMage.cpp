#include "stdafx.h"
#include "ODBCMage.h"
#include "RustDatabase.h"
#include "T4CLog.h"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <system_error>

std::recursive_mutex cODBCMage::connectionLock;

namespace {
    const short readOk = 0;
    const short readError = -1;

    template<class Integer>
    short readUnsigned(const GameDatabase* db, WORD column, Integer* output) {
        uint32_t value;
        if (!output || !t4c_db_u32(db, column, &value) ||
            value > (std::numeric_limits<Integer>::max)()) {
            return readError;
        }
        *output = static_cast<Integer>(value);
        return readOk;
    }

    template<class Integer>
    short readSigned(const GameDatabase* db, WORD column, Integer* output) {
        int32_t value;
        if (!output || !t4c_db_i32(db, column, &value) ||
            value < (std::numeric_limits<Integer>::min)() ||
            value > (std::numeric_limits<Integer>::max)()) {
            return readError;
        }
        *output = static_cast<Integer>(value);
        return readOk;
    }

    const char* saveStatementTarget(const char* query) {
        const char* prefixes[] = { "INSERT INTO ", "DELETE FROM ", "UPDATE " };
        const char* tables[] = { "PlayingCharacters", "PlayerItems", "ChestItems",
                                 "Flags", "Boosts", "Effects", "PlayerSkills", "PlayerSpells" };
        for (const char* prefix : prefixes) {
            const size_t prefixLength = std::strlen(prefix);
            if (std::strncmp(query, prefix, prefixLength) != 0) {
                continue;
            }
            const char* name = query + prefixLength;
            for (const char* table : tables) {
                const size_t tableLength = std::strlen(table);
                if (std::strncmp(name, table, tableLength) == 0 &&
                    (name[tableLength] == ' ' || name[tableLength] == '(' || name[tableLength] == '\0')) {
                    return table;
                }
            }
        }
        return "unclassified";
    }

    void databaseStartupError() {
        fputs("Unable to initialize MariaDB. Check T4C_DATABASE_URL and the database availability.\n", stderr);
        std::exit(EXIT_FAILURE);
    }
}

cODBCMage::~cODBCMage() {
    WaitForODBCShutdown();
    t4c_db_close(database);
}

void cODBCMage::Connect() {
    bool connected;
    {
        std::lock_guard<std::recursive_mutex> lock(connectionLock);
        if (!database) {
            database = t4c_db_open(std::getenv("T4C_DATABASE_URL"));
        }
        connected = database != nullptr;
    }
    if (!connected) {
        databaseStartupError();
    }
}

void cODBCMage::Disconnect() {
    WaitForODBCShutdown();
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    t4c_db_close(database);
    database = nullptr;
}

void cODBCMage::SetManualCommit() {
    bool ready;
    {
        std::lock_guard<std::recursive_mutex> lock(connectionLock);
        ready = SendRequest("SET autocommit=0") != FALSE;
    }
    if (!ready) {
        databaseStartupError();
    }
}

void cODBCMage::CheckDisconnectError() {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    if (!t4c_db_alive(database)) {
        _LOG_DEBUG LOG_CRIT_ERRORS, "The MariaDB connection is unavailable." LOG_
    }
}

bool cODBCMage::EnsureConnected() {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    if (t4c_db_alive(database)) {
        return true;
    }

    t4c_db_close(database);
    database = t4c_db_open(std::getenv("T4C_DATABASE_URL"));
    if (!database) {
        _LOG_DEBUG LOG_GEN_ERRORS, "Could not reconnect to MariaDB." LOG_
        return false;
    }

    _LOG_DEBUG LOG_ALWAYS, "Reconnected to MariaDB before starting a database operation." LOG_
    return true;
}

uint32_t cODBCMage::LastServerError() {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return t4c_db_last_server_error(database);
}

void cODBCMage::Lock() {
    connectionLock.lock();
}

void cODBCMage::Unlock() {
    connectionLock.unlock();
}

int cODBCMage::Commit() {
    return SendRequest("COMMIT");
}

int cODBCMage::Rollback() {
    return SendRequest("ROLLBACK");
}

BOOL cODBCMage::SendRequest(LPCTSTR query, bool knownError) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    if (t4c_db_query(database, query)) {
        return TRUE;
    }
    if (!knownError) {
        const uint32_t code = t4c_db_last_server_error(database);
        if (code != 0) {
            _LOG_DEBUG LOG_GEN_ERRORS, "MariaDB statement failed (server code %u).", code LOG_
        } else {
            _LOG_DEBUG LOG_GEN_ERRORS, "MariaDB statement failed (no server error code available)." LOG_
        }
    }
    return FALSE;
}

BOOL cODBCMage::Fetch() {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return t4c_db_fetch(database);
}

BOOL cODBCMage::CloseCursor() {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    t4c_db_clear(database);
    return TRUE;
}

BOOL cODBCMage::Cancel() {
    return CloseCursor();
}

short cODBCMage::GetDWORD(WORD column, LPDWORD output) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return readUnsigned(database, column, output);
}

short cODBCMage::GetSDWORD(WORD column, long* output) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return readSigned(database, column, output);
}

short cODBCMage::GetWORD(WORD column, LPWORD output) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return readUnsigned(database, column, output);
}

short cODBCMage::GetSWORD(WORD column, short* output) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return readSigned(database, column, output);
}

short cODBCMage::GetBYTE(WORD column, LPBYTE output) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return readUnsigned(database, column, output);
}

short cODBCMage::GetDouble(WORD column, double* output) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return t4c_db_double(database, column, output) ? readOk : readError;
}

short cODBCMage::GetString(WORD column, LPTSTR output, int capacity) {
    std::lock_guard<std::recursive_mutex> lock(connectionLock);
    return capacity > 0 && t4c_db_string(database, column, output, capacity)
        ? readOk : readError;
}

void cODBCMage::SendBatchRequest(TemplateList<SQL_REQUEST>* requests,
    SQLTERMINATION callback, LPVOID data, LPCTSTR) {
    Batch batch{requests, callback, data};
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        if (!stopping) {
            try {
                if (!worker.joinable()) {
                    worker = std::thread(&cODBCMage::WriteBatches, this);
                }
                queue.push_back(batch);
                queueChanged.notify_one();
                return;
            } catch (const std::system_error&) {
                _LOG_DEBUG LOG_CRIT_ERRORS, "Could not start the MariaDB write thread." LOG_
            }
        }
    }
    FinishBatch(batch, BATCH_FAILED);
}

void cODBCMage::WaitForODBCShutdown() {
    std::lock_guard<std::mutex> shutdownLock(shutdownMutex);
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        stopping = true;
    }
    queueChanged.notify_one();
    if (worker.joinable()) {
        worker.join();
    }
}

void cODBCMage::WriteBatches() {
    for (;;) {
        Batch batch;
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            queueChanged.wait(lock, [this] { return stopping || !queue.empty(); });
            if (queue.empty()) {
                return;
            }
            batch = queue.front();
            queue.pop_front();
        }

        bool saved;
        {
            std::lock_guard<std::recursive_mutex> lock(connectionLock);
            saved = EnsureConnected() && SendRequest("START TRANSACTION") != FALSE;
            if (!saved) {
                _LOG_DEBUG LOG_GEN_ERRORS, "Save batch failed to start its transaction." LOG_
            }
            batch.requests->ToHead();
            unsigned int statement = 0;
            while (saved && batch.requests->QueryNext()) {
                ++statement;
                const char* sql = batch.requests->Object()->csQuery;
                saved = SendRequest(sql) != FALSE;
                if (!saved) {
                    _LOG_DEBUG LOG_GEN_ERRORS, "Save batch failed at statement %u (%s).",
                        statement, saveStatementTarget(sql) LOG_
                }
            }
            if (saved && !Commit()) {
                saved = false;
                _LOG_DEBUG LOG_GEN_ERRORS, "Save batch failed at commit." LOG_
            }
            if (!saved) {
                Rollback();
            }
        }

        FinishBatch(batch, saved ? BATCH_SUCCEEDED : BATCH_FAILED);
    }
}

void cODBCMage::FinishBatch(Batch batch, DWORD result) {
    if (batch.callback) {
        batch.callback(result, batch.data);
    }
    batch.requests->AnnihilateList();
    delete batch.requests;
}
