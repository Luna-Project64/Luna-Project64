#include <stdafx.h>

#ifndef DOWS
#include "ScriptInstance.h"

static BOOL ConnectEx(SOCKET s, const SOCKADDR* name, int namelen, PVOID lpSendBuffer,
    DWORD dwSendDataLength, LPDWORD lpdwBytesSent, LPOVERLAPPED lpOverlapped)
{
    LPFN_CONNECTEX ConnectExPtr = nullptr;
    DWORD nBytes;
    GUID guid = WSAID_CONNECTEX;
    int fetched = WSAIoctl(
        s,
        SIO_GET_EXTENSION_FUNCTION_POINTER,
        (void*)&guid,
        sizeof(GUID),
        &ConnectExPtr,
        sizeof(LPFN_CONNECTEX),
        &nBytes,
        nullptr,
        nullptr
    );

    if (fetched == 0 && ConnectExPtr != nullptr)
    {
        ConnectExPtr(s, name, namelen, lpSendBuffer, dwSendDataLength, lpdwBytesSent, lpOverlapped);
    }

    return false;
}

void CScriptInstance::IoInit()
{
    m_hIOCompletionPort = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
    m_hKernel = LoadLibraryA("Kernel32.dll");
    m_CancelIoEx = nullptr;
    if (m_hKernel != nullptr)
    {
        m_CancelIoEx = (Dynamic_CancelIoEx)GetProcAddress(m_hKernel, "CancelIoEx");
    }
}

void CScriptInstance::IoShutdown()
{
    m_CancelIoEx = nullptr;
    if (m_hKernel != nullptr)
    {
        FreeLibrary(m_hKernel);
    }
}

void CScriptInstance::WakeEventLoop()
{
    PostQueuedCompletionStatus(m_hIOCompletionPort, 0, 0, nullptr);
}

CScriptInstance::EVENT_STATUS
CScriptInstance::WaitForEvent(IOLISTENER** lpListener)
{
    DWORD nBytesTransferred;
    ULONG_PTR completionKey;
    OVERLAPPED* lpUsedOverlap;

    BOOL status = GetQueuedCompletionStatus(
        m_hIOCompletionPort,
        &nBytesTransferred,
        &completionKey,
        &lpUsedOverlap,
        INFINITE
    );

    if (!status)
    {
        *lpListener = nullptr;
        DWORD errorCode = GetLastError();
        if (errorCode == STATUS_USER_APC)
        {
            return EVENT_STATUS_INTERRUPTED;
        }
        return EVENT_STATUS_ERROR;
    }

    *lpListener = (IOLISTENER*)lpUsedOverlap;

    if (lpUsedOverlap == nullptr)
    {
        return EVENT_STATUS_INTERRUPTED;
    }

    (*lpListener)->dataLen = nBytesTransferred;

    return EVENT_STATUS_OK;
}

void CScriptInstance::AddAsyncFile(HANDLE fd, bool bSocket)
{
    IOFD iofd;
    iofd.fd = fd;
    iofd.iocp = CreateIoCompletionPort(fd, m_hIOCompletionPort, (ULONG_PTR)fd, 0);
    iofd.bSocket = bSocket;
    iofd.closing = false;
    m_AsyncFiles.push_back(iofd);
}

void CScriptInstance::CloseAsyncFile(HANDLE fd)
{
    // Causes EVT_READ with length 0
    // Not safe to remove listeners until then

    for (uint32_t i = 0; i < m_AsyncFiles.size(); i++)
    {
        IOFD iofd = m_AsyncFiles[i];
        if (iofd.fd != fd)
        {
            continue;
        }

        // Close file handle
        if (iofd.bSocket)
        {
            closesocket((SOCKET)iofd.fd);
        }
        else
        {
            CloseHandle(iofd.fd);
        }
        break;
    }
}

void CScriptInstance::CloseAllAsyncFiles()
{
    // Causes EVT_READ with length 0
    // Not safe to remove listeners until then

    for (uint32_t i = 0; i < m_AsyncFiles.size(); i++)
    {
        IOFD iofd = m_AsyncFiles[i];

        // Close file handle
        if (iofd.bSocket)
        {
            closesocket((SOCKET)iofd.fd);
        }
        else
        {
            CloseHandle(iofd.fd);
        }
    }
}

void CScriptInstance::IoReleaseAsyncFile(const IOFD&)
{
}

HANDLE CScriptInstance::CreateSocket()
{
    HANDLE fd = (HANDLE)WSASocket(AF_INET, SOCK_STREAM, 0, nullptr, 0, WSA_FLAG_OVERLAPPED);
    AddAsyncFile(fd, true);
    return fd;
}

void CScriptInstance::IoCancelListener(IOLISTENER* lpListener)
{
    // Original call to CancelIoEx:
    //CancelIoEx(lpListener->fd, (LPOVERLAPPED)lpListener);
    if (m_CancelIoEx != nullptr)
    {
        m_CancelIoEx(lpListener->fd, (LPOVERLAPPED)lpListener);
    }
    else
    {
        // TODO: Remove/fix?
        // This isn't a good replacement and the script aspects of the debugger shouldn't
        // be used in Windows XP
        CancelIo(lpListener->fd);
    }
}

bool CScriptInstance::IoIssueConnect(IOLISTENER* lpListener, const void* addr, int addrLen)
{
    ConnectEx((SOCKET)lpListener->fd, (const SOCKADDR*)addr, addrLen, nullptr, 0, nullptr, (LPOVERLAPPED)lpListener);
    return true;
}

bool CScriptInstance::IoIssueAccept(IOLISTENER* lpListener)
{
    lpListener->childFd = CreateSocket();

    return AcceptEx(
        (SOCKET)lpListener->fd,
        (SOCKET)lpListener->childFd,
        lpListener->data, // Local and remote SOCKADDR
        0,
        sizeof(SOCKADDR_IN) + 16,
        sizeof(SOCKADDR_IN) + 16,
        nullptr,
        (LPOVERLAPPED)lpListener
    );
}

bool CScriptInstance::IoIssueRead(IOLISTENER* lpListener)
{
    BOOL status = ReadFile(lpListener->fd, lpListener->data, lpListener->dataLen, nullptr, (LPOVERLAPPED)lpListener);

    if (status == false && GetLastError() != ERROR_IO_PENDING)
    {
        MessageBox(nullptr, L"readex error", L"", MB_OK);
    }
    return true;
}

bool CScriptInstance::IoIssueWrite(IOLISTENER* lpListener)
{
    WriteFile(lpListener->fd, lpListener->data, lpListener->dataLen, nullptr, (LPOVERLAPPED)lpListener);
    return true;
}
#endif
