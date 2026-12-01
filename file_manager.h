#pragma once
#include <string>

// Function to send a file to Telegram C2

//new update
void DownloadTelegramFile(const std::wstring& fileId, const std::wstring& savePath, const std::wstring& botToken);

void SendTelegramDocument(const std::wstring& filepath, const std::wstring& botToken, const std::wstring& chatId);