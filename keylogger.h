#pragma once
#include <string>

// Start the keylogger in a background thread
void StartKeylogger();

// Stop the keylogger
void StopKeylogger();

// Get all captured keystrokes
std::string GetKeystrokes();

// Clear the captured keystrokes buffer
void ClearKeystrokes();

extern bool isKeylogging;