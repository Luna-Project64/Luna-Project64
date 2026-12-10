#pragma once
#include <stdint.h>
#if defined(_WIN32) || defined(DOWS)
#include <Windows.h>
#endif

class CThread 
{
public:
#if defined(_WIN32) || defined(DOWS)
    typedef uint32_t(*CTHREAD_START_ROUTINE)(void * lpThreadParameter);
#else
    typedef void *(*CTHREAD_START_ROUTINE)(void *);
#endif
    CThread(CTHREAD_START_ROUTINE lpStartAddress);
    ~CThread();

    bool Start(void * lpThreadParameter);
    
    inline uint32_t ThreadID(void) const { return m_threadID;  }
    
    bool isRunning(void) const;
    void Terminate(void);
    static uint32_t GetCurrentThreadId(void);

private:
    CThread(void);
    CThread(const CThread&);
    CThread& operator=(const CThread&);

    static void * CALLBACK ThreadWrapper (CThread * _this);

    CTHREAD_START_ROUTINE m_StartAddress;
    void * m_lpThreadParameter;
    void * m_thread;
    uint32_t m_threadID;
#if !defined(_WIN32) && !defined(DOWS)
    bool m_running;
#endif
};
