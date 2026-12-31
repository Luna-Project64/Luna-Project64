#include <stdafx.h>

#ifdef DOWS
#include "ScriptInstance.h"
#include "ScriptInstancePosix.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>

#ifdef __APPLE__
static int SetNonBlocking(int fd)
{
    if (fd >= 0)
    {
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    return fd;
}

static int OpenPipe(int* fds)
{
    const int res = pipe(fds);
    if (res == 0)
    {
        SetNonBlocking(fds[0]);
        SetNonBlocking(fds[1]);
    }
    return res;
}

static int OpenSocket() { return SetNonBlocking(socket(AF_INET, SOCK_STREAM, 0)); }
static int AcceptSocket(int fd) { return SetNonBlocking(accept(fd, nullptr, nullptr)); }
#else
static int OpenPipe(int* fds) { return pipe2(fds, O_NONBLOCK | O_CLOEXEC); }
static int OpenSocket() { return socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0); }
static int AcceptSocket(int fd) { return accept4(fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC); }
#endif

static inline int ToFd(HANDLE h)
{
    return (int)(intptr_t)h;
}

static inline HANDLE ToHandle(int fd)
{
    return (HANDLE)(intptr_t)fd;
}

static bool WriteAll(int fd, const char* data, size_t len, size_t* written)
{
    *written = 0;
    while (*written < len)
    {
        ssize_t n = write(fd, data + *written, len - *written);
        if (n > 0)
        {
            *written += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            pollfd pfd = { fd, POLLOUT, 0 };
            poll(&pfd, 1, -1);
            continue;
        }
        return false;
    }
    return true;
}

void CScriptInstance::IoInit()
{
    m_WakeFd[0] = -1;
    m_WakeFd[1] = -1;
    if (OpenPipe(m_WakeFd) != 0)
    {
        m_WakeFd[0] = -1;
        m_WakeFd[1] = -1;
    }
}

void CScriptInstance::IoShutdown()
{
    if (m_WakeFd[0] >= 0)
    {
        close(m_WakeFd[0]);
        close(m_WakeFd[1]);
    }
}

void CScriptInstance::WakeEventLoop()
{
    if (m_WakeFd[1] < 0)
    {
        return;
    }
    char b = 1;
    ssize_t unused = write(m_WakeFd[1], &b, 1);
    (void)unused;
}

bool CScriptInstance::HasListeners(HANDLE fd)
{
    for (IOLISTENER* l : m_Listeners)
    {
        if (l->fd == fd)
        {
            return true;
        }
    }
    return false;
}

void CScriptInstance::AddAsyncFile(HANDLE fd, bool bSocket)
{
    IOFD iofd;
    iofd.fd = fd;
    iofd.iocp = nullptr;
    iofd.bSocket = bSocket;
    iofd.closing = false;
    m_AsyncFiles.push_back(iofd);
}

// Closing an fd another thread is polling is a race with fd reuse, so while listeners
// are pending the fd is only shut down and the event loop completes them (read length 0,
// like a closed handle under IOCP) and then releases the fd.
void CScriptInstance::CloseAsyncFileAt(size_t index)
{
    IOFD& iofd = m_AsyncFiles[index];

    if (!HasListeners(iofd.fd))
    {
        close(ToFd(iofd.fd));
        m_AsyncFiles.erase(m_AsyncFiles.begin() + index);
        return;
    }

    if (!iofd.closing)
    {
        iofd.closing = true;
        shutdown(ToFd(iofd.fd), SHUT_RDWR);
        WakeEventLoop();
    }
}

void CScriptInstance::CloseAsyncFile(HANDLE fd)
{
    for (size_t i = 0; i < m_AsyncFiles.size(); i++)
    {
        if (m_AsyncFiles[i].fd == fd)
        {
            CloseAsyncFileAt(i);
            break;
        }
    }
}

void CScriptInstance::CloseAllAsyncFiles()
{
    for (size_t i = m_AsyncFiles.size(); i-- > 0;)
    {
        CloseAsyncFileAt(i);
    }
}

void CScriptInstance::IoReleaseAsyncFile(const IOFD& iofd)
{
    close(ToFd(iofd.fd));
}

HANDLE CScriptInstance::CreateSocket()
{
    int fd = OpenSocket();
    HANDLE h = ToHandle(fd);
    AddAsyncFile(h, true);
    return h;
}

void CScriptInstance::IoCancelListener(IOLISTENER*)
{
}

bool CScriptInstance::IoIssueConnect(IOLISTENER* lpListener, const void* addr, int addrLen)
{
    // Failure is reported through SO_ERROR once poll() signals the socket
    connect(ToFd(lpListener->fd), (const SOCKADDR*)addr, addrLen);
    return true;
}

bool CScriptInstance::IoIssueAccept(IOLISTENER*)
{
    return true;
}

bool CScriptInstance::IoIssueRead(IOLISTENER*)
{
    return true;
}

bool CScriptInstance::IoIssueWrite(IOLISTENER*)
{
    return true;
}

// Unlike IOCP, poll() only reports readiness, so the transfer itself is done here
// and the listener is returned with the same fields IOCP would have filled in.
CScriptInstance::EVENT_STATUS
CScriptInstance::WaitForEvent(IOLISTENER** lpListener)
{
    *lpListener = nullptr;

    std::vector<pollfd> pfds;
    std::vector<IOLISTENER*> owners;

    {
        CGuard guard(m_CS);

        for (size_t i = m_AsyncFiles.size(); i-- > 0;)
        {
            if (m_AsyncFiles[i].closing && !HasListeners(m_AsyncFiles[i].fd))
            {
                close(ToFd(m_AsyncFiles[i].fd));
                m_AsyncFiles.erase(m_AsyncFiles.begin() + i);
            }
        }

        for (IOLISTENER* l : m_Listeners)
        {
            bool closing = true;
            for (const IOFD& f : m_AsyncFiles)
            {
                if (f.fd == l->fd)
                {
                    closing = f.closing;
                    break;
                }
            }

            if (closing)
            {
                l->dataLen = 0;
                if (l->eventType != EVENT_READ)
                {
                    l->callback = nullptr;
                }
                *lpListener = l;
                return EVENT_STATUS_OK;
            }

            short events = (l->eventType == EVENT_READ || l->eventType == EVENT_ACCEPT) ? POLLIN : POLLOUT;
            pfds.push_back({ ToFd(l->fd), events, 0 });
            owners.push_back(l);
        }
    }

    pfds.push_back({ m_WakeFd[0], POLLIN, 0 });

    int ready = poll(pfds.data(), pfds.size(), -1);
    if (ready < 0)
    {
        return errno == EINTR ? EVENT_STATUS_INTERRUPTED : EVENT_STATUS_ERROR;
    }

    if (pfds.back().revents != 0)
    {
        char buf[64];
        while (read(m_WakeFd[0], buf, sizeof(buf)) > 0)
        {
        }
        return EVENT_STATUS_INTERRUPTED;
    }

    CGuard guard(m_CS);

    for (size_t i = 0; i < owners.size(); i++)
    {
        if (pfds[i].revents == 0)
        {
            continue;
        }

        IOLISTENER* l = owners[i];
        int fd = ToFd(l->fd);

        switch (l->eventType)
        {
        case EVENT_READ:
        {
            ssize_t n = read(fd, l->data, l->dataLen);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            {
                continue;
            }
            l->dataLen = n < 0 ? 0 : (DWORD)n;
            break;
        }
        case EVENT_WRITE:
        {
            size_t written;
            WriteAll(fd, (const char*)l->data, l->dataLen, &written);
            l->dataLen = (DWORD)written;
            break;
        }
        case EVENT_ACCEPT:
        {
            int child = AcceptSocket(fd);
            if (child < 0)
            {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                {
                    continue;
                }
                l->callback = nullptr;
                break;
            }
            l->childFd = ToHandle(child);
            AddAsyncFile(l->childFd, true);
            break;
        }
        case EVENT_CONNECT:
        {
            int err = 0;
            socklen_t len = sizeof(err);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0)
            {
                l->callback = nullptr;
            }
            break;
        }
        }

        *lpListener = l;
        return EVENT_STATUS_OK;
    }

    return EVENT_STATUS_INTERRUPTED;
}
#endif
