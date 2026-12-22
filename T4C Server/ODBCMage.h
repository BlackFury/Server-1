#pragma once

#include <windows.h>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include "VDList.h"
#include "Lock.h"

#define BATCH_FAILED 0
#define BATCH_SUCCEEDED 1

struct SQL_REQUEST {
    BYTE bFailBehavior;
    CString csQuery;
};
typedef SQL_REQUEST* LPSQL_REQUEST;
typedef void (*SQLTERMINATION)(DWORD result, LPVOID data);

struct GameDatabase;

// Historical class name kept for the gameplay callers of this interface.
class cODBCMage {
public:
    cODBCMage() = default;
    ~cODBCMage();

    void Connect();
    void Disconnect();
    void SetManualCommit();
    void CheckDisconnectError();
    // Call before starting an operation, never from within a transaction.
    bool EnsureConnected();
    std::uint32_t LastServerError();
    void Lock();
    void Unlock();

    int Commit();
    int Rollback();
    BOOL SendRequest(LPCTSTR query, bool knownError = false);
    BOOL Fetch();
    BOOL CloseCursor();
    BOOL Cancel();

    short GetDWORD(WORD column, LPDWORD output);
    short GetSDWORD(WORD column, long* output);
    short GetWORD(WORD column, LPWORD output);
    short GetSWORD(WORD column, short* output);
    short GetBYTE(WORD column, LPBYTE output);
    short GetDouble(WORD column, double* output);
    short GetString(WORD column, LPTSTR output, int capacity);

    void SendBatchRequest(TemplateList<SQL_REQUEST>* requests,
        SQLTERMINATION callback, LPVOID data, LPCTSTR source);
    void WaitForODBCShutdown();

private:
    struct Batch {
        TemplateList<SQL_REQUEST>* requests;
        SQLTERMINATION callback;
        LPVOID data;
    };

    void WriteBatches();
    static void FinishBatch(Batch batch, DWORD result);
    static std::recursive_mutex connectionLock;

    GameDatabase* database = nullptr;
    std::mutex shutdownMutex;
    std::mutex queueMutex;
    std::condition_variable queueChanged;
    std::deque<Batch> queue;
    std::thread worker;
    bool stopping = false;
};
