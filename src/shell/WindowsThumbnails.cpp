// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - previews of .scena, .forma and .materia files in Windows' Explorer: a thumbnail handler (IThumbnailProvider),
// forma_thumbs.dll, registered by the installer (packaging/windows/installer.nsi) or by `regsvr32 forma_thumbs.dll`.
//
// A .scena or .materia keeps a picture of itself, thumbnail.png, stored in its zip as it is (not compressed:
// NativeFormat's zipOf): read straight from the file, decoded by Windows (WIC). Anything else (a .forma body, a file
// saved before that) is drawn by `forma.exe --thumbnail`, the program beside this library.
//
// Its exports: forma_thumbs.def. Plain Windows API, no Qt: Explorer loads this into a process of its own (dllhost) for every file it shows.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <thumbcache.h>
#include <wincodec.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <new>
#include <string>
#include <vector>

namespace {

// {9571380C-3F38-4195-8895-B6CBF4CF1694}: also in installer.nsi
const CLSID kClsid = {0x9571380c, 0x3f38, 0x4195, {0x88, 0x95, 0xb6, 0xcb, 0xf4, 0xcf, 0x16, 0x94}};
const wchar_t* const kClsidText = L"{9571380C-3F38-4195-8895-B6CBF4CF1694}";
const wchar_t* const kThumbnailShellEx = L"{E357FCCD-A995-4576-B01F-234630154E96}";   // (IThumbnailProvider's)
const wchar_t* const kExtensions[] = {L".scena", L".forma", L".materia", L".gsketch"};

HMODULE gModule = nullptr;
std::atomic<long> gObjects{0}, gLocks{0};

constexpr uint64_t kMaxFile = 2048ull * 1024 * 1024;   // (as forma --thumbnail's)
constexpr uint32_t kMaxPicture = 64u * 1024 * 1024;

// ---- reading the stream ----

bool readAt(IStream* s, uint64_t at, void* out, uint32_t n) {
    LARGE_INTEGER li;
    li.QuadPart = LONGLONG(at);
    if (FAILED(s->Seek(li, STREAM_SEEK_SET, nullptr))) return false;
    uint8_t* p = static_cast<uint8_t*>(out);
    while (n > 0) {
        ULONG got = 0;
        const HRESULT hr = s->Read(p, n, &got);
        if (FAILED(hr) || got == 0) return false;
        p += got, n -= got;
    }
    return true;
}

uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

// thumbnail.png, when the stream is a zip that keeps it stored (not compressed)
bool storedThumbnail(IStream* s, uint64_t size, std::vector<uint8_t>& png) {
    if (size < 22) return false;
    // the end of the central directory: in the last 64 KB (its comment is at most that)
    const uint32_t tail = uint32_t(size < 65557 ? size : 65557);
    std::vector<uint8_t> end(tail);
    if (!readAt(s, size - tail, end.data(), tail)) return false;
    int eocd = -1;
    for (int i = int(tail) - 22; i >= 0; --i)
        if (u32(&end[i]) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd < 0) return false;
    const uint32_t cdSize = u32(&end[eocd + 12]), cdAt = u32(&end[eocd + 16]);
    if (uint64_t(cdAt) + cdSize > size || cdSize > 64u * 1024 * 1024) return false;
    std::vector<uint8_t> cd(cdSize);
    if (cdSize && !readAt(s, cdAt, cd.data(), cdSize)) return false;
    static const char kName[] = "thumbnail.png";
    for (size_t p = 0; p + 46 <= cd.size();) {
        if (u32(&cd[p]) != 0x02014b50) return false;
        const uint16_t method = u16(&cd[p + 10]), nameLen = u16(&cd[p + 28]), extraLen = u16(&cd[p + 30]), commentLen = u16(&cd[p + 32]);
        const uint32_t packed = u32(&cd[p + 20]), unpacked = u32(&cd[p + 24]), local = u32(&cd[p + 42]);
        if (p + 46 + nameLen > cd.size()) return false;
        if (nameLen == sizeof(kName) - 1 && std::memcmp(&cd[p + 46], kName, nameLen) == 0) {
            if (method != 0 || packed != unpacked || packed == 0 || packed > kMaxPicture) return false;
            uint8_t lh[30];
            if (!readAt(s, local, lh, 30) || u32(lh) != 0x04034b50) return false;
            const uint64_t at = uint64_t(local) + 30 + u16(lh + 26) + u16(lh + 28);
            if (at + packed > size) return false;
            png.resize(packed);
            return readAt(s, at, png.data(), packed);
        }
        p += 46 + size_t(nameLen) + extraLen + commentLen;
    }
    return false;
}

// ---- drawing it with Forma ----

std::wstring besideThis(const wchar_t* name) {
    wchar_t path[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(gModule, path, DWORD(std::size(path)));
    if (n == 0 || n >= std::size(path)) return {};
    std::wstring dir(path, n);
    const size_t slash = dir.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash + 1) + name;
}

std::wstring tempName(const wchar_t* ext) {
    wchar_t dir[MAX_PATH + 1], file[MAX_PATH + 1];
    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"fth", 0, file)) return {};
    DeleteFileW(file);   // (the name only: the file is made with its extension)
    return std::wstring(file) + ext;
}

bool writeFile(const std::wstring& path, IStream* s, uint64_t size) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    std::vector<uint8_t> buf(1 << 20);
    for (uint64_t at = 0; ok && at < size;) {
        const uint32_t n = uint32_t(size - at < buf.size() ? size - at : buf.size());
        DWORD wrote = 0;
        ok = readAt(s, at, buf.data(), n) && WriteFile(h, buf.data(), n, &wrote, nullptr) && wrote == n;
        at += n;
    }
    CloseHandle(h);
    return ok;
}

bool readFile(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart <= kMaxPicture;
    if (ok) {
        out.resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = ReadFile(h, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size();
    }
    CloseHandle(h);
    return ok;
}

// forma.exe --thumbnail on a copy of the file (the stream may be no file at all)
bool drawnThumbnail(IStream* s, uint64_t size, const wchar_t* ext, UINT px, std::vector<uint8_t>& png) {
    const std::wstring exe = besideThis(L"forma.exe");
    if (exe.empty() || GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const std::wstring in = tempName(ext), out = tempName(L".png");
    if (in.empty() || out.empty() || !writeFile(in, s, size)) {
        if (!in.empty()) DeleteFileW(in.c_str());
        return false;
    }
    std::wstring cmd = L"\"" + exe + L"\" --thumbnail \"" + in + L"\" --size " + std::to_wstring(px) + L" \"" + out + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    bool ok = false;
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) {
            DWORD code = 1;
            ok = GetExitCodeProcess(pi.hProcess, &code) && code == 0;
        } else {
            TerminateProcess(pi.hProcess, 1);
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    ok = ok && readFile(out, png);
    DeleteFileW(in.c_str());
    DeleteFileW(out.c_str());
    return ok;
}

// ---- the picture as a bitmap ----

template <class T>
struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T** put() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

HRESULT bitmapOf(const std::vector<uint8_t>& png, UINT px, HBITMAP* out) {
    Ptr<IWICImagingFactory> wic;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()));
    if (FAILED(hr)) return hr;
    Ptr<IStream> mem;
    mem.p = SHCreateMemStream(png.data(), UINT(png.size()));
    if (!mem) return E_OUTOFMEMORY;
    Ptr<IWICBitmapDecoder> dec;
    if (FAILED(hr = wic->CreateDecoderFromStream(mem.p, nullptr, WICDecodeMetadataCacheOnDemand, dec.put()))) return hr;
    Ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(hr = dec->GetFrame(0, frame.put()))) return hr;
    UINT w = 0, h = 0;
    if (FAILED(hr = frame->GetSize(&w, &h)) || w == 0 || h == 0) return FAILED(hr) ? hr : E_FAIL;
    IWICBitmapSource* src = frame.p;
    Ptr<IWICBitmapScaler> scaler;
    if (w > px || h > px) {   // (no larger than asked, its shape kept)
        const double k = double(px) / double(w > h ? w : h);
        const UINT sw = UINT(w * k + 0.5) ? UINT(w * k + 0.5) : 1, sh = UINT(h * k + 0.5) ? UINT(h * k + 0.5) : 1;
        if (SUCCEEDED(wic->CreateBitmapScaler(scaler.put())) && SUCCEEDED(scaler->Initialize(frame.p, sw, sh, WICBitmapInterpolationModeFant)))
            src = scaler.p, w = sw, h = sh;
    }
    Ptr<IWICFormatConverter> conv;
    if (FAILED(hr = wic->CreateFormatConverter(conv.put()))) return hr;
    if (FAILED(hr = conv->Initialize(src, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return hr;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = LONG(w);
    bi.bmiHeader.biHeight = -LONG(h);   // (top row first)
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) return E_OUTOFMEMORY;
    if (FAILED(hr = conv->CopyPixels(nullptr, w * 4, w * 4 * h, static_cast<BYTE*>(bits)))) {
        DeleteObject(bmp);
        return hr;
    }
    *out = bmp;
    return S_OK;
}

// ---- the handler ----

class Provider final : public IThumbnailProvider, public IInitializeWithStream {
public:
    Provider() { ++gObjects; }
    ~Provider() {
        if (stream_) stream_->Release();
        --gObjects;
    }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IThumbnailProvider)) *ppv = static_cast<IThumbnailProvider*>(this);
        else if (riid == __uuidof(IInitializeWithStream)) *ppv = static_cast<IInitializeWithStream*>(this);
        else return *ppv = nullptr, E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ULONG(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const long n = --refs_;
        if (n == 0) delete this;
        return ULONG(n);
    }

    IFACEMETHODIMP Initialize(IStream* s, DWORD) override {
        if (stream_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        if (!s) return E_INVALIDARG;
        stream_ = s;
        stream_->AddRef();
        STATSTG st{};
        if (SUCCEEDED(s->Stat(&st, STATFLAG_DEFAULT))) {   // (its name, for its kind: .forma, .scena ...)
            if (st.pwcsName) {
                const wchar_t* dot = std::wcsrchr(st.pwcsName, L'.');
                if (dot && std::wcslen(dot) < std::size(ext_)) std::wcscpy(ext_, dot);
                CoTaskMemFree(st.pwcsName);
            }
        }
        return S_OK;
    }

    IFACEMETHODIMP GetThumbnail(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* alpha) override {
        if (!phbmp || !alpha) return E_POINTER;
        if (!stream_) return E_UNEXPECTED;
        *phbmp = nullptr;
        *alpha = WTSAT_ARGB;
        STATSTG st{};
        if (FAILED(stream_->Stat(&st, STATFLAG_NONAME)) || st.cbSize.QuadPart == 0 || st.cbSize.QuadPart > kMaxFile) return E_FAIL;
        const uint64_t size = st.cbSize.QuadPart;
        const UINT px = cx < 16 ? 16 : cx > 2048 ? 2048 : cx;
        std::vector<uint8_t> png;
        if (!storedThumbnail(stream_, size, png) && !drawnThumbnail(stream_, size, ext_, px, png)) return E_FAIL;
        return bitmapOf(png, px, phbmp);
    }

private:
    std::atomic<long> refs_{1};
    IStream* stream_ = nullptr;
    wchar_t ext_[16] = L".scena";
};

class Factory final : public IClassFactory {
public:
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }   // (static: lives as long as the library)
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        Provider* p = new (std::nothrow) Provider;
        if (!p) return E_OUTOFMEMORY;
        const HRESULT hr = p->QueryInterface(riid, ppv);
        p->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL lock) override {
        lock ? ++gLocks : --gLocks;
        return S_OK;
    }
};

Factory gFactory;

// ---- registration (regsvr32; the installer writes the same keys itself) ----

bool setKey(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY h;
    if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr) != ERROR_SUCCESS) return false;
    const LONG r = RegSetValueExW(h, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(h);
    return r == ERROR_SUCCESS;
}

} // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        gModule = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (clsid != kClsid) return CLASS_E_CLASSNOTAVAILABLE;
    return gFactory.QueryInterface(riid, ppv);
}

STDAPI DllCanUnloadNow() { return gObjects == 0 && gLocks == 0 ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(gModule, path, DWORD(std::size(path)));
    if (n == 0 || n >= std::size(path)) return E_FAIL;
    const std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidText;
    bool ok = setKey(HKEY_LOCAL_MACHINE, cls, nullptr, L"Forma file previews") &&
              setKey(HKEY_LOCAL_MACHINE, cls + L"\\InprocServer32", nullptr, std::wstring(path, n)) &&
              setKey(HKEY_LOCAL_MACHINE, cls + L"\\InprocServer32", L"ThreadingModel", L"Apartment");
    for (const wchar_t* ext : kExtensions)
        ok = ok && setKey(HKEY_LOCAL_MACHINE, std::wstring(L"Software\\Classes\\") + ext + L"\\ShellEx\\" + kThumbnailShellEx, nullptr, kClsidText);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok ? S_OK : E_ACCESSDENIED;   // (HKLM: as an administrator)
}

STDAPI DllUnregisterServer() {
    for (const wchar_t* ext : kExtensions)
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, (std::wstring(L"Software\\Classes\\") + ext + L"\\ShellEx\\" + kThumbnailShellEx).c_str(), KEY_WOW64_64KEY, 0);
    const std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidText;
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, (cls + L"\\InprocServer32").c_str(), KEY_WOW64_64KEY, 0);
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, cls.c_str(), KEY_WOW64_64KEY, 0);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return S_OK;
}
