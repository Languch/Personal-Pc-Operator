#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <thread>

#pragma comment(lib, "ws2_32.lib")
#define DEFAULT_PORT 4444
#define BUFFER_SIZE 4096

enum CommandType {
    CMD_EXEC = 1,
    FILE_DOWNLOAD = 2,
    FILE_UPLOAD = 3,
    KEYLOG_START = 4,
    KEYLOG_STOP = 5,
    SYS_INFO = 6
};

struct PacketHeader {
    int commandType;
    DWORD dataSize;
};