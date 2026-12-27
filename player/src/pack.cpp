// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pack.h"

#include <miniz.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

namespace game {

namespace fs = std::filesystem;

struct Pack::Zip {
    mz_zip_archive zip{};
    std::FILE* file = nullptr;
    uint64_t start = 0;
    bool open = false;
    ~Zip() {
        if (open) mz_zip_reader_end(&zip);
        if (file) std::fclose(file);
    }
};

namespace {
bool seek(std::FILE* f, uint64_t to) {
#ifdef _WIN32
    return _fseeki64(f, int64_t(to), SEEK_SET) == 0;
#else
    return fseeko(f, off_t(to), SEEK_SET) == 0;
#endif
}
uint64_t sizeOf(std::FILE* f) {
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    return uint64_t(std::max<int64_t>(0, _ftelli64(f)));
#else
    fseeko(f, 0, SEEK_END);
    return uint64_t(std::max<off_t>(0, ftello(f)));
#endif
}
} // namespace

std::FILE* openFile(const std::string& utf8, const char* mode) {
#ifdef _WIN32
    return _wfopen(fs::path(std::u8string(utf8.begin(), utf8.end())).c_str(), fs::path(mode).c_str());
#else
    return std::fopen(utf8.c_str(), mode);
#endif
}

Pack::Pack() = default;
Pack::~Pack() = default;

bool Pack::open(const std::string& path, std::string& error) {
    auto z = std::make_unique<Zip>();
    z->file = openFile(path, "rb");
    if (!z->file) return error = "cannot read " + path, false;
    // The footer: the very end, or just before a signature someone put after it.
    const uint64_t size = sizeOf(z->file);
    std::vector<char> tail(size_t(std::min<uint64_t>(size, 256 * 1024)));
    if (!seek(z->file, size - tail.size()) || std::fread(tail.data(), 1, tail.size(), z->file) != tail.size()) return error = "cannot read " + path, false;
    uint64_t length = 0, end = 0;
    for (size_t k = tail.size() < kPackFooter ? 0 : tail.size() - kPackFooter + 1; k-- > 0;) {
        if (std::memcmp(tail.data() + k, kPackMagic, 16) != 0) continue;
        std::memcpy(&length, tail.data() + k + 16, 8);
        end = size - tail.size() + k;
        if (length > 0 && length <= end) break;
        length = 0;
    }
    if (length) z->start = end - length;
    else if (tail.size() >= 4 && size > 0) length = size;   // (a bare zip: --pack)
    z->zip.m_pIO_opaque = z.get();
    z->zip.m_pRead = [](void* me, mz_uint64 at, void* to, size_t n) -> size_t {
        Zip* s = static_cast<Zip*>(me);
        return seek(s->file, s->start + at) ? std::fread(to, 1, n, s->file) : 0;
    };
    if (!mz_zip_reader_init(&z->zip, length, 0)) return error = "there is no game in " + path, false;
    z->open = true;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&z->zip); ++i) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_file_stat(&z->zip, i, &st) && !st.m_is_directory) index_[st.m_filename] = i;
    }
    zip_ = std::move(z);
    return true;
}

const Pack::Bytes* Pack::read(const std::string& path) {
    const std::lock_guard lock(mutex_);
    if (auto it = read_.find(path); it != read_.end()) return it->second.get();
    const auto it = index_.find(path);
    if (it == index_.end() || !zip_) return nullptr;
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&zip_->zip, it->second, &st)) return nullptr;
    auto b = std::make_unique<Bytes>(size_t(st.m_uncomp_size) + 1);   // (never no bytes at all: the page asks for a pointer)
    b->resize(size_t(st.m_uncomp_size));
    if (!b->empty() && !mz_zip_reader_extract_to_mem(&zip_->zip, it->second, b->data(), b->size(), 0)) return nullptr;
    return (read_[path] = std::move(b)).get();
}

bool Pack::has(const std::string& path) const { return index_.count(path) > 0; }

std::string Pack::text(const std::string& path) {
    const Bytes* b = read(path);
    return b ? std::string(b->begin(), b->end()) : std::string();
}

void Pack::drop(const std::string& path) {
    const std::lock_guard lock(mutex_);
    read_.erase(path);
}

std::vector<std::string> Pack::names() const {
    std::vector<std::string> out;
    for (const auto& [name, i] : index_) out.push_back(name);
    return out;
}

std::string ownFile() {
#ifdef _WIN32
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), DWORD(name.size())));
    const std::u8string u = fs::path(name).u8string();
    return {u.begin(), u.end()};
#else
    if (const char* image = std::getenv("APPIMAGE"); image && *image) return image;
    std::error_code ec;
    return fs::read_symlink("/proc/self/exe", ec).string();
#endif
}

std::string saveDirectory(const std::string& id) {
    fs::path base;
#ifdef _WIN32
    if (const wchar_t* a = _wgetenv(L"APPDATA")) base = fs::path(a) / "FormaGames";
#else
    if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x == '/') base = fs::path(x) / "forma-games";
    else if (const char* h = std::getenv("HOME"); h && *h) base = fs::path(h) / ".local/share/forma-games";
#endif
    if (base.empty() || id.empty()) return {};
    std::error_code ec;
    fs::create_directories(base / id, ec);
    const std::u8string u = (base / id).u8string();
    return ec ? std::string() : std::string(u.begin(), u.end());
}

} // namespace game
