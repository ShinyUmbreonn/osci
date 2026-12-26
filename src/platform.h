// The few things the operating systems do differently.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

std::filesystem::path homeDir();
std::filesystem::path configDir();  // osci's own; shared by the application and the plug-in
std::filesystem::path videoDir();   // the system's folder for videos

// Held while the settings file is rewritten. Without wait, ok() may be false.
class FileLock {
public:
    FileLock(const std::filesystem::path& dir, bool wait);
    ~FileLock();
    bool ok() const { return h_ != -1; }
private:
    intptr_t h_ = -1;
};

// A program running in the background without a window, fed through its standard input.
class Child {
public:
    bool start(const std::vector<std::string>& args, bool feed);
    bool write(const void* data, size_t bytes);
    void endInput();
    bool wait();                    // true if it ended well
private:
    intptr_t process_ = -1, in_ = -1;
};
std::string ffmpegPath();
