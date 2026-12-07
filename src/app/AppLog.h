#pragma once
// Session history (AppLog.cpp): clicks and changes, files, messages, warnings, script output, errors.
#include <deque>
#include <string>
struct App;
enum LogLevel { LogInfo = 0, LogAction = 1, LogWarn = 2, LogError = 3, LogScript = 4 };
struct LogEntry { int level = 0; std::string time, text; };
void appLog(int level, const std::string& text);
void appLogInit(App& app);
void appLogFrame(App& app);
const std::deque<LogEntry>& appLogEntries();
const std::string& appLogPath();
std::string appLogText();
std::string bugReportText(App& app);
// Script Editor (ScriptEditor.cpp)
void scriptEditorWindow(App& app);
std::string runStagerCommand(App& app, const std::string& line);
