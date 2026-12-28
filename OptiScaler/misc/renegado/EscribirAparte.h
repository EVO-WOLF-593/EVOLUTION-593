#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

// EVOLUTION-593: a text file written by a thread of its own, so the game never waits for the disk. A slow disk that is
// busy loading the game (an external one, without write cache) took from 0.1 to 2 seconds for one line, and the game
// stopped for as long. The object is meant to live as long as the game
class RenEscribirAparte
{
  public:
    // First thing the thread does: prepares the folder and returns the file to write
    using Prepare = std::filesystem::path (*)();

    void Start(Prepare prepare)
    {
        std::thread([this, prepare] { Run(prepare()); }).detach();
    }

    // For a file opened by whoever calls
    void Start(std::filesystem::path file)
    {
        std::thread([this, file = std::move(file)] { Run(file); }).detach();
    }

    void Add(const char* text, size_t size)
    {
        std::lock_guard<std::mutex> guard(_lock);
        if (_waiting.size() < kMost)
            _waiting.append(text, size);
    }

    void Add(const std::string& text) { Add(text.data(), text.size()); }

    // Before the game closes: gives the thread a moment to finish. When Windows has already ended the thread, it just
    // stops waiting
    void Finish(int mostMs)
    {
        for (int i = 0; i < mostMs / 5; i++)
        {
            if (_lock.try_lock())
            {
                const bool done = _waiting.empty() && !_writing;
                _lock.unlock();
                if (done)
                    return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

  private:
    static constexpr size_t kMost = 64u << 20;

    std::mutex _lock;
    std::string _waiting;
    bool _writing = false;

    void Run(const std::filesystem::path& path)
    {
        std::ofstream file(path, std::ios::trunc | std::ios::binary);
        std::string text;
        for (;;)
        {
            {
                std::lock_guard<std::mutex> guard(_lock);
                _writing = false;
                text.swap(_waiting);
                _writing = !text.empty();
            }
            if (text.empty())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            if (file)
                file.write(text.data(), (std::streamsize) text.size()).flush();
            text.clear();
        }
    }
};
