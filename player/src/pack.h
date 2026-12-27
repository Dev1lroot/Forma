// SPDX-License-Identifier: AGPL-3.0-or-later
// A game's files: one zip archive at the end of the player's own executable (Windows) or of the AppImage it runs from, or a
// file of its own (--pack). What is read stays in memory while the game runs.
//
// At the end of the file: the zip, then a footer of 32 bytes: "FORMA-GAME-PACK\n", u64 the zip's length, u64 zero.
#pragma once

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace game {

constexpr char kPackMagic[17] = "FORMA-GAME-PACK\n";
constexpr size_t kPackFooter = 32;

class Pack {
public:
    using Bytes = std::vector<uint8_t>;
    Pack();
    ~Pack();
    bool open(const std::string& file, std::string& error);
    // A file by its path in the archive; null: no such file. Safe from any thread.
    const Bytes* read(const std::string& path);
    bool has(const std::string& path) const;
    std::string text(const std::string& path);
    // Lets go of a file that is not needed again (a level, once it is loaded).
    void drop(const std::string& path);
    std::vector<std::string> names() const;

private:
    struct Zip;
    std::unique_ptr<Zip> zip_;
    std::map<std::string, unsigned> index_;
    std::map<std::string, std::unique_ptr<Bytes>> read_;
    std::mutex mutex_;
};

// The file the game is in: the AppImage ($APPIMAGE), or the program itself.
std::string ownFile();
std::FILE* openFile(const std::string& utf8, const char* mode);
// Where this game may keep its files, made if needed ("" when there is no such place).
std::string saveDirectory(const std::string& id);

} // namespace game
