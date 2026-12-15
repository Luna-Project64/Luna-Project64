#pragma once

#ifdef DOWS
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#define SOCKET int
#define SOCKADDR sockaddr
#define SOCKADDR_IN sockaddr_in

#define _unlink unlink
#define _fileno fileno
#endif
