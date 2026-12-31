#pragma once

#include <windows.h>

/// Keeps two instances of the program from changing the same file at the same time. If the other one takes too long, it
/// goes on without waiting any longer.
class InstanceLock {
public:
    /// @param name  Of the mutex, such as "Local\\CbprojEditor.NavigationHistory".
    explicit InstanceLock(const wchar_t* name) : mutex_(CreateMutexW(nullptr, FALSE, name))
    {
        const DWORD result = mutex_ ? WaitForSingleObject(mutex_, kTimeout) : WAIT_FAILED;
        owned_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~InstanceLock()
    {
        if (owned_) {
            ReleaseMutex(mutex_);
        }
        if (mutex_) {
            CloseHandle(mutex_);
        }
    }
    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;

private:
    static constexpr DWORD kTimeout = 2000; // ms

    HANDLE mutex_;
    bool owned_ = false;
};
